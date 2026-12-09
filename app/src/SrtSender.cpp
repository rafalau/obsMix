#include "SrtSender.hpp"
#include "Engine.hpp" // SrtSettings
#include "SrtLink.hpp"

#include <QJsonDocument>

#include <obs-module.h>
#include <obs.hpp>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/channel_layout.h>
#include <libavutil/mem.h>
}

#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <thread>

namespace {

constexpr size_t MaxQueued = 600; // about 4-5 s of packets: beyond that the network is gone

struct Sender {
	obs_output_t *output = nullptr;
	std::string url;
	bool own = false;          // Linux: our own SRT connection (SrtLink) instead of FFmpeg's, see SrtLink.hpp
	SrtLink::Options options;
	SrtLink link;
	uint8_t *ioBuffer = nullptr; // own: FFmpeg writes the MPEG-TS through it (custom I/O)
	std::thread connectThread, writeThread;
	std::atomic<bool> stopping{false};
	std::atomic<bool> capturing{false}; // data capture began (connected)
	std::atomic<bool> signalled{false}; // a stop was already reported
	std::atomic<int> dropped{0};
	std::atomic<uint64_t> bytes{0};
	AVFormatContext *fmt = nullptr;
	AVStream *video = nullptr, *audio = nullptr;
	std::mutex mutex;
	std::condition_variable wake;
	std::deque<AVPacket *> queue;
};

int interrupted(void *data)
{
	return static_cast<Sender *>(data)->stopping.load() ? 1 : 0;
}

// Own connection: FFmpeg's muxer hands over 1316-byte groups of TS packets, one SRT message each.
int writeToLink(void *opaque, const uint8_t *data, int size)
{
	auto *s = static_cast<Sender *>(opaque);
	for (int done = 0; done < size;) {
		const int n = std::min(1316, size - done);
		if (!s->link.write(data + done, n))
			return AVERROR(EPIPE);
		done += n;
	}
	return size;
}

void copyExtraData(obs_encoder_t *encoder, AVCodecParameters *par)
{
	uint8_t *extra = nullptr;
	size_t size = 0;
	if (obs_encoder_get_extra_data(encoder, &extra, &size) && size > 0) {
		par->extradata = static_cast<uint8_t *>(av_mallocz(size + AV_INPUT_BUFFER_PADDING_SIZE));
		std::memcpy(par->extradata, extra, size);
		par->extradata_size = int(size);
	}
}

void reportStop(Sender *s, int code)
{
	if (s->stopping || s->signalled.exchange(true))
		return;
	obs_output_signal_stop(s->output, code);
}

void freeQueue(Sender *s)
{
	std::lock_guard<std::mutex> lock(s->mutex);
	for (AVPacket *p : s->queue)
		av_packet_free(&p);
	s->queue.clear();
}

void writeLoop(Sender *s)
{
	for (;;) {
		AVPacket *packet = nullptr;
		{
			std::unique_lock<std::mutex> lock(s->mutex);
			s->wake.wait(lock, [s] { return s->stopping || !s->queue.empty(); });
			if (s->stopping)
				return;
			packet = s->queue.front();
			s->queue.pop_front();
		}
		const int size = packet->size;
		const int ret = av_write_frame(s->fmt, packet);
		av_packet_free(&packet);
		if (ret < 0) {
			char text[AV_ERROR_MAX_STRING_SIZE] = {};
			av_strerror(ret, text, sizeof(text));
			blog(LOG_INFO, "[obsMix SRT] connection lost: %s", text);
			reportStop(s, OBS_OUTPUT_DISCONNECTED);
			return;
		}
		s->bytes += uint64_t(size);
	}
}

void connectLoop(Sender *s)
{
	obs_encoder_t *venc = obs_output_get_video_encoder(s->output);
	obs_encoder_t *aenc = obs_output_get_audio_encoder(s->output, 0);
	if (avformat_alloc_output_context2(&s->fmt, nullptr, "mpegts", nullptr) < 0 || !s->fmt || !venc || !aenc) {
		reportStop(s, OBS_OUTPUT_ERROR);
		return;
	}
	s->fmt->interrupt_callback = AVIOInterruptCB{interrupted, s};

	s->video = avformat_new_stream(s->fmt, nullptr);
	s->video->codecpar->codec_type = AVMEDIA_TYPE_VIDEO;
	s->video->codecpar->codec_id = AV_CODEC_ID_H264;
	s->video->codecpar->width = int(obs_encoder_get_width(venc));
	s->video->codecpar->height = int(obs_encoder_get_height(venc));
	copyExtraData(venc, s->video->codecpar);
	const video_output_info *voi = video_output_get_info(obs_encoder_video(venc));
	if (voi)
		s->video->time_base = AVRational{int(voi->fps_den), int(voi->fps_num)};

	s->audio = avformat_new_stream(s->fmt, nullptr);
	s->audio->codecpar->codec_type = AVMEDIA_TYPE_AUDIO;
	s->audio->codecpar->codec_id = AV_CODEC_ID_AAC;
	s->audio->codecpar->sample_rate = int(obs_encoder_get_sample_rate(aenc));
	s->audio->codecpar->frame_size = int(obs_encoder_get_frame_size(aenc));
	av_channel_layout_default(&s->audio->codecpar->ch_layout,
				  int(audio_output_get_channels(obs_encoder_audio(aenc))));
	copyExtraData(aenc, s->audio->codecpar); // the muxer writes ADTS headers from it
	s->audio->time_base = AVRational{1, s->audio->codecpar->sample_rate};

	// Blocks until connected (a listener: until a caller comes); stop interrupts it at once.
	int ret = 0;
	if (s->own) {
		std::string error;
		if (!s->link.open(s->options, [s] { return s->stopping.load(); }, 0, &error)) {
			if (!s->stopping)
				blog(LOG_INFO, "[obsMix SRT] not connected: %s", error.c_str());
			reportStop(s, OBS_OUTPUT_CONNECT_FAILED);
			return;
		}
		s->ioBuffer = static_cast<uint8_t *>(av_malloc(1316));
		s->fmt->pb = avio_alloc_context(s->ioBuffer, 1316, 1, s, nullptr, writeToLink, nullptr);
		if (!s->fmt->pb) {
			reportStop(s, OBS_OUTPUT_ERROR);
			return;
		}
		s->fmt->pb->max_packet_size = 1316;
		s->fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
	} else {
		ret = avio_open2(&s->fmt->pb, s->url.c_str(), AVIO_FLAG_WRITE, &s->fmt->interrupt_callback, nullptr);
	}
	if (ret >= 0)
		ret = avformat_write_header(s->fmt, nullptr);
	if (ret < 0) {
		if (!s->stopping) {
			char text[AV_ERROR_MAX_STRING_SIZE] = {};
			av_strerror(ret, text, sizeof(text));
			blog(LOG_INFO, "[obsMix SRT] not connected: %s", text);
		}
		reportStop(s, OBS_OUTPUT_CONNECT_FAILED);
		return;
	}
	if (s->stopping)
		return;
	blog(LOG_INFO, "[obsMix SRT] connected");
	s->writeThread = std::thread(writeLoop, s);
	s->capturing = true;
	obs_output_begin_data_capture(s->output, 0);
}

// Stops the threads and frees the connection (on stop, and before starting again).
void cleanup(Sender *s)
{
	s->stopping = true;
	s->wake.notify_all();
	if (s->connectThread.joinable())
		s->connectThread.join();
	if (s->writeThread.joinable())
		s->writeThread.join();
	freeQueue(s);
	if (s->fmt) {
		if (s->own && s->fmt->pb) {
			av_freep(&s->fmt->pb->buffer); // the buffer FFmpeg may have swapped for its own
			avio_context_free(&s->fmt->pb);
			s->ioBuffer = nullptr;
		} else if (s->fmt->pb) {
			avio_closep(&s->fmt->pb);
		}
		avformat_free_context(s->fmt);
		s->fmt = nullptr;
	}
	s->video = s->audio = nullptr;
	if (s->ioBuffer) // allocated, the I/O context never made
		av_freep(&s->ioBuffer);
	s->link.close();
}

const char *senderName(void *)
{
	return "obsMix SRT Output";
}

void *senderCreate(obs_data_t *, obs_output_t *output)
{
	auto *s = new Sender;
	s->output = output;
	return s;
}

void senderDestroy(void *data)
{
	auto *s = static_cast<Sender *>(data);
	cleanup(s);
	delete s;
}

bool senderStart(void *data)
{
	auto *s = static_cast<Sender *>(data);
	cleanup(s); // a connection that ended before
	if (!obs_output_can_begin_data_capture(s->output, 0) || !obs_output_initialize_encoders(s->output, 0))
		return false;
	OBSDataAutoRelease settings = obs_output_get_settings(s->output);
	s->url = obs_data_get_string(settings, "url");
	OBSDataAutoRelease srt = obs_data_get_obj(settings, "obsmix_srt");
	const char *json = srt ? obs_data_get_json(srt) : nullptr;
	s->own = json && SrtLink::available();
	if (s->own) {
		const SrtSettings settings = SrtSettings::fromJson(QJsonDocument::fromJson(QByteArray(json)).object());
		s->options = settings.linkOptions();
		s->options.label = obs_output_get_name(s->output);
		s->options.sending = true;
		// 5 times the stream, at least 20 Mbps: a 4 Mbps keyframe goes out in ~20 ms, with room for resending.
		s->options.paceBytesPerSec = std::max<int64_t>(2500000, int64_t(settings.videoKbps + settings.audioKbps) * 625);
	}
	s->stopping = false;
	s->capturing = false;
	s->signalled = false;
	s->bytes = 0;
	s->connectThread = std::thread(connectLoop, s);
	return true;
}

void senderStop(void *data, uint64_t)
{
	auto *s = static_cast<Sender *>(data);
	const bool wasCapturing = s->capturing.exchange(false);
	const bool alreadySignalled = s->signalled.exchange(true);
	cleanup(s);
	if (wasCapturing)
		obs_output_end_data_capture(s->output);
	else if (!alreadySignalled)
		obs_output_signal_stop(s->output, OBS_OUTPUT_SUCCESS);
}

void senderPacket(void *data, encoder_packet *packet)
{
	auto *s = static_cast<Sender *>(data);
	if (!packet || !s->capturing || s->stopping)
		return;
	AVStream *stream = packet->type == OBS_ENCODER_VIDEO ? s->video : s->audio;
	AVPacket *p = av_packet_alloc();
	if (!p || av_new_packet(p, int(packet->size)) < 0) {
		av_packet_free(&p);
		return;
	}
	std::memcpy(p->data, packet->data, packet->size);
	const AVRational from{int(packet->timebase_num), int(packet->timebase_den)};
	p->pts = av_rescale_q(packet->pts, from, stream->time_base);
	p->dts = av_rescale_q(packet->dts, from, stream->time_base);
	p->stream_index = stream->index;
	if (packet->keyframe)
		p->flags |= AV_PKT_FLAG_KEY;
	{
		std::lock_guard<std::mutex> lock(s->mutex);
		if (s->queue.size() >= MaxQueued) {
			av_packet_free(&p); // the network cannot keep up: drop rather than pile up
			s->dropped++;
			return;
		}
		s->queue.push_back(p);
	}
	s->wake.notify_one();
}

uint64_t senderBytes(void *data)
{
	return static_cast<Sender *>(data)->bytes.load();
}

int senderDropped(void *data)
{
	return static_cast<Sender *>(data)->dropped.load();
}

} // namespace

void SrtSender::registerOutput()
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
	info.get_dropped_frames = senderDropped;
	obs_register_output(&info);
}
