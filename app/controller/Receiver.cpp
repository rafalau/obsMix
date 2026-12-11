#include "Receiver.hpp"

#include "NdiLoad.hpp"
#include "SrtLink.hpp"

#include <util/platform.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswresample/swresample.h>
#include <libswscale/swscale.h>
}

#include <QObject>

#include <chrono>
#include <vector>

namespace {

constexpr int64_t OpenTimeoutNs = 5'000'000'000;
constexpr int64_t NoSignalNs = 3'000'000'000; // no picture for this long: connect again
constexpr int MaxFps = 30;                    // pictures handed to the widget (enough for a monitor)

// Every n-th picture, n from the feed's frame rate (60 → every 2nd): an even cadence, never the uneven
// one of dropping by the clock.
int pictureStep(double fps)
{
	return fps > MaxFps + 1 ? int(fps / MaxFps + 0.5) : 1;
}

// Scales a picture to the widget's size in real pixels (libswscale, on the receive thread). Area averaging
// when shrinking (bilinear left 1080p shrunk to a small screen jagged and soft), bicubic when enlarging.
struct Scaler {
	SwsContext *sws = nullptr;
	~Scaler() { sws_freeContext(sws); }
	QImage scale(const uint8_t *const data[], const int linesize[], int w, int h, AVPixelFormat format, const QSize &box)
	{
		const QSize out = QSize(w, h).scaled(box, Qt::KeepAspectRatio).expandedTo(QSize(16, 16));
		const int how = out.width() < w ? SWS_AREA : SWS_BICUBIC;
		sws = sws_getCachedContext(sws, w, h, format, out.width(), out.height(), AV_PIX_FMT_BGRA, how | SWS_ACCURATE_RND,
					   nullptr, nullptr, nullptr);
		if (!sws)
			return {};
		QImage image(out, QImage::Format_RGB32);
		uint8_t *dst[4] = {image.bits(), nullptr, nullptr, nullptr};
		int stride[4] = {int(image.bytesPerLine()), 0, 0, 0};
		sws_scale(sws, data, linesize, 0, h, dst, stride);
		return image;
	}
};

// Any sound → 48 kHz stereo float (libswresample), for the speaker.
struct Resampler {
	SwrContext *swr = nullptr;
	int inRate = 0, inChannels = 0, inFormat = -1;
	std::vector<float> out;
	~Resampler() { swr_free(&swr); }
	// Returns the frames written to `out`.
	int convert(const uint8_t *const *in, int frames, int rate, int channels, AVSampleFormat format)
	{
		if (!swr || rate != inRate || channels != inChannels || format != inFormat) {
			swr_free(&swr);
			AVChannelLayout inLayout, outLayout = AV_CHANNEL_LAYOUT_STEREO;
			av_channel_layout_default(&inLayout, channels);
			if (swr_alloc_set_opts2(&swr, &outLayout, AV_SAMPLE_FMT_FLT, 48000, &inLayout, format, rate, 0, nullptr) < 0 ||
			    swr_init(swr) < 0) {
				swr_free(&swr);
				return 0;
			}
			inRate = rate;
			inChannels = channels;
			inFormat = format;
		}
		const int room = int(swr_get_out_samples(swr, frames)) + 32;
		if (int(out.size()) < room * 2)
			out.resize(size_t(room) * 2);
		uint8_t *dst = reinterpret_cast<uint8_t *>(out.data());
		const int n = swr_convert(swr, &dst, room, in, frames);
		return std::max(n, 0);
	}
};

// ---- NDI runtime and discovery (shared by every Return widget)

const NDIlib_v6 *ndiApi()
{
	static QString error;
	static const NDIlib_v6 *api = NdiLoad::load(&error);
	return api;
}

struct Finder {
	std::mutex lock;
	QStringList names;
	std::thread thread;
	std::atomic<bool> stop{false};

	Finder()
	{
		thread = std::thread([this] {
			const NDIlib_v6 *ndi = ndiApi();
			if (!ndi)
				return;
			NDIlib_find_create_t create{};
			create.show_local_sources = true;
			NDIlib_find_instance_t find = ndi->find_create_v2(&create);
			if (!find)
				return;
			while (!stop) {
				ndi->find_wait_for_sources(find, 1000);
				uint32_t n = 0;
				const NDIlib_source_t *sources = ndi->find_get_current_sources(find, &n);
				QStringList now;
				for (uint32_t i = 0; i < n; i++)
					now << QString::fromUtf8(sources[i].p_ndi_name);
				std::lock_guard<std::mutex> l(lock);
				names = now;
			}
			ndi->find_destroy(find);
		});
	}
	~Finder()
	{
		stop = true;
		if (thread.joinable())
			thread.join();
	}
};

Finder &finder()
{
	static Finder f;
	return f;
}

// ---- SRT: obsMix's own connection; FFmpeg demuxes the MPEG-TS it carries (as RtspSource does).

struct SrtReader {
	SrtLink link;
	const std::atomic<bool> *stopping = nullptr;
	uint8_t message[1500];
	int have = 0, used = 0;
	int64_t deadline = 0;
};

int srtRead(void *opaque, uint8_t *buffer, int size)
{
	auto *s = static_cast<SrtReader *>(opaque);
	while (s->used >= s->have) {
		if (*s->stopping)
			return AVERROR_EXIT;
		if (s->deadline && int64_t(os_gettime_ns()) > s->deadline)
			return AVERROR(ETIMEDOUT);
		const int n = s->link.read(s->message, int(sizeof(s->message)));
		if (n < 0)
			return AVERROR_EOF;
		s->have = n;
		s->used = 0;
	}
	const int n = std::min(size, s->have - s->used);
	memcpy(buffer, s->message + s->used, size_t(n));
	s->used += n;
	return n;
}

struct Interrupt {
	const std::atomic<bool> *stopping;
	int64_t deadline = 0;
};

int interruptCallback(void *opaque)
{
	auto *i = static_cast<Interrupt *>(opaque);
	return *i->stopping || (i->deadline && int64_t(os_gettime_ns()) > i->deadline) ? 1 : 0;
}

} // namespace

Receiver::Receiver(PictureFn onPicture_, StatusFn onStatus_, AudioFn onAudio_)
	: onPicture(std::move(onPicture_)), onStatus(std::move(onStatus_)), onAudio(std::move(onAudio_))
{
}

Receiver::~Receiver()
{
	stop();
}

void Receiver::start(const Config &config)
{
	stop();
	stopping = false;
	worker = std::thread([this, config] { run(config); });
}

void Receiver::stop()
{
	stopping = true;
	if (worker.joinable())
		worker.join();
}

void Receiver::setSize(const QSize &s)
{
	std::lock_guard<std::mutex> l(sizeMutex);
	size = s.isValid() && !s.isEmpty() ? s : QSize(640, 360);
}

QSize Receiver::wanted() const
{
	std::lock_guard<std::mutex> l(sizeMutex);
	return size;
}

QStringList Receiver::ndiSources()
{
	Finder &f = finder();
	std::lock_guard<std::mutex> l(f.lock);
	return f.names;
}

bool Receiver::ndiAvailable(QString *error)
{
	if (ndiApi())
		return true;
	if (error)
		*error = QObject::tr("NDI runtime not installed (NDI Tools / NDI Runtime)");
	return false;
}

void Receiver::run(Config config)
{
	while (!stopping) {
		onStatus(QObject::tr("Connecting..."));
		if (config.kind == Kind::Ndi)
			runNdi(config);
		else
			runFfmpeg(config);
		if (stopping)
			break;
		onStatus(failure.isEmpty() ? QObject::tr("No signal: trying again") : QObject::tr("No signal (%1): trying again").arg(failure));
		failure.clear();
		for (int i = 0; i < 10 && !stopping; i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(100)); // 1 s between attempts
	}
}

// ---- RTSP and SRT through FFmpeg (software decoding: a monitor picture)

void Receiver::runFfmpeg(const Config &c)
{
	AVFormatContext *fmt = avformat_alloc_context();
	if (!fmt)
		return;
	Interrupt interrupt{&stopping, int64_t(os_gettime_ns()) + OpenTimeoutNs};
	fmt->interrupt_callback = {interruptCallback, &interrupt};
	AVDictionary *opts = nullptr;
	std::unique_ptr<SrtReader> srt;
	const AVInputFormat *format = nullptr;
	if (c.kind == Kind::Srt) {
		srt = std::make_unique<SrtReader>();
		srt->stopping = &stopping;
		SrtLink::Options o;
		o.mode = c.listener ? SrtLink::Mode::Listener : SrtLink::Mode::Caller;
		o.host = c.host.toStdString();
		o.port = c.port;
		o.latencyMs = c.latencyMs;
		o.passphrase = c.passphrase.toStdString();
		o.label = "Controller return";
		std::string error;
		if (!srt->link.open(o, [this] { return bool(stopping); }, c.listener ? 0 : OpenTimeoutNs, &error)) {
			failure = QString::fromStdString(error);
			avformat_free_context(fmt);
			return;
		}
		const int size = 64 * 1024;
		auto *buffer = static_cast<unsigned char *>(av_malloc(size));
		fmt->pb = avio_alloc_context(buffer, size, 0, srt.get(), srtRead, nullptr, nullptr);
		if (!fmt->pb) {
			av_free(buffer);
			avformat_free_context(fmt);
			return;
		}
		fmt->flags |= AVFMT_FLAG_CUSTOM_IO;
		format = av_find_input_format("mpegts");
	}
	else {
		// RTSP: FFmpeg's choice (UDP, then TCP), as obsMix's RTSP input on "Auto".
		av_dict_set(&opts, "timeout", "5000000", 0);
	}
	// Low delay, as obsMix's RTSP source.
	av_dict_set(&opts, "fflags", "nobuffer", 0);
	av_dict_set(&opts, "flags", "low_delay", 0);
	av_dict_set(&opts, "max_delay", "100000", 0);
	av_dict_set(&opts, "reorder_queue_size", "0", 0);
	av_dict_set(&opts, "probesize", "1000000", 0);
	av_dict_set(&opts, "analyzeduration", "1000000", 0);
	const QByteArray url = c.url.trimmed().toUtf8();
	AVIOContext *customIo = fmt->pb;
	int err = avformat_open_input(&fmt, c.kind == Kind::Srt ? nullptr : url.constData(), format, &opts);
	av_dict_free(&opts);
	auto freeIo = [&customIo] {
		if (customIo) {
			av_freep(&customIo->buffer);
			avio_context_free(&customIo);
		}
	};
	if (err < 0) {
		char text[AV_ERROR_MAX_STRING_SIZE] = {};
		av_strerror(err, text, sizeof(text));
		failure = QString::fromUtf8(text);
		freeIo();
		return;
	}
	interrupt.deadline = int64_t(os_gettime_ns()) + OpenTimeoutNs;
	if (avformat_find_stream_info(fmt, nullptr) < 0) {
		failure = QStringLiteral("no picture in the feed");
		avformat_close_input(&fmt);
		freeIo();
		return;
	}
	const int stream = av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
	const AVCodec *codec = stream >= 0 ? avcodec_find_decoder(fmt->streams[stream]->codecpar->codec_id) : nullptr;
	AVCodecContext *dec = codec ? avcodec_alloc_context3(codec) : nullptr;
	if (!dec || avcodec_parameters_to_context(dec, fmt->streams[stream]->codecpar) < 0 || avcodec_open2(dec, codec, nullptr) < 0) {
		avcodec_free_context(&dec);
		avformat_close_input(&fmt);
		freeIo();
		return;
	}
	dec->flags |= AV_CODEC_FLAG_LOW_DELAY;
	// The sound, decoded only while it is on.
	const int audioStream = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, stream, nullptr, 0);
	const AVCodec *audioCodec = audioStream >= 0 ? avcodec_find_decoder(fmt->streams[audioStream]->codecpar->codec_id) : nullptr;
	AVCodecContext *audioDec = audioCodec ? avcodec_alloc_context3(audioCodec) : nullptr;
	if (audioDec && (avcodec_parameters_to_context(audioDec, fmt->streams[audioStream]->codecpar) < 0 ||
			 avcodec_open2(audioDec, audioCodec, nullptr) < 0))
		avcodec_free_context(&audioDec);
	AVRational rate = fmt->streams[stream]->avg_frame_rate;
	if (rate.num <= 0 || rate.den <= 0)
		rate = fmt->streams[stream]->r_frame_rate;
	const int step = rate.num > 0 && rate.den > 0 ? pictureStep(av_q2d(rate)) : 1;
	AVPacket *pkt = av_packet_alloc();
	AVFrame *frame = av_frame_alloc();
	Scaler scaler;
	Resampler resampler;
	bool shown = false;
	int64_t count = 0;
	while (!stopping) {
		interrupt.deadline = int64_t(os_gettime_ns()) + NoSignalNs;
		if (srt)
			srt->deadline = interrupt.deadline;
		const int read = av_read_frame(fmt, pkt);
		if (read < 0) {
			char text[AV_ERROR_MAX_STRING_SIZE] = {};
			av_strerror(read, text, sizeof(text));
			failure = QString::fromUtf8(text);
			break;
		}
		if (pkt->stream_index == audioStream && audioDec && audioOn) {
			avcodec_send_packet(audioDec, pkt);
			av_packet_unref(pkt);
			while (avcodec_receive_frame(audioDec, frame) == 0) {
				const int n = resampler.convert(frame->extended_data, frame->nb_samples, frame->sample_rate,
								frame->ch_layout.nb_channels, AVSampleFormat(frame->format));
				if (n > 0)
					onAudio(resampler.out.data(), n);
			}
			continue;
		}
		if (pkt->stream_index != stream) {
			av_packet_unref(pkt);
			continue;
		}
		avcodec_send_packet(dec, pkt);
		av_packet_unref(pkt);
		while (avcodec_receive_frame(dec, frame) == 0) {
			if (count++ % step)
				continue; // a monitor: never more than 30 pictures a second
			if (!shown)
				onStatus(QString()); // the first picture: the state text goes
			shown = true;
			const QImage image = scaler.scale(frame->data, frame->linesize, frame->width, frame->height,
							  AVPixelFormat(frame->format), wanted());
			if (!image.isNull())
				onPicture(image);
		}
	}
	avcodec_free_context(&audioDec);
	av_frame_free(&frame);
	av_packet_free(&pkt);
	avcodec_free_context(&dec);
	avformat_close_input(&fmt);
	freeIo();
}

// ---- NDI

void Receiver::runNdi(const Config &c)
{
	const NDIlib_v6 *ndi = ndiApi();
	if (!ndi) {
		onStatus(QObject::tr("NDI runtime not installed (NDI Tools / NDI Runtime)"));
		std::this_thread::sleep_for(std::chrono::seconds(2));
		return;
	}
	finder(); // discovery running helps the receiver find the source
	const QByteArray name = c.ndiName.toUtf8();
	NDIlib_source_t source{};
	source.p_ndi_name = name.constData();
	NDIlib_recv_create_v3_t create{};
	create.source_to_connect_to = source;
	create.color_format = NDIlib_recv_color_format_UYVY_BGRA; // UYVY: the cheapest for the runtime to give
	create.bandwidth = c.lowQuality ? NDIlib_recv_bandwidth_lowest : NDIlib_recv_bandwidth_highest;
	create.allow_video_fields = false;
	create.p_ndi_recv_name = "obsMix Controller";
	NDIlib_recv_instance_t recv = ndi->recv_create_v3(&create);
	if (!recv)
		return;
	int64_t lastPicture = int64_t(os_gettime_ns());
	int64_t count = 0;
	bool shown = false;
	Scaler scaler;
	Resampler resampler;
	while (!stopping) {
		NDIlib_video_frame_v2_t video{};
		NDIlib_audio_frame_v3_t audio{};
		// Without an audio frame to fill, the runtime drops the sound itself (nothing decoded).
		const NDIlib_frame_type_e type = ndi->recv_capture_v3(recv, &video, audioOn ? &audio : nullptr, nullptr, 100);
		const int64_t now = int64_t(os_gettime_ns());
		if (type == NDIlib_frame_type_video) {
			lastPicture = now;
			if (!shown) {
				onStatus(QString());
				shown = true;
			}
			const double fps = video.frame_rate_D > 0 ? double(video.frame_rate_N) / video.frame_rate_D : 30.0;
			if (count++ % pictureStep(fps) == 0) {
				const bool uyvy = video.FourCC == NDIlib_FourCC_video_type_UYVY || video.FourCC == NDIlib_FourCC_video_type_UYVA;
				const uint8_t *data[4] = {video.p_data, nullptr, nullptr, nullptr};
				const int lines[4] = {video.line_stride_in_bytes, 0, 0, 0};
				const QImage image = scaler.scale(data, lines, video.xres, video.yres,
								  uyvy ? AV_PIX_FMT_UYVY422 : AV_PIX_FMT_BGRA, wanted());
				if (!image.isNull())
					onPicture(image);
			}
			ndi->recv_free_video_v2(recv, &video);
		}
		else if (type == NDIlib_frame_type_audio) {
			if (audio.FourCC == NDIlib_FourCC_audio_type_FLTP && audio.no_channels > 0) {
				const uint8_t *planes[16] = {};
				const int channels = std::min(audio.no_channels, 16);
				for (int ch = 0; ch < channels; ch++)
					planes[ch] = audio.p_data + size_t(ch) * size_t(audio.channel_stride_in_bytes);
				const int n = resampler.convert(planes, audio.no_samples, audio.sample_rate, channels, AV_SAMPLE_FMT_FLTP);
				if (n > 0)
					onAudio(resampler.out.data(), n);
			}
			ndi->recv_free_audio_v3(recv, &audio);
		}
		else if (type == NDIlib_frame_type_error)
			break;
		if (now - lastPicture > NoSignalNs)
			break;
	}
	ndi->recv_destroy(recv);
}
