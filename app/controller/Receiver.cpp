#include "Receiver.hpp"

#include "NdiLoad.hpp"
#include "SrtLink.hpp"

#include <util/platform.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/imgutils.h>
#include <libswscale/swscale.h>
}

#include <QObject>

#include <chrono>
#include <vector>

namespace {

constexpr int64_t OpenTimeoutNs = 5'000'000'000;
constexpr int64_t NoSignalNs = 3'000'000'000; // no picture for this long: connect again
constexpr int MaxFps = 30;                    // pictures handed to the widget (enough for a monitor)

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

Receiver::Receiver(PictureFn onPicture_, StatusFn onStatus_) : onPicture(std::move(onPicture_)), onStatus(std::move(onStatus_)) {}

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
	AVPacket *pkt = av_packet_alloc();
	AVFrame *frame = av_frame_alloc();
	SwsContext *sws = nullptr;
	int64_t lastShown = 0;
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
		if (pkt->stream_index != stream) {
			av_packet_unref(pkt);
			continue;
		}
		avcodec_send_packet(dec, pkt);
		av_packet_unref(pkt);
		while (avcodec_receive_frame(dec, frame) == 0) {
			const int64_t now = int64_t(os_gettime_ns());
			if (now - lastShown < 1'000'000'000 / MaxFps)
				continue; // a monitor: never more than 30 pictures a second
			if (!lastShown)
				onStatus(QString()); // the first picture: the state text goes
			lastShown = now;
			const QSize box = wanted();
			QSize out = QSize(frame->width, frame->height).scaled(box, Qt::KeepAspectRatio);
			out = out.expandedTo(QSize(16, 16));
			sws = sws_getCachedContext(sws, frame->width, frame->height, AVPixelFormat(frame->format), out.width(), out.height(),
						   AV_PIX_FMT_BGRA, SWS_BILINEAR, nullptr, nullptr, nullptr);
			if (!sws)
				continue;
			QImage image(out, QImage::Format_ARGB32);
			uint8_t *dst[4] = {image.bits(), nullptr, nullptr, nullptr};
			int stride[4] = {int(image.bytesPerLine()), 0, 0, 0};
			sws_scale(sws, frame->data, frame->linesize, 0, frame->height, dst, stride);
			onPicture(image);
		}
	}
	sws_freeContext(sws);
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
	create.color_format = NDIlib_recv_color_format_BGRX_BGRA;
	create.bandwidth = c.lowQuality ? NDIlib_recv_bandwidth_lowest : NDIlib_recv_bandwidth_highest;
	create.allow_video_fields = false;
	create.p_ndi_recv_name = "obsMix Controller";
	NDIlib_recv_instance_t recv = ndi->recv_create_v3(&create);
	if (!recv)
		return;
	int64_t lastPicture = int64_t(os_gettime_ns());
	int64_t lastShown = 0;
	bool shown = false;
	while (!stopping) {
		NDIlib_video_frame_v2_t video{};
		const NDIlib_frame_type_e type = ndi->recv_capture_v2(recv, &video, nullptr, nullptr, 100);
		const int64_t now = int64_t(os_gettime_ns());
		if (type == NDIlib_frame_type_video) {
			lastPicture = now;
			if (!shown) {
				onStatus(QString());
				shown = true;
			}
			if (now - lastShown >= 1'000'000'000 / MaxFps) {
				lastShown = now;
				const QImage frame(video.p_data, video.xres, video.yres, video.line_stride_in_bytes, QImage::Format_RGB32);
				const QSize out = QSize(video.xres, video.yres).scaled(wanted(), Qt::KeepAspectRatio);
				onPicture(frame.scaled(out, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)); // a copy: the frame is freed next
			}
			ndi->recv_free_video_v2(recv, &video);
		}
		else if (type == NDIlib_frame_type_error)
			break;
		if (now - lastPicture > NoSignalNs)
			break;
	}
	ndi->recv_destroy(recv);
}
