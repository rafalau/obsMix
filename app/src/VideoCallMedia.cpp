// Video Call media (docs/25): the guest's picture and sound decoded (FFmpeg) on the decode thread,
// the return audio encoded (Opus) on the return audio thread, the return video (already H.264)
// handed to the guest's track. See VideoCallInternal.hpp.

#include "VideoCallInternal.hpp"

#include <util/platform.h>
#include <util/threading.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/channel_layout.h>
#include <libavutil/frame.h>
#include <libavutil/opt.h>
}

#include <algorithm>
#include <chrono>
#include <cstdlib>

namespace VideoCallImpl {

uint64_t now()
{
	return os_gettime_ns();
}

uint64_t Clock::map(uint32_t rtp, uint64_t arrival)
{
	if (!set) {
		set = true;
		last = rtp;
		ticks = 0;
		base = int64_t(arrival);
	}
	ticks += int32_t(rtp - last);
	last = rtp;
	int64_t ns = base + ticks * 1000000000LL / rate;
	if (std::llabs(ns - int64_t(arrival)) > ReanchorNs) {
		base = int64_t(arrival) - ticks * 1000000000LL / rate;
		ns = int64_t(arrival);
	}
	return uint64_t(ns);
}

// Lip sync. Each stream's own Clock follows its arrival, so a picture that took longer than the
// sound to capture and encode on the guest's side (it always does: tens of ms) comes out late
// against the voice. The sender reports put both on the sender's clock: for each stream, how far
// our timestamp is from the moment it was captured (the "lag", averaged); the stream with the
// smaller lag is held back by the difference, so picture and voice are shown as they were taken.
struct LipSync {
	double lag[2] = {0, 0}; // ms, [0] audio, [1] video
	int count[2] = {0, 0};
	int64_t hold[2] = {0, 0}; // ns added to that stream's timestamps
	void reset() { *this = LipSync(); }

	// Our timestamp of a packet -> the same, held back for lip sync.
	uint64_t apply(Call *call, bool video, uint32_t rtp, uint64_t timestamp, uint32_t rate, obs_source_t *source)
	{
		Call::SenderReport r;
		{
			std::lock_guard<std::mutex> lock(call->reportMutex);
			r = call->reports[video ? 1 : 0];
		}
		const int i = video ? 1 : 0;
		if (r.set) {
			const int64_t ntpNs = int64_t(r.ntp >> 32) * 1000000000LL + int64_t(((r.ntp & 0xFFFFFFFFu) * 1000000000ULL) >> 32);
			const int64_t captured = ntpNs + int64_t(int32_t(rtp - r.rtp)) * 1000000000LL / rate;
			const double lagMs = double(int64_t(timestamp) - captured) / 1e6;
			lag[i] = count[i] == 0 ? lagMs : lag[i] + (lagMs - lag[i]) * 0.02;
			count[i]++;
			if (std::abs(lagMs - lag[i]) > 1000.0) // a new clock (another guest, a jump): start over
				count[i] = 0;
		}
		// Moved only for a clear difference (each move is a small jump in the sound or picture).
		if (count[0] > 100 && count[1] > 100) {
			const double gap = lag[1] - lag[0]; // > 0: the picture is later than the voice
			const int64_t want[2] = {int64_t(std::clamp(gap, 0.0, 500.0) * 1e6), int64_t(std::clamp(-gap, 0.0, 500.0) * 1e6)};
			if (std::llabs(want[0] - hold[0]) > 15000000 || std::llabs(want[1] - hold[1]) > 15000000) {
				hold[0] = want[0];
				hold[1] = want[1];
				blog(LOG_INFO, "[obsMix Call] '%s': lip sync: picture %+.0f ms against the voice; voice held %lld ms, picture %lld ms",
				     obs_source_get_name(source), gap, (long long)(hold[0] / 1000000), (long long)(hold[1] / 1000000));
			}
		}
		return timestamp + uint64_t(hold[i]);
	}
};

namespace {

AVCodecContext *openDecoder(AVCodecID id)
{
	const AVCodec *codec = avcodec_find_decoder(id);
	if (!codec)
		return nullptr;
	AVCodecContext *ctx = avcodec_alloc_context3(codec);
	if (id == AV_CODEC_ID_H264) {
		ctx->flags |= AV_CODEC_FLAG_LOW_DELAY;
		ctx->thread_type = FF_THREAD_SLICE; // frame threads would add a frame of delay each
		ctx->thread_count = 0;
	} else {
		ctx->sample_rate = 48000;
		av_channel_layout_default(&ctx->ch_layout, 2);
	}
	if (avcodec_open2(ctx, codec, nullptr) < 0)
		avcodec_free_context(&ctx);
	return ctx;
}

void outputPicture(obs_source_t *source, const AVFrame *f, uint64_t timestamp)
{
	if (f->format != AV_PIX_FMT_YUV420P && f->format != AV_PIX_FMT_YUVJ420P)
		return; // WebRTC H.264 is 4:2:0
	obs_source_frame frame = {};
	frame.format = VIDEO_FORMAT_I420;
	frame.width = uint32_t(f->width);
	frame.height = uint32_t(f->height);
	frame.timestamp = timestamp;
	for (int i = 0; i < 3; i++) {
		frame.data[i] = f->data[i];
		frame.linesize[i] = uint32_t(f->linesize[i]);
	}
	const bool full = f->color_range == AVCOL_RANGE_JPEG || f->format == AV_PIX_FMT_YUVJ420P;
	const bool bt709 = f->colorspace == AVCOL_SPC_BT709 || (f->colorspace == AVCOL_SPC_UNSPECIFIED && f->height >= 720);
	frame.full_range = full;
	video_format_get_parameters_for_format(bt709 ? VIDEO_CS_709 : VIDEO_CS_601, full ? VIDEO_RANGE_FULL : VIDEO_RANGE_PARTIAL,
					       frame.format, frame.color_matrix, frame.color_range_min, frame.color_range_max);
	obs_source_output_video(source, &frame);
}

void outputSound(obs_source_t *source, const AVFrame *f, uint64_t timestamp)
{
	if (f->format != AV_SAMPLE_FMT_FLTP || f->nb_samples <= 0)
		return;
	obs_source_audio audio = {};
	const int channels = std::min(f->ch_layout.nb_channels, 2);
	for (int ch = 0; ch < channels; ch++)
		audio.data[ch] = f->extended_data[ch];
	audio.frames = uint32_t(f->nb_samples);
	audio.samples_per_sec = uint32_t(f->sample_rate);
	audio.format = AUDIO_FORMAT_FLOAT_PLANAR;
	audio.speakers = channels == 1 ? SPEAKERS_MONO : SPEAKERS_STEREO;
	audio.timestamp = timestamp;
	obs_source_output_audio(source, &audio);
}

} // namespace

void Call::push(Packet packet)
{
	(packet.video ? videoBytes : audioBytes) += packet.data.size();
	if (packet.video)
		videoPackets++;
	{
		std::lock_guard<std::mutex> lock(packetMutex);
		if (packets.size() >= MaxQueuedPackets) {
			packets.clear(); // behind: start again from a keyframe
			wantKeyframe = true;
		}
		packets.push_back(std::move(packet));
	}
	packetWake.notify_one();
}

void Call::decodeLoop()
{
	os_set_thread_name("obsmix-call-decode");
	AVCodecContext *video = nullptr, *audio = nullptr;
	AVPacket *packet = av_packet_alloc();
	AVFrame *frame = av_frame_alloc();
	Clock videoClock(90000), audioClock(48000);
	LipSync sync;
	while (true) {
		Packet p;
		{
			std::unique_lock<std::mutex> lock(packetMutex);
			packetWake.wait(lock, [this] { return stop || !packets.empty(); });
			if (stop)
				break;
			p = std::move(packets.front());
			packets.pop_front();
		}
		if (resetDecoders.exchange(false)) {
			avcodec_free_context(&video);
			avcodec_free_context(&audio);
			videoClock.reset();
			audioClock.reset();
			sync.reset();
		}
		AVCodecContext *&ctx = p.video ? video : audio;
		if (!ctx)
			ctx = openDecoder(p.video ? AV_CODEC_ID_H264 : AV_CODEC_ID_OPUS);
		if (!ctx)
			continue;
		packet->data = reinterpret_cast<uint8_t *>(p.data.data());
		packet->size = int(p.data.size());
		const int sent = avcodec_send_packet(ctx, packet);
		if (sent < 0 && p.video) {
			wantKeyframe = true; // broken picture: ask the guest for a fresh one
			decodeErrors++;
		}
		const uint64_t timestamp = sync.apply(this, p.video, p.rtp, (p.video ? videoClock : audioClock).map(p.rtp, p.arrival),
						      p.video ? 90000 : 48000, source);
		while (avcodec_receive_frame(ctx, frame) == 0) {
			if (p.video) {
				if (frame->flags & AV_FRAME_FLAG_KEY)
					wantKeyframe = false;
				if (frame->width != videoWidth || frame->height != videoHeight)
					blog(LOG_INFO, "[obsMix Call] '%s': guest picture %dx%d", obs_source_get_name(source),
					     frame->width, frame->height);
				videoWidth = frame->width;
				videoHeight = frame->height;
				outputPicture(source, frame, timestamp);
				videoFrames++;
			} else {
				outputSound(source, frame, timestamp);
				audioFrames++;
			}
			av_frame_unref(frame);
		}
	}
	av_frame_free(&frame);
	av_packet_free(&packet);
	avcodec_free_context(&video);
	avcodec_free_context(&audio);
}

// ---------------------------------------------------------------------------
// Return feed

void Call::sendReturnVideo(const uint8_t *data, size_t size, double seconds, bool keyframe)
{
	std::shared_ptr<rtc::Track> track;
	{
		std::lock_guard<std::mutex> lock(returnMutex);
		if (!returnVideo || !returnVideo->isOpen()) {
			returnVideoNeedsKeyframe = true;
			return;
		}
		if (returnVideoNeedsKeyframe && !keyframe)
			return; // the guest's decoder starts at a keyframe (with its SPS / PPS)
		returnVideoNeedsKeyframe = false;
		track = returnVideo;
	}
	try {
		track->sendFrame(reinterpret_cast<const std::byte *>(data), size,
				 rtc::FrameInfo(std::chrono::duration<double>(seconds)));
	} catch (const std::exception &) {
	}
}

// The guest's return mix (Master / Headphones / a bus, without their own voice) as Opus, 20 ms
// packets. Reads the tap every 10 ms; while no guest is connected the tap is just emptied.
void Call::returnAudioLoop()
{
	os_set_thread_name("obsmix-call-return-audio");
	constexpr int Rate = 48000, FrameSize = 960;
	const AVCodec *codec = avcodec_find_encoder_by_name("libopus");
	AVCodecContext *ctx = nullptr;
	if (codec) {
		ctx = avcodec_alloc_context3(codec);
		ctx->sample_rate = Rate;
		av_channel_layout_default(&ctx->ch_layout, 2);
		ctx->sample_fmt = AV_SAMPLE_FMT_FLT;
		ctx->bit_rate = 96000;
		av_opt_set(ctx->priv_data, "application", "audio", 0);
		av_opt_set_double(ctx->priv_data, "frame_duration", 20.0, 0);
		if (avcodec_open2(ctx, codec, nullptr) < 0)
			avcodec_free_context(&ctx);
	}
	if (!ctx)
		blog(LOG_WARNING, "[obsMix Call] '%s': no Opus encoder: the guest gets no return audio",
		     obs_source_get_name(source));
	AVFrame *frame = av_frame_alloc();
	AVPacket *packet = av_packet_alloc();
	std::vector<float> block(size_t(FrameSize) * 2);
	size_t filled = 0;
	uint64_t samplesSent = 0;
	bool warnedRate = false;
	while (!stop) {
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
		std::shared_ptr<AudioTap> tap;
		std::shared_ptr<rtc::Track> track;
		{
			std::lock_guard<std::mutex> lock(returnMutex);
			tap = returnTap;
			track = returnAudio;
		}
		if (!tap || !ctx)
			continue;
		if (tap->sampleRate != Rate) {
			if (!warnedRate)
				blog(LOG_WARNING, "[obsMix Call] return audio needs 48 kHz (the mixer runs at %u Hz)", tap->sampleRate);
			warnedRate = true;
			tap->skipAll();
			continue;
		}
		if (!track || !track->isOpen()) {
			tap->skipAll();
			filled = 0;
			continue;
		}
		while (true) {
			filled += tap->read(block.data() + filled * 2, size_t(FrameSize) - filled);
			if (filled < size_t(FrameSize))
				break;
			filled = 0;
			frame->nb_samples = FrameSize;
			frame->format = AV_SAMPLE_FMT_FLT;
			frame->sample_rate = Rate;
			av_channel_layout_default(&frame->ch_layout, 2);
			frame->data[0] = reinterpret_cast<uint8_t *>(block.data());
			frame->linesize[0] = int(block.size() * sizeof(float));
			frame->extended_data = frame->data;
			frame->pts = int64_t(samplesSent);
			if (avcodec_send_frame(ctx, frame) < 0)
				break;
			while (avcodec_receive_packet(ctx, packet) == 0) {
				try {
					track->sendFrame(reinterpret_cast<const std::byte *>(packet->data), size_t(packet->size),
							 rtc::FrameInfo(std::chrono::duration<double>(double(samplesSent) / Rate)));
				} catch (const std::exception &) {
				}
				av_packet_unref(packet);
			}
			samplesSent += FrameSize;
		}
	}
	av_packet_free(&packet);
	frame->data[0] = nullptr;
	av_frame_free(&frame);
	avcodec_free_context(&ctx);
}

} // namespace VideoCallImpl
