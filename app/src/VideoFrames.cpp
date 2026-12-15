#include "VideoFrames.hpp"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

#include <algorithm>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace {

constexpr int MaxWidth = 960; // enough for the window, light to convert

struct Video {
	AVFormatContext *format = nullptr;
	AVCodecContext *codec = nullptr;
	AVStream *stream = nullptr;
	AVPacket *packet = av_packet_alloc();
	AVFrame *frame = av_frame_alloc(), *last = av_frame_alloc();
	SwsContext *scaler = nullptr;
	double frameMs = 40.0;
	qint64 lengthMs = -1;

	Video() = default;
	Video(const Video &) = delete;
	Video &operator=(const Video &) = delete;
	~Video()
	{
		close();
		av_packet_free(&packet);
		av_frame_free(&frame);
		av_frame_free(&last);
	}

	void close()
	{
		sws_freeContext(scaler);
		scaler = nullptr;
		avcodec_free_context(&codec);
		avformat_close_input(&format);
		stream = nullptr;
		lengthMs = -1;
	}

	bool open(const QString &path)
	{
		close();
		if (path.isEmpty() || avformat_open_input(&format, path.toUtf8().constData(), nullptr, nullptr) < 0)
			return false;
		if (avformat_find_stream_info(format, nullptr) < 0)
			return false;
		const AVCodec *decoder = nullptr;
		const int index = av_find_best_stream(format, AVMEDIA_TYPE_VIDEO, -1, -1, &decoder, 0);
		if (index < 0 || !decoder)
			return false;
		stream = format->streams[index];
		// FFmpeg's own VP8 / VP9 decoders drop the transparency; libvpx keeps it (as the player does).
		const AVDictionaryEntry *alpha = av_dict_get(stream->metadata, "alpha_mode", nullptr, 0);
		if (alpha && alpha->value[0] == '1') {
			const char *name = decoder->id == AV_CODEC_ID_VP9 ? "libvpx-vp9" : decoder->id == AV_CODEC_ID_VP8 ? "libvpx" : nullptr;
			if (const AVCodec *vpx = name ? avcodec_find_decoder_by_name(name) : nullptr)
				decoder = vpx;
		}
		codec = avcodec_alloc_context3(decoder);
		if (!codec || avcodec_parameters_to_context(codec, stream->codecpar) < 0)
			return false;
		codec->thread_count = 2; // the show has the processor first
		if (avcodec_open2(codec, decoder, nullptr) < 0)
			return false;
		if (stream->avg_frame_rate.num > 0 && stream->avg_frame_rate.den > 0)
			frameMs = 1000.0 * stream->avg_frame_rate.den / stream->avg_frame_rate.num;
		if (format->duration != AV_NOPTS_VALUE && format->duration > 0)
			lengthMs = format->duration / 1000;
		return lengthMs > 0;
	}

	double msOf(const AVFrame *f) const
	{
		const int64_t start = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
		return f->best_effort_timestamp == AV_NOPTS_VALUE
			       ? 0.0
			       : double(f->best_effort_timestamp - start) * av_q2d(stream->time_base) * 1000.0;
	}

	// The picture on screen at `ms`: the last one that starts at or before it.
	template <typename Stop> QImage at(qint64 ms, Stop stop)
	{
		const int64_t start = stream->start_time == AV_NOPTS_VALUE ? 0 : stream->start_time;
		const int64_t target = start + int64_t(double(ms) / 1000.0 / av_q2d(stream->time_base));
		if (av_seek_frame(format, stream->index, target, AVSEEK_FLAG_BACKWARD) < 0)
			av_seek_frame(format, stream->index, start, AVSEEK_FLAG_BACKWARD);
		avcodec_flush_buffers(codec);
		av_frame_unref(last);
		bool draining = false;
		while (!stop()) {
			const int got = avcodec_receive_frame(codec, frame);
			if (got == 0) {
				const bool later = msOf(frame) > double(ms) + 0.5;
				if (later && last->data[0])
					break;
				av_frame_unref(last);
				av_frame_move_ref(last, frame);
				if (later) // nothing before it: the first picture
					break;
				continue;
			}
			if (got != AVERROR(EAGAIN) || draining)
				break;
			if (av_read_frame(format, packet) < 0) {
				draining = true;
				avcodec_send_packet(codec, nullptr);
				continue;
			}
			if (packet->stream_index == stream->index)
				avcodec_send_packet(codec, packet);
			av_packet_unref(packet);
		}
		return last->data[0] && !stop() ? picture(last) : QImage();
	}

	QImage picture(const AVFrame *f)
	{
		const int width = std::min(f->width, MaxWidth);
		const int height = std::max(1, int(int64_t(f->height) * width / std::max(1, f->width)));
		scaler = sws_getCachedContext(scaler, f->width, f->height, AVPixelFormat(f->format), width, height, AV_PIX_FMT_BGRA,
					      SWS_BILINEAR, nullptr, nullptr, nullptr);
		if (!scaler)
			return {};
		QImage image(width, height, QImage::Format_ARGB32);
		if (image.isNull())
			return {};
		uint8_t *data[4] = {image.bits(), nullptr, nullptr, nullptr};
		const int stride[4] = {int(image.bytesPerLine()), 0, 0, 0};
		sws_scale(scaler, f->data, f->linesize, 0, f->height, data, stride);
		return image;
	}
};

} // namespace

struct VideoFrames::Shared {
	std::mutex mutex;
	std::condition_variable wake;
	VideoFrames *owner = nullptr; // null once it is gone: the thread ends
	QString wantedPath;
	qint64 wantedMs = -1;
	bool pathChanged = false;
};

VideoFrames::VideoFrames(QObject *parent) : QObject(parent), shared(std::make_shared<Shared>())
{
	shared->owner = this;
	std::thread(&VideoFrames::run, shared).detach();
}

VideoFrames::~VideoFrames()
{
	{
		std::lock_guard<std::mutex> lock(shared->mutex);
		shared->owner = nullptr;
	}
	shared->wake.notify_one();
}

void VideoFrames::open(const QString &path)
{
	{
		std::lock_guard<std::mutex> lock(shared->mutex);
		shared->wantedPath = path;
		shared->pathChanged = true;
		shared->wantedMs = -1;
	}
	shared->wake.notify_one();
}

void VideoFrames::request(qint64 ms)
{
	{
		std::lock_guard<std::mutex> lock(shared->mutex);
		shared->wantedMs = std::max<qint64>(0, ms);
	}
	shared->wake.notify_one();
}

// The signals are sent holding the lock, so the owner cannot go away meanwhile; the receivers live on the GUI
// thread and get them queued.
void VideoFrames::run(std::shared_ptr<Shared> shared)
{
	Video video;
	QString path;
	bool ready = false;
	for (;;) {
		qint64 ms = -1;
		bool reopen = false;
		{
			std::unique_lock<std::mutex> lock(shared->mutex);
			shared->wake.wait(lock, [&] { return !shared->owner || shared->pathChanged || shared->wantedMs >= 0; });
			if (!shared->owner)
				return;
			if (shared->pathChanged) {
				reopen = true;
				shared->pathChanged = false;
				path = shared->wantedPath;
			} else {
				ms = shared->wantedMs;
				shared->wantedMs = -1;
			}
		}
		if (reopen) {
			ready = video.open(path);
			std::lock_guard<std::mutex> lock(shared->mutex);
			if (shared->owner)
				emit shared->owner->opened(path, ready ? video.lengthMs : -1, video.frameMs);
		} else if (ready) {
			const QImage image = video.at(ms, [&] {
				std::lock_guard<std::mutex> lock(shared->mutex);
				return !shared->owner || shared->pathChanged;
			});
			std::lock_guard<std::mutex> lock(shared->mutex);
			if (shared->owner && !image.isNull())
				emit shared->owner->frameReady(path, ms, image);
		}
	}
}
