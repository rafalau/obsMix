#include "RtspSource.hpp"
#include "NetClock.hpp"
#include "SrtLink.hpp"
#include "SrtInput.hpp"
#include "Engine.hpp" // SrtSettings

#include <obs-module.h>
#include <util/platform.h>
#include <util/threading.h>

#include <QByteArray>
#include <QJsonDocument>
#include <QUrl>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/hwcontext.h>
#include <libavutil/pixdesc.h>
}

namespace {

struct Config {
	std::string host, path, user, password, protocol = "tcp", decoder = "auto";
	int port = 554;
	bool lowDelay = true, freeze = true, audio = true;
	// An SRT input (SrtInput.hpp) instead of RTSP: MPEG-TS over SrtLink.
	bool srt = false;
	SrtLink::Options srtOptions;

	bool operator==(const Config &o) const
	{
		const SrtLink::Options &a = srtOptions, &b = o.srtOptions;
		return host == o.host && path == o.path && user == o.user && password == o.password && protocol == o.protocol &&
		       decoder == o.decoder && port == o.port && lowDelay == o.lowDelay && audio == o.audio && srt == o.srt &&
		       a.mode == b.mode && a.host == b.host && a.port == b.port && a.localPort == b.localPort && a.latencyMs == b.latencyMs &&
		       a.passphrase == b.passphrase && a.keyLength == b.keyLength && a.streamId == b.streamId;
	}
};

struct Receiver {
	obs_source_t *source = nullptr;
	std::thread thread;
	std::atomic<bool> stop{false};
	std::atomic<bool> restart{false}; // settings changed or Reset: reconnect now
	std::atomic<bool> connected{false};
	std::atomic<unsigned long long> videoFrames{0}, audioFrames{0};
	std::atomic<int64_t> deadline{0}; // os_gettime_ns() past which a blocking read gives up (0: none)

	std::mutex mutex; // config only
	Config config;
	std::atomic<bool> freeze{true};

	NetClock clock; // receive thread only
};

constexpr int64_t OpenTimeoutNs = 8000000000LL; // connecting and reading the stream's description
constexpr int64_t ReadTimeoutNs = 5000000000LL; // no packet for this long: the camera is gone

int interruptCallback(void *opaque)
{
	auto *r = static_cast<Receiver *>(opaque);
	if (r->stop || r->restart)
		return 1;
	const int64_t deadline = r->deadline;
	return deadline && int64_t(os_gettime_ns()) > deadline ? 1 : 0;
}

std::string urlOf(const Config &c)
{
	QUrl url;
	url.setScheme(QStringLiteral("rtsp"));
	url.setHost(QString::fromStdString(c.host));
	url.setPort(c.port);
	const QString path = QString::fromStdString(c.path);
	const qsizetype q = path.indexOf(QLatin1Char('?'));
	url.setPath(q < 0 ? path : path.left(q));
	if (q >= 0)
		url.setQuery(path.mid(q + 1));
	if (!c.user.empty()) {
		url.setUserName(QString::fromStdString(c.user));
		url.setPassword(QString::fromStdString(c.password));
	}
	return url.toString(QUrl::FullyEncoded).toStdString();
}

std::string safeUrlOf(const Config &c) // for the log: no password
{
	Config shown = c;
	if (!shown.password.empty())
		shown.password = "***";
	return urlOf(shown);
}

std::string errorText(int code)
{
	char text[AV_ERROR_MAX_STRING_SIZE] = {};
	av_strerror(code, text, sizeof(text));
	return text;
}

// --- GPU decoding -----------------------------------------------------------------------------

AVPixelFormat pickHwFormat(AVCodecContext *ctx, const AVPixelFormat *formats)
{
	const auto wanted = AVPixelFormat(reinterpret_cast<intptr_t>(ctx->opaque));
	for (const AVPixelFormat *f = formats; *f != AV_PIX_FMT_NONE; f++)
		if (*f == wanted)
			return *f;
	// The GPU cannot decode this stream: the first software format.
	for (const AVPixelFormat *f = formats; *f != AV_PIX_FMT_NONE; f++) {
		const AVPixFmtDescriptor *d = av_pix_fmt_desc_get(*f);
		if (d && !(d->flags & AV_PIX_FMT_FLAG_HWACCEL))
			return *f;
	}
	return AV_PIX_FMT_NONE;
}

// The GPU decoders to try for "auto", or the one chosen.
std::vector<AVHWDeviceType> hwTypesFor(const std::string &choice)
{
	if (choice == "cpu")
		return {};
	if (choice != "auto") {
		const AVHWDeviceType t = av_hwdevice_find_type_by_name(choice.c_str());
		return t == AV_HWDEVICE_TYPE_NONE ? std::vector<AVHWDeviceType>{} : std::vector<AVHWDeviceType>{t};
	}
#ifdef _WIN32
	return {AV_HWDEVICE_TYPE_D3D11VA, AV_HWDEVICE_TYPE_DXVA2};
#elif defined(__APPLE__)
	return {AV_HWDEVICE_TYPE_VIDEOTOOLBOX};
#else
	// NVIDIA (NVDEC through CUDA; its VA-API needs an extra driver) first, then VA-API (AMD / Intel).
	return {AV_HWDEVICE_TYPE_CUDA, AV_HWDEVICE_TYPE_VAAPI};
#endif
}

// Opens the video decoder: on the GPU when one works, else on the CPU. Returns the GPU used ("" = CPU).
AVCodecContext *openVideoDecoder(const AVStream *stream, const std::string &choice, std::string *gpu)
{
	const AVCodec *codec = avcodec_find_decoder(stream->codecpar->codec_id);
	if (!codec)
		return nullptr;
	auto make = [&]() -> AVCodecContext * {
		AVCodecContext *ctx = avcodec_alloc_context3(codec);
		if (!ctx)
			return nullptr;
		avcodec_parameters_to_context(ctx, stream->codecpar);
		ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
		ctx->thread_type = FF_THREAD_SLICE; // frame threads would hold frames back
		ctx->thread_count = 0;
		ctx->pkt_timebase = stream->time_base;
		return ctx;
	};
	for (AVHWDeviceType type : hwTypesFor(choice)) {
		AVPixelFormat hwFormat = AV_PIX_FMT_NONE;
		for (int i = 0;; i++) {
			const AVCodecHWConfig *config = avcodec_get_hw_config(codec, i);
			if (!config)
				break;
			if ((config->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX) && config->device_type == type) {
				hwFormat = config->pix_fmt;
				break;
			}
		}
		if (hwFormat == AV_PIX_FMT_NONE)
			continue;
		AVBufferRef *device = nullptr;
		if (av_hwdevice_ctx_create(&device, type, nullptr, nullptr, 0) < 0)
			continue;
		AVCodecContext *ctx = make();
		if (!ctx) {
			av_buffer_unref(&device);
			continue;
		}
		ctx->hw_device_ctx = device; // the context owns it now
		ctx->opaque = reinterpret_cast<void *>(intptr_t(hwFormat));
		ctx->get_format = pickHwFormat;
		if (avcodec_open2(ctx, codec, nullptr) == 0) {
			*gpu = av_hwdevice_get_type_name(type);
			return ctx;
		}
		avcodec_free_context(&ctx);
	}
	AVCodecContext *ctx = make();
	if (ctx && avcodec_open2(ctx, codec, nullptr) < 0)
		avcodec_free_context(&ctx);
	gpu->clear();
	return ctx;
}

// --- Output to libobs -------------------------------------------------------------------------

bool videoFormatOf(int pixfmt, video_format *format, bool *fullRange)
{
	*fullRange = false;
	switch (pixfmt) {
	case AV_PIX_FMT_NV12:
		*format = VIDEO_FORMAT_NV12;
		return true;
	case AV_PIX_FMT_YUVJ420P:
		*fullRange = true;
		[[fallthrough]];
	case AV_PIX_FMT_YUV420P:
		*format = VIDEO_FORMAT_I420;
		return true;
	case AV_PIX_FMT_YUVJ422P:
		*fullRange = true;
		[[fallthrough]];
	case AV_PIX_FMT_YUV422P:
		*format = VIDEO_FORMAT_I422;
		return true;
	case AV_PIX_FMT_YUVJ444P:
		*fullRange = true;
		[[fallthrough]];
	case AV_PIX_FMT_YUV444P:
		*format = VIDEO_FORMAT_I444;
		return true;
	case AV_PIX_FMT_YUYV422:
		*format = VIDEO_FORMAT_YUY2;
		return true;
	case AV_PIX_FMT_UYVY422:
		*format = VIDEO_FORMAT_UYVY;
		return true;
	case AV_PIX_FMT_P010LE:
		*format = VIDEO_FORMAT_P010;
		return true;
	case AV_PIX_FMT_BGRA:
		*format = VIDEO_FORMAT_BGRA;
		*fullRange = true;
		return true;
	default:
		return false;
	}
}

void outputVideo(Receiver *r, const AVFrame *f, int64_t senderNs, bool *warned)
{
	video_format format;
	bool fullRange = false;
	if (!videoFormatOf(f->format, &format, &fullRange)) {
		if (!*warned) {
			const char *name = av_get_pix_fmt_name(AVPixelFormat(f->format));
			blog(LOG_WARNING, "[obsMix RTSP] '%s': picture format %s is not supported", obs_source_get_name(r->source),
			     name ? name : "?");
			*warned = true;
		}
		return;
	}
	if (f->color_range == AVCOL_RANGE_JPEG)
		fullRange = true;
	obs_source_frame frame = {};
	frame.format = format;
	frame.width = uint32_t(f->width);
	frame.height = uint32_t(f->height);
	for (int i = 0; i < MAX_AV_PLANES && i < AV_NUM_DATA_POINTERS; i++) {
		frame.data[i] = f->data[i];
		frame.linesize[i] = uint32_t(std::max(0, f->linesize[i]));
	}
	frame.full_range = fullRange;
	const bool bt709 = f->colorspace == AVCOL_SPC_BT709 ||
			   (f->colorspace == AVCOL_SPC_UNSPECIFIED && f->height >= 720);
	video_format_get_parameters_for_format(bt709 ? VIDEO_CS_709 : VIDEO_CS_601,
					       fullRange ? VIDEO_RANGE_FULL : VIDEO_RANGE_PARTIAL, format, frame.color_matrix,
					       frame.color_range_min, frame.color_range_max);
	frame.timestamp = r->clock.local(senderNs);
	if (r->clock.takeNewTimeline())
		obs_source_resync_async_media(r->source); // connected / settled: a new timeline (NetClock.hpp)
	obs_source_output_video(r->source, &frame);
	r->videoFrames++;
}

bool audioFormatOf(int sampleFormat, audio_format *format)
{
	switch (sampleFormat) {
	case AV_SAMPLE_FMT_U8:
		*format = AUDIO_FORMAT_U8BIT;
		return true;
	case AV_SAMPLE_FMT_S16:
		*format = AUDIO_FORMAT_16BIT;
		return true;
	case AV_SAMPLE_FMT_S32:
		*format = AUDIO_FORMAT_32BIT;
		return true;
	case AV_SAMPLE_FMT_FLT:
		*format = AUDIO_FORMAT_FLOAT;
		return true;
	case AV_SAMPLE_FMT_U8P:
		*format = AUDIO_FORMAT_U8BIT_PLANAR;
		return true;
	case AV_SAMPLE_FMT_S16P:
		*format = AUDIO_FORMAT_16BIT_PLANAR;
		return true;
	case AV_SAMPLE_FMT_S32P:
		*format = AUDIO_FORMAT_32BIT_PLANAR;
		return true;
	case AV_SAMPLE_FMT_FLTP:
		*format = AUDIO_FORMAT_FLOAT_PLANAR;
		return true;
	default:
		return false;
	}
}

void outputAudio(Receiver *r, const AVFrame *f, int64_t senderNs)
{
	audio_format format;
	const int channels = f->ch_layout.nb_channels;
	if (!audioFormatOf(f->format, &format) || channels <= 0 || f->nb_samples <= 0 || f->sample_rate <= 0)
		return;
	obs_source_audio audio = {};
	const bool planar = av_sample_fmt_is_planar(AVSampleFormat(f->format));
	const int planes = planar ? std::min(channels, MAX_AV_PLANES) : 1;
	for (int i = 0; i < planes; i++)
		audio.data[i] = f->extended_data[i];
	audio.frames = uint32_t(f->nb_samples);
	audio.samples_per_sec = uint32_t(f->sample_rate);
	audio.format = format;
	audio.speakers = channels == 1 ? SPEAKERS_MONO
			 : channels == 2 ? SPEAKERS_STEREO
			 : channels <= 4 ? SPEAKERS_4POINT0
			 : channels <= 6 ? SPEAKERS_5POINT1
					 : SPEAKERS_7POINT1;
	audio.timestamp = r->clock.audio(senderNs, f->nb_samples, f->sample_rate);
	if (r->clock.takeNewTimeline())
		obs_source_resync_async_media(r->source);
	obs_source_output_audio(r->source, &audio);
	r->audioFrames++;
}

int64_t nsOf(int64_t pts, AVRational base)
{
	return av_rescale_q(pts, base, AVRational{1, 1000000000});
}

// SRT: FFmpeg reads the MPEG-TS from our SrtLink (custom I/O).
struct SrtReader {
	Receiver *r = nullptr;
	SrtLink link;
	AVIOContext *io = nullptr;
	uint8_t message[1500];
	int have = 0, used = 0;

	~SrtReader()
	{
		if (io) {
			av_freep(&io->buffer);
			avio_context_free(&io);
		}
	}
};

int srtRead(void *opaque, uint8_t *buffer, int size)
{
	auto *s = static_cast<SrtReader *>(opaque);
	while (s->used >= s->have) {
		if (s->r->stop || s->r->restart)
			return AVERROR_EXIT;
		const int64_t deadline = s->r->deadline;
		if (deadline && int64_t(os_gettime_ns()) > deadline)
			return AVERROR(ETIMEDOUT);
		const int n = s->link.read(s->message, int(sizeof(s->message)));
		if (n < 0)
			return AVERROR_EOF; // the other side went away
		s->have = n;
		s->used = 0;
	}
	const int n = std::min(size, s->have - s->used);
	std::memcpy(buffer, s->message + s->used, size_t(n));
	s->used += n;
	return n;
}

// --- The receive thread -----------------------------------------------------------------------

// One connection, until it drops, the settings change or the source goes away.
void runConnection(Receiver *r, const Config &c)
{
	const char *name = obs_source_get_name(r->source);
	AVFormatContext *fmt = avformat_alloc_context();
	if (!fmt)
		return;
	fmt->interrupt_callback = {interruptCallback, r};
	AVDictionary *opts = nullptr;
	std::unique_ptr<SrtReader> srt;
	const AVInputFormat *format = nullptr;
	if (c.srt) {
		// SRT: our own connection; FFmpeg only demuxes the MPEG-TS it carries (custom I/O).
		srt = std::make_unique<SrtReader>();
		srt->r = r;
		std::string error;
		const int64_t timeout = c.srtOptions.mode == SrtLink::Mode::Listener ? 0 : OpenTimeoutNs;
		SrtLink::Options options = c.srtOptions;
		options.label = name;
		if (!srt->link.open(options, [r] { return r->stop || r->restart; }, timeout, &error)) {
			if (!r->stop && !r->restart)
				blog(LOG_WARNING, "[obsMix SRT] '%s': could not connect (%s)", name, error.c_str());
			avformat_free_context(fmt);
			return;
		}
		blog(LOG_INFO, "[obsMix SRT] '%s': connected", name);
		const int size = 64 * 1024;
		auto *buffer = static_cast<unsigned char *>(av_malloc(size));
		fmt->pb = avio_alloc_context(buffer, size, 0, srt.get(), srtRead, nullptr, nullptr);
		if (!fmt->pb) {
			av_free(buffer);
			avformat_free_context(fmt);
			return;
		}
		srt->io = fmt->pb;
		fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
		format = av_find_input_format("mpegts");
	} else {
		if (c.protocol == "tcp" || c.protocol == "udp")
			av_dict_set(&opts, "rtsp_transport", c.protocol.c_str(), 0);
		av_dict_set(&opts, "timeout", "5000000", 0); // socket timeout (us)
	}
	if (c.lowDelay) {
		av_dict_set(&opts, "fflags", "nobuffer", 0);
		av_dict_set(&opts, "flags", "low_delay", 0);
		av_dict_set(&opts, "max_delay", "100000", 0);
		av_dict_set(&opts, "reorder_queue_size", "0", 0);
	}
	av_dict_set(&opts, "probesize", "1000000", 0);
	av_dict_set(&opts, "analyzeduration", "1000000", 0);

	const std::string url = c.srt ? std::string() : urlOf(c);
	r->deadline = int64_t(os_gettime_ns()) + OpenTimeoutNs;
	int err = avformat_open_input(&fmt, c.srt ? nullptr : url.c_str(), format, &opts); // frees fmt on failure
	av_dict_free(&opts);
	if (err < 0) {
		if (!r->stop && !r->restart)
			blog(LOG_WARNING, "[obsMix %s] '%s': could not connect to %s (%s)", c.srt ? "SRT" : "RTSP", name,
			     c.srt ? "the stream" : safeUrlOf(c).c_str(), errorText(err).c_str());
		return; // `srt` (and its I/O) goes with this scope
	}
	if ((err = avformat_find_stream_info(fmt, nullptr)) < 0) {
		blog(LOG_WARNING, "[obsMix %s] '%s': no stream description (%s)", c.srt ? "SRT" : "RTSP", name,
		     errorText(err).c_str());
		avformat_close_input(&fmt);
		return;
	}
	const int videoIndex = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
	const int audioIndex = c.audio ? av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, videoIndex, nullptr, 0) : -1;

	std::string gpu;
	AVCodecContext *video = videoIndex >= 0 ? openVideoDecoder(fmt->streams[videoIndex], c.decoder, &gpu) : nullptr;
	AVCodecContext *audio = nullptr;
	if (audioIndex >= 0) {
		const AVStream *s = fmt->streams[audioIndex];
		if (const AVCodec *codec = avcodec_find_decoder(s->codecpar->codec_id)) {
			audio = avcodec_alloc_context3(codec);
			avcodec_parameters_to_context(audio, s->codecpar);
			audio->pkt_timebase = s->time_base;
			if (avcodec_open2(audio, codec, nullptr) < 0)
				avcodec_free_context(&audio);
		}
	}
	if (!video && !audio) {
		blog(LOG_WARNING, "[obsMix RTSP] '%s': no picture or sound that can be decoded", name);
		avformat_close_input(&fmt);
		return;
	}
	if (video)
		blog(LOG_INFO, "[obsMix %s] '%s': connected to %s - %s %dx%d, decoded on the %s%s%s", c.srt ? "SRT" : "RTSP", name,
		     c.srt ? "the stream" : safeUrlOf(c).c_str(), avcodec_get_name(video->codec_id), video->width, video->height,
		     gpu.empty() ? "CPU" : "GPU (", gpu.c_str(), gpu.empty() ? "" : ")");
	if (audio)
		blog(LOG_INFO, "[obsMix RTSP] '%s': sound %s, %d Hz, %d channels", name, avcodec_get_name(audio->codec_id),
		     audio->sample_rate, audio->ch_layout.nb_channels);
	r->connected = true;
	r->clock = NetClock();

	AVPacket *packet = av_packet_alloc();
	AVFrame *frame = av_frame_alloc();
	AVFrame *cpuFrame = av_frame_alloc();
	bool keyframeSeen = false, warned = false;
	const AVRational videoBase = videoIndex >= 0 ? fmt->streams[videoIndex]->time_base : AVRational{1, 90000};
	const AVRational audioBase = audioIndex >= 0 ? fmt->streams[audioIndex]->time_base : AVRational{1, 48000};
	// The deadline moves only when picture or sound arrives: once interrupted, FFmpeg may still hand
	// back packets it had queued, which must not count as the camera being alive.
	r->deadline = int64_t(os_gettime_ns()) + ReadTimeoutNs;
	while (!r->stop && !r->restart) {
		err = av_read_frame(fmt, packet);
		if (int64_t(os_gettime_ns()) > r->deadline) {
			blog(LOG_WARNING, "[obsMix %s] '%s': nothing received for %d s: connecting again", c.srt ? "SRT" : "RTSP", name,
			     int(ReadTimeoutNs / 1000000000LL));
			if (err >= 0)
				av_packet_unref(packet);
			break;
		}
		if (err < 0) {
			if (!r->stop && !r->restart)
				blog(LOG_WARNING, "[obsMix %s] '%s': the stream stopped (%s)", c.srt ? "SRT" : "RTSP", name, errorText(err).c_str());
			break;
		}
		if (packet->size > 0 && (packet->stream_index == videoIndex || packet->stream_index == audioIndex))
			r->deadline = int64_t(os_gettime_ns()) + ReadTimeoutNs;
		if (video && packet->stream_index == videoIndex) {
			// Until the first keyframe, frames would show as grey smears: wait for it.
			if (!keyframeSeen && !(packet->flags & AV_PKT_FLAG_KEY)) {
				av_packet_unref(packet);
				continue;
			}
			keyframeSeen = true;
			if (avcodec_send_packet(video, packet) >= 0) {
				while (avcodec_receive_frame(video, frame) >= 0) {
					if (frame->flags & AV_FRAME_FLAG_CORRUPT || frame->decode_error_flags) {
						av_frame_unref(frame);
						continue; // a broken frame is not shown
					}
					const AVFrame *shown = frame;
					if (frame->hw_frames_ctx) {
						av_frame_unref(cpuFrame);
						if (av_hwframe_transfer_data(cpuFrame, frame, 0) < 0) {
							av_frame_unref(frame);
							continue;
						}
						cpuFrame->color_range = frame->color_range;
						cpuFrame->colorspace = frame->colorspace;
						shown = cpuFrame;
					}
					const int64_t pts = frame->best_effort_timestamp;
					const int64_t ns = pts == AV_NOPTS_VALUE ? int64_t(os_gettime_ns()) : nsOf(pts, videoBase);
					outputVideo(r, shown, ns, &warned);
					av_frame_unref(frame);
				}
			}
		} else if (audio && packet->stream_index == audioIndex) {
			if (avcodec_send_packet(audio, packet) >= 0) {
				while (avcodec_receive_frame(audio, frame) >= 0) {
					const int64_t pts = frame->best_effort_timestamp;
					const int64_t ns = pts == AV_NOPTS_VALUE ? int64_t(os_gettime_ns()) : nsOf(pts, audioBase);
					outputAudio(r, frame, ns);
					av_frame_unref(frame);
				}
			}
		}
		av_packet_unref(packet);
	}
	r->connected = false;
	r->deadline = 0;
	av_frame_free(&cpuFrame);
	av_frame_free(&frame);
	av_packet_free(&packet);
	avcodec_free_context(&video);
	avcodec_free_context(&audio);
	avformat_close_input(&fmt);
}

void receiveLoop(Receiver *r)
{
	os_set_thread_name("obsmix-rtsp-recv");
	int failures = 0;
	while (!r->stop) {
		r->restart = false;
		Config c;
		{
			std::lock_guard<std::mutex> lock(r->mutex);
			c = r->config;
		}
		if (c.host.empty()) {
			std::this_thread::sleep_for(std::chrono::milliseconds(200));
			continue;
		}
		const unsigned long long before = r->videoFrames + r->audioFrames;
		runConnection(r, c);
		if (r->stop)
			break;
		if (!r->freeze)
			obs_source_output_video(r->source, nullptr); // the picture goes while reconnecting
		if (r->restart) {
			failures = 0;
			continue; // settings changed or Reset: at once
		}
		// Dropped after frames came: try again soon; repeated failures wait longer (up to 5 s).
		failures = r->videoFrames + r->audioFrames > before ? 0 : std::min(failures + 1, 5);
		const auto wait = std::chrono::milliseconds(failures ? 1000 * failures : 500);
		const auto until = std::chrono::steady_clock::now() + wait;
		while (!r->stop && !r->restart && std::chrono::steady_clock::now() < until)
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
}

// --- obs_source_info --------------------------------------------------------------------------

const char *rtspName(void *)
{
	return "obsMix RTSP";
}

void rtspUpdate(void *data, obs_data_t *settings)
{
	auto *r = static_cast<Receiver *>(data);
	Config c;
	c.host = obs_data_get_string(settings, "rtsp_host");
	c.port = int(obs_data_get_int(settings, "rtsp_port"));
	c.path = obs_data_get_string(settings, "rtsp_stream");
	c.user = obs_data_get_string(settings, "rtsp_user");
	c.password = obs_data_get_string(settings, "rtsp_pass");
	c.protocol = obs_data_get_string(settings, "rtsp_protocol");
	c.decoder = obs_data_get_string(settings, "hw_decode");
	c.lowDelay = obs_data_get_bool(settings, "unbuffered");
	c.freeze = obs_data_get_bool(settings, "freeze_on_disconnect");
	c.audio = !obs_data_get_bool(settings, "obsmix_no_audio");
	r->freeze = c.freeze;
	// Frames are always queued and shown on the camera's own timestamps (NetClock, ~40 ms ahead of the
	// arrival), like NDI: shown as they arrive, the network's jitter made movement judder (two frames in
	// one tick, then none). "Low delay" only keeps FFmpeg from buffering.
	obs_source_set_async_unbuffered(r->source, false);
	std::lock_guard<std::mutex> lock(r->mutex);
	if (!(c == r->config)) {
		r->config = c;
		r->restart = true;
	}
}

// SRT input: the settings Add Input > Stream / SRT keeps in "obsmix_srt" (SrtSettings, docs/20).
void srtUpdate(void *data, obs_data_t *settings)
{
	auto *r = static_cast<Receiver *>(data);
	OBSDataAutoRelease json = obs_data_get_obj(settings, "obsmix_srt");
	const char *text = json ? obs_data_get_json(json) : nullptr;
	const SrtSettings srt = SrtSettings::fromJson(QJsonDocument::fromJson(QByteArray(text ? text : "{}")).object());
	Config c;
	c.srt = true;
	c.host = "srt"; // anything: an empty host means "not set up"
	c.decoder = srt.hardwareDecoder ? "auto" : "cpu";
	c.audio = !obs_data_get_bool(settings, "obsmix_no_audio");
	c.srtOptions = srt.linkOptions();
	r->freeze = c.freeze;
	obs_source_set_async_unbuffered(r->source, false); // shown on the stream's own timestamps (smooth)
	std::lock_guard<std::mutex> lock(r->mutex);
	if (!(c == r->config)) {
		r->config = c;
		r->restart = true;
	}
}

void *srtCreate(obs_data_t *settings, obs_source_t *source)
{
	auto *r = new Receiver;
	r->source = source;
	srtUpdate(r, settings);
	r->thread = std::thread(receiveLoop, r);
	return r;
}

const char *srtName(void *)
{
	return "obsMix SRT";
}

void *rtspCreate(obs_data_t *settings, obs_source_t *source)
{
	auto *r = new Receiver;
	r->source = source;
	rtspUpdate(r, settings);
	r->thread = std::thread(receiveLoop, r);
	return r;
}

void rtspDestroy(void *data)
{
	auto *r = static_cast<Receiver *>(data);
	r->stop = true; // interrupts a blocking connect / read at once
	if (r->thread.joinable())
		r->thread.join();
	delete r;
}

void rtspDefaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "rtsp_port", 554);
	obs_data_set_default_string(settings, "rtsp_stream", "/1");
	obs_data_set_default_string(settings, "rtsp_protocol", "tcp");
	obs_data_set_default_string(settings, "hw_decode", "auto");
	obs_data_set_default_bool(settings, "unbuffered", true);
	obs_data_set_default_bool(settings, "freeze_on_disconnect", true);
}

Receiver *receiverOf(obs_source_t *source)
{
	if (!source)
		return nullptr;
	const char *id = obs_source_get_unversioned_id(source);
	if (std::strcmp(id, Rtsp::SourceId) != 0 && std::strcmp(id, SrtInput::SourceId) != 0)
		return nullptr;
	return static_cast<Receiver *>(obs_obj_get_data(source));
}

} // namespace

void Rtsp::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	info.get_name = rtspName;
	info.create = rtspCreate;
	info.destroy = rtspDestroy;
	info.update = rtspUpdate;
	info.get_defaults = rtspDefaults;
	obs_register_source(&info);
}

void Rtsp::reconnect(obs_source_t *source)
{
	if (Receiver *r = receiverOf(source))
		r->restart = true;
}

bool Rtsp::connected(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r && r->connected;
}

unsigned long long Rtsp::videoFrames(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r ? r->videoFrames.load() : 0;
}

unsigned long long Rtsp::audioFrames(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r ? r->audioFrames.load() : 0;
}

void SrtInput::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	info.get_name = srtName;
	info.create = srtCreate;
	info.destroy = rtspDestroy;
	info.update = srtUpdate;
	obs_register_source(&info);
}

void SrtInput::reconnect(obs_source_t *source)
{
	Rtsp::reconnect(source);
}

bool SrtInput::receiving(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r && r->connected && r->videoFrames + r->audioFrames > 0;
}
