#include "VideoEncoders.hpp"

#include <algorithm>
#include <cstring>
#include <vector>

namespace {

enum class Kind { Nvenc, Vaapi, Qsv, Amf, X264 };

struct Choice {
	Kind kind;
	const char *id;
	const char *env; // OBSMIX_ENCODER value
	const char *label;
};

// In the order they are tried; the ones a platform does not have are simply not registered by libobs.
const std::vector<Choice> &choices()
{
	static const std::vector<Choice> list = {
		{Kind::Nvenc, "obs_nvenc_h264_tex", "nvenc", "NVENC"},
#if defined(_WIN32)
		{Kind::Qsv, "obs_qsv11_v2", "qsv", "Quick Sync"},
		{Kind::Amf, "h264_texture_amf", "amf", "AMF"},
#elif !defined(__APPLE__)
		{Kind::Vaapi, "ffmpeg_vaapi", "vaapi", "VA-API"},
#endif
		{Kind::X264, "obs_x264", "x264", "x264 (processor)"},
	};
	return list;
}

const Choice *choiceOf(obs_encoder_t *encoder)
{
	const char *id = encoder ? obs_encoder_get_id(encoder) : nullptr;
	if (!id)
		return nullptr;
	for (const Choice &c : choices())
		if (strcmp(c.id, id) == 0)
			return &c;
	// A texture encoder that could not share the GPU's picture reroutes to its plain version.
	if (strcmp(id, "ffmpeg_vaapi") == 0)
		return &choices()[1];
	return nullptr;
}

void applySettings(obs_data_t *s, Kind kind, const VideoEncoders::Options &o)
{
	obs_data_set_string(s, "rate_control", "CBR");
	obs_data_set_int(s, "bitrate", o.kbps);
	obs_data_set_int(s, "keyint_sec", o.keyintSec);
	if (o.repeatHeaders)
		obs_data_set_bool(s, "repeat_headers", true);
	switch (kind) {
	case Kind::Nvenc:
		if (!o.nvencPreset.isEmpty())
			obs_data_set_string(s, "preset", o.nvencPreset.toUtf8().constData());
		if (o.baseline)
			obs_data_set_string(s, "profile", "baseline");
		if (o.lowLatency) {
			obs_data_set_int(s, "bf", 0);
			obs_data_set_string(s, "tune", "ll");
			obs_data_set_string(s, "multipass", "disabled");
			obs_data_set_bool(s, "lookahead", false); // on by default: 8 frames held, ~235 ms late
		}
		if (o.vbvMs > 0)
			obs_data_set_string(s, "opts", QStringLiteral("vbvBufferSize=%1").arg(qint64(o.kbps) * o.vbvMs).toUtf8().constData());
		break;
	case Kind::Vaapi:
		// FFmpeg's profile numbers: Constrained Baseline 578, High 100.
		obs_data_set_int(s, "profile", o.baseline ? 578 : 100);
		obs_data_set_int(s, "bf", 0); // VA-API: B-frames cost latency and many drivers have none
		break;
	case Kind::Qsv:
		obs_data_set_string(s, "profile", o.baseline ? "baseline" : "high");
		obs_data_set_string(s, "target_usage", "TU4"); // balanced
		if (o.lowLatency) {
			obs_data_set_int(s, "bframes", 0);
			obs_data_set_string(s, "latency", "ultra-low");
		}
		break;
	case Kind::Amf:
		obs_data_set_string(s, "profile", o.baseline ? "baseline" : "high");
		obs_data_set_string(s, "preset", "speed");
		if (o.lowLatency)
			obs_data_set_int(s, "bf", 0);
		break;
	case Kind::X264:
		obs_data_set_string(s, "preset", "veryfast");
		if (o.lowLatency)
			obs_data_set_string(s, "tune", "zerolatency");
		if (o.baseline)
			obs_data_set_string(s, "profile", "baseline");
		if (o.vbvMs > 0)
			obs_data_set_string(s, "x264opts", QStringLiteral("vbv-bufsize=%1").arg(std::max<qint64>(1, qint64(o.kbps) * o.vbvMs / 1000)).toUtf8().constData());
		break;
	}
}

} // namespace

bool VideoEncoders::available(const char *id)
{
	const char *type = nullptr;
	for (size_t i = 0; obs_enum_encoder_types(i, &type); i++)
		if (strcmp(type, id) == 0)
			return true;
	return false;
}

obs_encoder_t *VideoEncoders::create(const char *name, const Options &options, bool hardware)
{
	const QByteArray start = qgetenv("OBSMIX_ENCODER").toLower();
	bool started = start.isEmpty();
	for (const Choice &c : choices()) {
		if (!started && start == c.env)
			started = true;
		if (!started || (!hardware && c.kind != Kind::X264) || !available(c.id))
			continue;
		OBSDataAutoRelease settings = obs_data_create();
		applySettings(settings, c.kind, options);
		obs_encoder_t *encoder = obs_video_encoder_create(c.id, name, settings, nullptr);
		if (encoder)
			return encoder;
		blog(LOG_WARNING, "[obsMix] video encoder %s could not be created for '%s'", c.id, name);
	}
	return nullptr;
}

bool VideoEncoders::isHardware(obs_encoder_t *encoder)
{
	const Choice *c = choiceOf(encoder);
	return c && c->kind != Kind::X264;
}

QString VideoEncoders::label(obs_encoder_t *encoder)
{
	const Choice *c = choiceOf(encoder);
	return c ? QString::fromLatin1(c->label) : QString::fromUtf8(encoder ? obs_encoder_get_id(encoder) : "");
}
