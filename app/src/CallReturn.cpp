#include "CallReturn.hpp"
#include "VideoEncoders.hpp"

#include <obs.h>

#include <obs.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

const CallReturnVideo::Quality CallReturnVideo::qualities[QualityCount] = {
	{"Mobile 240p 300 Kbps", 240, 300},   {"Low 360p 500 Kbps", 360, 500},
	{"Medium 720p 800 Kbps", 720, 800},   {"Default 720p 1200 Kbps", 720, 1200},
	{"High 720p 2000 Kbps", 720, 2000},   {"High1080 1080p 4000 Kbps", 1080, 4000},
};

namespace {

constexpr const char *OutputId = "obsmix_call_return";

void *outCreate(obs_data_t *settings, obs_output_t *)
{
	return reinterpret_cast<void *>(obs_data_get_int(settings, "self"));
}

void outDestroy(void *) {}

bool outStart(void *data)
{
	obs_output_t *output = static_cast<CallReturnVideo *>(data)->output;
	return obs_output_can_begin_data_capture(output, 0) && obs_output_initialize_encoders(output, 0) &&
	       obs_output_begin_data_capture(output, 0);
}

void outStop(void *data, uint64_t)
{
	obs_output_end_data_capture(static_cast<CallReturnVideo *>(data)->output);
}

void outPacket(void *data, encoder_packet *packet)
{
	static_cast<CallReturnVideo *>(data)->onPacket(packet);
}

const char *outName(void *)
{
	return "obsMix Call Return";
}


// H.264 a browser takes from WebRTC: baseline-like (no B-frames), headers on every keyframe, a
// keyframe every second (a guest who joins sees the picture within a second), low latency.
obs_encoder_t *createEncoder(const QString &name, int kbps, bool hardware)
{
	VideoEncoders::Options o;
	o.kbps = kbps;
	o.keyintSec = 1;
	o.repeatHeaders = true;
	o.baseline = true;
	o.lowLatency = true;
	// A small rate buffer (200 ms of the bitrate): a cut / a new video in a List no longer makes one
	// huge frame - a burst that a guest on a mobile network gets with losses (a stutter at each change).
	o.vbvMs = 200;
	o.nvencPreset = QStringLiteral("p3");
	return VideoEncoders::create(name.toUtf8().constData(), o, hardware);
}

} // namespace

void CallReturnVideo::registerType()
{
	obs_output_info info = {};
	info.id = OutputId;
	info.flags = OBS_OUTPUT_VIDEO | OBS_OUTPUT_ENCODED;
	info.get_name = outName;
	info.create = outCreate;
	info.destroy = outDestroy;
	info.start = outStart;
	info.stop = outStop;
	info.encoded_packet = outPacket;
	obs_register_output(&info);
}

CallReturnVideo::CallReturnVideo(video_t *video, int quality, const QString &name)
{
	const video_output_info *voi = video ? video_output_get_info(video) : nullptr;
	if (!voi)
		return;
	const Quality &q = qualities[std::clamp(quality, 0, QualityCount - 1)];
	// The output's aspect at the quality's height (even sizes), never above the output itself.
	const uint32_t height = std::min<uint32_t>(uint32_t(q.height), voi->height) & ~1u;
	const uint32_t width = uint32_t(std::lround(double(height) * voi->width / voi->height)) & ~1u;

	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "self", reinterpret_cast<long long>(this));
	const QByteArray utf8 = name.toUtf8();
	output = obs_output_create(OutputId, utf8.constData(), settings, nullptr);
	if (!output)
		return;
	for (bool hardware : {true, false}) {
		encoder = createEncoder(name, q.kbps, hardware);
		if (!encoder)
			continue;
		obs_encoder_set_video(encoder, video);
		if (width != voi->width || height != voi->height) {
			obs_encoder_set_scaled_size(encoder, width, height);
			if (VideoEncoders::isHardware(encoder))
				obs_encoder_set_gpu_scale_type(encoder, OBS_SCALE_BICUBIC); // a texture encoder scales on the GPU
		}
		obs_output_set_video_encoder(output, encoder);
		if (obs_output_start(output)) {
			blog(LOG_INFO, "[obsMix Call] return '%s': %ux%u %d kbps (%s)", utf8.constData(), width, height, q.kbps,
			     obs_encoder_get_id(encoder));
			return;
		}
		blog(LOG_WARNING, "[obsMix Call] return '%s': %s did not start", utf8.constData(), obs_encoder_get_id(encoder));
		obs_output_set_video_encoder(output, nullptr);
		obs_encoder_release(encoder);
		encoder = nullptr;
		if (!hardware)
			break;
	}
	obs_output_release(output);
	output = nullptr;
}

CallReturnVideo::~CallReturnVideo()
{
	if (output) {
		obs_output_stop(output);
		obs_output_release(output);
	}
	if (encoder)
		obs_encoder_release(encoder);
}

int CallReturnVideo::subscribe(Sink sink)
{
	std::lock_guard<std::mutex> lock(mutex);
	const int id = nextId++;
	sinks[id] = std::move(sink);
	return id;
}

void CallReturnVideo::unsubscribe(int id)
{
	std::lock_guard<std::mutex> lock(mutex);
	sinks.erase(id);
}

bool CallReturnVideo::empty() const
{
	std::lock_guard<std::mutex> lock(mutex);
	return sinks.empty();
}

void CallReturnVideo::onPacket(encoder_packet *packet)
{
	if (!packet || packet->type != OBS_ENCODER_VIDEO || !packet->data || !packet->size)
		return;
	const double seconds = double(packet->pts) * packet->timebase_num / packet->timebase_den;
	std::lock_guard<std::mutex> lock(mutex);
	for (auto &[id, sink] : sinks)
		sink(packet->data, packet->size, seconds, packet->keyframe);
}
