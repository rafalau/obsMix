#include "RtspOutput.hpp"

#include "RtspServer.hpp"

#include <obs.hpp>

#include <chrono>
#include <cstring>

namespace {

bool encoderAvailable(const char *id)
{
	const char *type = nullptr;
	for (size_t i = 0; obs_enum_encoder_types(i, &type); i++)
		if (std::strcmp(type, id) == 0)
			return true;
	return false;
}

// --- the libobs output: encoded packets go to the server as they are --------------------------

struct Sender {
	obs_output_t *output = nullptr;
	std::shared_ptr<RtspServer> server;
	QString path;
	std::atomic<bool> capturing{false};
	RtspServer::StreamInfo info;
	bool announced = false; // the stream is on the server (once the H.264 headers are known)
	std::atomic<uint64_t> bytes{0};
};

int64_t toUs(int64_t ts, uint32_t num, uint32_t den)
{
	return den ? ts * int64_t(num) * 1000000 / int64_t(den) : 0;
}

void parameterSets(const uint8_t *data, size_t size, RtspServer::StreamInfo *info)
{
	// Annex B: 00 00 01 / 00 00 00 01 before each NAL.
	size_t i = 0, start = SIZE_MAX;
	auto take = [&](size_t end) {
		while (end > start && data[end - 1] == 0)
			end--;
		if (start == SIZE_MAX || end <= start)
			return;
		const QByteArray nal(reinterpret_cast<const char *>(data + start), qsizetype(end - start));
		if ((nal[0] & 0x1F) == 7 && info->sps.isEmpty())
			info->sps = nal;
		else if ((nal[0] & 0x1F) == 8 && info->pps.isEmpty())
			info->pps = nal;
	};
	while (i + 3 <= size) {
		if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
			take(i);
			i += 3;
			start = i;
		} else {
			i++;
		}
	}
	take(size);
}

const char *senderName(void *)
{
	return "obsMix RTSP Output";
}

void *senderCreate(obs_data_t *, obs_output_t *output)
{
	auto *s = new Sender;
	s->output = output;
	return s;
}

void senderDestroy(void *data)
{
	delete static_cast<Sender *>(data);
}

bool senderStart(void *data)
{
	auto *s = static_cast<Sender *>(data);
	OBSDataAutoRelease settings = obs_output_get_settings(s->output);
	s->path = QString::fromUtf8(obs_data_get_string(settings, "path"));
	s->server = RtspServer::current();
	if (!s->server || !obs_output_can_begin_data_capture(s->output, 0) || !obs_output_initialize_encoders(s->output, 0))
		return false;
	obs_encoder_t *venc = obs_output_get_video_encoder(s->output);
	obs_encoder_t *aenc = obs_output_get_audio_encoder(s->output, 0);
	if (!venc || !aenc)
		return false;
	RtspServer::StreamInfo &info = s->info;
	info = RtspServer::StreamInfo();
	s->announced = false;
	uint8_t *extra = nullptr;
	size_t size = 0;
	if (obs_encoder_get_extra_data(venc, &extra, &size))
		parameterSets(extra, size, &info);
	if (obs_encoder_get_extra_data(aenc, &extra, &size))
		info.aacConfig = QByteArray(reinterpret_cast<const char *>(extra), qsizetype(size));
	info.sampleRate = int(obs_encoder_get_sample_rate(aenc));
	info.channels = int(audio_output_get_channels(obs_encoder_audio(aenc)));
	info.title = QStringLiteral("obsMix %1").arg(s->path);
	// The GPU encoder repeating its headers gives them with the first keyframe instead.
	if (!info.sps.isEmpty() && !info.pps.isEmpty()) {
		s->server->addStream(s->path, info);
		s->announced = true;
	}
	s->capturing = true;
	return obs_output_begin_data_capture(s->output, 0);
}

void senderStop(void *data, uint64_t)
{
	auto *s = static_cast<Sender *>(data);
	if (s->server)
		s->server->removeStream(s->path);
	if (s->capturing.exchange(false))
		obs_output_end_data_capture(s->output);
	else
		obs_output_signal_stop(s->output, OBS_OUTPUT_SUCCESS);
	s->server.reset();
}

void senderPacket(void *data, encoder_packet *packet)
{
	auto *s = static_cast<Sender *>(data);
	if (!packet || !s->capturing || !s->server)
		return;
	if (!s->announced) {
		if (packet->type != OBS_ENCODER_VIDEO || !packet->keyframe)
			return;
		parameterSets(packet->data, packet->size, &s->info);
		if (s->info.sps.isEmpty() || s->info.pps.isEmpty())
			return;
		s->server->addStream(s->path, s->info);
		s->announced = true;
	}
	const int64_t us = toUs(packet->pts, packet->timebase_num, packet->timebase_den);
	if (packet->type == OBS_ENCODER_VIDEO)
		s->server->sendVideo(s->path, packet->data, packet->size, us, packet->keyframe);
	else
		s->server->sendAudio(s->path, packet->data, packet->size, us);
	s->bytes += packet->size;
}

uint64_t senderBytes(void *data)
{
	return static_cast<Sender *>(data)->bytes.load();
}

} // namespace

void RtspOutput::registerOutput()
{
	obs_output_info info = {};
	info.id = OutputId;
	info.flags = OBS_OUTPUT_AV | OBS_OUTPUT_ENCODED;
	info.encoded_video_codecs = "h264";
	info.encoded_audio_codecs = "aac";
	info.get_name = senderName;
	info.create = senderCreate;
	info.destroy = senderDestroy;
	info.start = senderStart;
	info.stop = senderStop;
	info.encoded_packet = senderPacket;
	info.get_total_bytes = senderBytes;
	obs_register_output(&info);
}

// --- the controller ----------------------------------------------------------------------------

RtspOutput::RtspOutput(int outputNumber, std::shared_ptr<RtspServer> server, video_t *video, int videoKbps,
		       int audioKbps, bool hardware)
	: streamPath(QStringLiteral("output%1").arg(outputNumber)),
	  server(std::move(server)),
	  video(video),
	  videoKbps(videoKbps),
	  audioKbps(audioKbps),
	  hardware(hardware)
{
	thread = std::thread(&RtspOutput::run, this);
}

RtspOutput::~RtspOutput()
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		quit = true;
	}
	wake.notify_all();
	if (thread.joinable())
		thread.join();
}

QString RtspOutput::url() const
{
	return server ? server->urlFor(streamPath) : QString();
}

int RtspOutput::receivers() const
{
	return server ? server->receivers(streamPath) : 0;
}

void RtspOutput::run()
{
	OBSOutputAutoRelease output;
	OBSEncoderAutoRelease venc, aenc;
	bool warned = false;
	for (;;) {
		if (!output) {
			OBSDataAutoRelease vs = obs_data_create();
			obs_data_set_string(vs, "rate_control", "CBR");
			obs_data_set_int(vs, "bitrate", videoKbps);
			obs_data_set_int(vs, "keyint_sec", 1); // a receiver joining sees a picture within a second
			obs_data_set_bool(vs, "repeat_headers", true);
			obs_data_set_int(vs, "bf", 0); // B-frames: a delay for nothing here
			if (hardware && encoderAvailable("obs_nvenc_h264_tex")) {
				obs_data_set_string(vs, "preset", "p4");
				obs_data_set_string(vs, "tune", "ll");
				obs_data_set_string(vs, "multipass", "disabled");
				obs_data_set_bool(vs, "lookahead", false); // on by default: 8 frames held, ~235 ms late
				venc = obs_video_encoder_create("obs_nvenc_h264_tex", "RTSP Video", vs, nullptr);
			}
			if (!venc) {
				obs_data_set_string(vs, "preset", "veryfast");
				obs_data_set_string(vs, "tune", "zerolatency");
				venc = obs_video_encoder_create("obs_x264", "RTSP Video", vs, nullptr);
			}
			OBSDataAutoRelease as = obs_data_create();
			obs_data_set_int(as, "bitrate", audioKbps);
			aenc = obs_audio_encoder_create("ffmpeg_aac", "RTSP Audio", as, 0, nullptr);
			OBSDataAutoRelease os = obs_data_create();
			obs_data_set_string(os, "path", streamPath.toUtf8().constData());
			output = obs_output_create(OutputId, "RTSP Output", os, nullptr);
			if (venc && aenc && output) {
				obs_encoder_set_video(venc, video);
				obs_encoder_set_audio(aenc, obs_get_audio());
				obs_output_set_video_encoder(output, venc);
				obs_output_set_audio_encoder(output, aenc, 0);
			}
		}
		if (output && venc && aenc && !obs_output_active(output)) {
			if (obs_output_start(output)) {
				blog(LOG_INFO, "[obsMix RTSP] %s on the air (%s, %d kbps)", streamPath.toUtf8().constData(),
				     obs_encoder_get_id(venc), videoKbps);
				warned = false;
			} else if (!warned) {
				blog(LOG_WARNING, "[obsMix RTSP] %s could not start, trying again", streamPath.toUtf8().constData());
				warned = true;
			}
		}
		started = output && obs_output_active(output);
		if (output)
			dropped = obs_output_get_frames_dropped(output);
		std::unique_lock<std::mutex> lock(mutex);
		wake.wait_for(lock, std::chrono::milliseconds(started ? 500 : 2000), [this] { return quit; });
		if (quit)
			break;
	}
	if (output && obs_output_active(output))
		obs_output_stop(output);
	started = false;
}
