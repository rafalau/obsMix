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
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <iterator>
#include <vector>

namespace VideoCallImpl {

uint64_t now()
{
	return os_gettime_ns();
}

uint64_t Clock::map(uint32_t rtp, uint64_t arrival)
{
	const int64_t a = int64_t(arrival);
	if (!set) {
		set = true;
		last = rtp;
		ticks = 0;
		base = a;
		offset = 0;
		lastArrival = a;
	}
	ticks += int32_t(rtp - last);
	last = rtp;
	const int64_t media = base + ticks * 1000000000LL / rate; // the sender's timing on our clock
	const int64_t delay = a - media;
	if (std::llabs(delay - offset) > ReanchorNs) { // a long gap, a new sender clock: start over
		base = a - ticks * 1000000000LL / rate;
		offset = 0;
		lastArrival = a;
		return uint64_t(a + JitterMarginNs);
	}
	if (a > lastArrival)
		offset += (a - lastArrival) / 1000; // + 1 ms a second: a slower path is followed
	lastArrival = std::max(lastArrival, a);
	if (delay < offset)
		offset = std::max(delay, offset - 5000000); // faster packets: down, 5 ms a packet at most
	return uint64_t(media + offset + JitterMarginNs);
}

bool AudioTimeline::place(uint32_t rtp, uint64_t arrival, uint32_t samples, bool quiet, Place &out)
{
	constexpr int64_t Margin = 30000000, Headroom = 30000000, Slack = 10000000, Restart = 2000000000;
	constexpr int64_t Jump = 75000000; // libobs closes a smaller gap (70 ms) by moving the sound back
	const int64_t a = int64_t(arrival);
	out = {};
	if (set) {
		const int32_t ahead = int32_t(rtp - nextRtp);
		if (ahead < 0)
			return false; // old, repeated or out of order: its place is gone
		// A long gap or a new clock on the guest's side: start over below.
		if (int64_t(ahead) > int64_t(Rate) || std::llabs((a - mediaTime(rtp)) - target) > Restart)
			set = false;
	}
	if (!set) {
		set = true;
		rtpBase = rtp;
		base = a;
		count = at = sinceTarget = 0;
		target = Margin;
		next = a + Margin;
		nextRtp = rtp;
	}
	// Lost packets: silence of their length, so what follows stays where it belongs.
	const int64_t expected = next;
	const uint32_t lost = rtp - nextRtp;
	out.silence = lost;
	lostSamples += lost;
	next += int64_t(lost) * 1000000000LL / Rate;
	const int64_t media = mediaTime(rtp);
	delays[at] = a - media;
	at = (at + 1) % History;
	count = std::min(count + 1, History);
	if (++sinceTarget >= 10 || count < 10) { // 95 % of the last 5 s (a sort of 250 values, 5x a second)
		sinceTarget = 0;
		std::array<int64_t, History> sorted;
		std::copy(delays.begin(), delays.begin() + count, sorted.begin());
		const size_t k = (count - 1) * 95 / 100;
		std::nth_element(sorted.begin(), sorted.begin() + k, sorted.begin() + count);
		target = sorted[k] + Margin;
	}
	const int64_t want = std::max(target, follow);
	out.keep = samples;
	if (next < a || (lost && expected < a)) {
		// Late: what was sent has already been played, so the gap is already silent. The sound starts again
		// a little ahead. Silence sent for that gap would be stamped in the past, and libobs answers by
		// delaying the sound of all of obsMix for good (960 ms after one long hold, on air 2026-12-07).
		out.silence = 0;
		next = std::max({next, a + Headroom, expected + Jump});
		inserts++;
	} else if (quiet && follow > 0 && next - media < follow - Slack) {
		// The pictures need more delay than the sound has (lip sync): a little silence before a quiet
		// block, a block's length at most.
		const int64_t add = std::min<int64_t>(follow - (next - media), int64_t(samples) * 1000000000LL / Rate);
		const uint32_t extra = uint32_t(add * Rate / 1000000000LL);
		out.silence += extra;
		next += int64_t(extra) * 1000000000LL / Rate;
		if (extra)
			grows++;
	} else if (quiet && next - media > want + Slack) { // more delay than needed: shorten a quiet block
		const int64_t extra = next - media - want;
		const uint32_t cut = uint32_t(std::min<int64_t>(int64_t(samples), extra * Rate / 1000000000LL));
		out.keep = samples - cut;
		if (cut)
			trims++;
	}
	out.timestamp = uint64_t(next);
	next += int64_t(out.keep) * 1000000000LL / Rate;
	nextRtp = rtp + samples;
	return true;
}

bool AudioTimeline::playout(uint32_t rtp, int64_t &media, int64_t &at) const
{
	if (!set)
		return false;
	media = mediaTime(rtp);
	at = next + int64_t(int32_t(rtp - nextRtp)) * 1000000000LL / Rate;
	return true;
}

void StreamMap::update(uint64_t audioNtp, uint32_t audioRtp_, uint64_t videoNtp, uint32_t videoRtp)
{
	// The audio RTP time at the video report's instant.
	const double seconds = double(int64_t(videoNtp - audioNtp)) / 4294967296.0;
	const uint32_t audioAtVideo = audioRtp_ + uint32_t(int64_t(std::llround(seconds * 48000)));
	if (set && std::abs(int32_t(audioAtVideo - audioRtp(videoRtp))) <= 960) {
		audio = audioRtp(videoRtp); // the same mapping from a newer point (RTP times wrap)
		video = videoRtp;
		return;
	}
	set = true;
	audio = audioAtVideo;
	video = videoRtp;
}

void PictureNeed::add(int64_t delay)
{
	delays[at] = delay;
	at = (at + 1) % History;
	count = std::min(count + 1, History);
	if (++since < 10 && count >= 10)
		return;
	since = 0;
	std::array<int64_t, History> sorted;
	std::copy(delays.begin(), delays.begin() + count, sorted.begin());
	const size_t k = (count - 1) * 95 / 100;
	std::nth_element(sorted.begin(), sorted.begin() + k, sorted.begin() + count);
	needed = std::max<int64_t>(sorted[k] + PictureMarginNs, 0);
	value = std::min(needed, MaxSoundFollowNs);
}

void RtpGuard::incoming(rtc::message_vector &messages, const rtc::message_callback &)
{
	rtc::message_vector kept;
	kept.reserve(messages.size());
	for (auto &m : messages) {
		if (!m || m->type == rtc::Message::Control) { // RTCP goes on as it is
			kept.push_back(std::move(m));
			continue;
		}
		const auto *b = reinterpret_cast<const uint8_t *>(m->data());
		const size_t size = m->size();
		if (size < 12 || (b[0] >> 6) != 2) {
			counts->broken++;
			continue;
		}
		size_t header = 12 + size_t(b[0] & 0x0F) * 4;
		if ((b[0] & 0x10) && size >= header + 4)
			header += 4 + (size_t(b[header + 2]) << 8 | b[header + 3]) * 4;
		if (header > size) {
			counts->broken++;
			continue;
		}
		if ((b[1] & 0x7F) != payloadType) { // not the picture (nothing else was agreed on)
			counts->otherType++;
			continue;
		}
		counts->packets++;
		const uint16_t seq = uint16_t(b[2] << 8 | b[3]);
		if (haveSeq) {
			const int16_t gap = int16_t(seq - nextSeq);
			if (gap > 0)
				counts->lost += quint64(gap);
			if (gap >= 0)
				nextSeq = uint16_t(seq + 1);
		} else {
			haveSeq = true;
			nextSeq = uint16_t(seq + 1);
		}
		if (b[0] & 0x20) { // padding: its length is the last byte
			counts->padded++;
			const size_t pad = b[size - 1];
			if (pad == 0 || header + pad > size) {
				counts->broken++;
				continue;
			}
			if (header + pad == size) { // nothing but padding (bandwidth probe)
				counts->paddingOnly++;
				continue;
			}
			m->resize(size - pad);
			reinterpret_cast<uint8_t *>(m->data())[0] &= uint8_t(~0x20);
		}
		kept.push_back(std::move(m));
	}
	messages.swap(kept);
}

namespace {

// The NAL unit types in an Annex B access unit ("7 8 5": SPS, PPS, IDR slice), for the log.
std::string nalTypes(const uint8_t *data, int size)
{
	std::string out;
	for (int i = 0; i + 3 < size && out.size() < 60; i++) {
		if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
			out += std::to_string(data[i + 3] & 0x1F) + ' ';
			i += 2;
		}
	}
	return out.empty() ? std::string("none") : out;
}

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

// Quiet enough to shorten without being heard (below -45 dBFS RMS on the first channel).
bool quietBlock(const AVFrame *f)
{
	if (f->format != AV_SAMPLE_FMT_FLTP || f->nb_samples <= 0)
		return false;
	const float *s = reinterpret_cast<const float *>(f->extended_data[0]);
	double sum = 0;
	for (int i = 0; i < f->nb_samples; i++)
		sum += double(s[i]) * s[i];
	return sum / f->nb_samples < 3.2e-5; // (-45 dB)^2
}

void outputSilence(obs_source_t *source, uint32_t frames, int channels, uint64_t timestamp)
{
	static const std::vector<float> zeros(4800, 0.0f); // 100 ms
	while (frames > 0) {
		const uint32_t n = std::min<uint32_t>(frames, uint32_t(zeros.size()));
		obs_source_audio audio = {};
		for (int ch = 0; ch < channels; ch++)
			audio.data[ch] = reinterpret_cast<const uint8_t *>(zeros.data());
		audio.frames = n;
		audio.samples_per_sec = AudioTimeline::Rate;
		audio.format = AUDIO_FORMAT_FLOAT_PLANAR;
		audio.speakers = channels == 1 ? SPEAKERS_MONO : SPEAKERS_STEREO;
		audio.timestamp = timestamp;
		obs_source_output_audio(source, &audio);
		timestamp += uint64_t(n) * 1000000000ULL / AudioTimeline::Rate;
		frames -= n;
	}
}

void outputSound(obs_source_t *source, const AVFrame *f, uint64_t timestamp, uint32_t keep)
{
	if (f->format != AV_SAMPLE_FMT_FLTP || f->nb_samples <= 0 || keep == 0)
		return;
	obs_source_audio audio = {};
	const int channels = std::min(f->ch_layout.nb_channels, 2);
	for (int ch = 0; ch < channels; ch++)
		audio.data[ch] = f->extended_data[ch];
	audio.frames = std::min<uint32_t>(keep, uint32_t(f->nb_samples));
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
	if (packet.video) {
		videoPackets++;
		if (senderRestarts < testBrokenUntilRestart)
			return; // --selftest: a picture that stopped
		if (uint64_t cut = link->brokenPicture.load(); cut && !packet.data.empty() && uint32_t(cut) == packet.rtp) {
			link->brokenPicture.compare_exchange_strong(cut, 0);
			return; // a piece of it never came: the last good picture stays until a whole one
		}
	}
	{
		std::lock_guard<std::mutex> lock(packetMutex);
		if (packets.size() >= MaxQueuedPackets) {
			packets.clear(); // behind: start again from a keyframe
			wantKeyframe = true;
		}
		if (const int jitter = testJitterMs.load(); jitter > 0 && !packet.data.empty()) {
			testNetwork(packet, jitter);
			auto at = packets.end();
			while (at != packets.begin() && std::prev(at)->arrival > packet.arrival)
				--at;
			packets.insert(at, std::move(packet));
		} else {
			packets.push_back(std::move(packet));
		}
	}
	packetWake.notify_one();
}

// --selftest: what an unsteady network does to the arrival: a delay that varies by up to about
// `jitter` ms (more for the picture, whose frames are many packets), and a hold of 150-350 ms every
// 3-7 s (everything sent in it arrives at its end). Each stream stays in order.
void Call::testNetwork(Packet &packet, int jitter)
{
	auto random = [this] { // 0..1
		testRandom = testRandom * 1103515245u + 12345u;
		return double((testRandom >> 8) & 0xFFFF) / 65535.0;
	};
	const uint64_t t = packet.arrival, ms = 1000000;
	if (!testNextHold)
		testNextHold = t + 3000 * ms;
	if (t >= testNextHold) {
		testHoldEnd = t + uint64_t((150 + random() * 200) * double(ms));
		testNextHold = t + uint64_t((3000 + random() * 4000) * double(ms));
	}
	double delay = 10 + random() * random() * jitter + (packet.video ? random() * jitter / 2 : 0);
	uint64_t arrival = t + uint64_t(delay * double(ms));
	if (t < testHoldEnd)
		arrival = std::max(arrival, testHoldEnd);
	uint64_t &last = testLast[packet.video ? 1 : 0];
	arrival = std::max(arrival, last);
	last = arrival;
	packet.arrival = arrival;
}

void Call::decodeLoop()
{
	os_set_thread_name("obsmix-call-decode");
	AVCodecContext *video = nullptr, *audio = nullptr;
	AVPacket *packet = av_packet_alloc();
	AVFrame *frame = av_frame_alloc();
	Clock videoClock(90000);
	AudioTimeline audioTime;
	StreamMap streams;
	PictureNeed need;
	uint64_t lastSound = 0;
	// Decoded pictures waiting for their time: shown when the sound of the same instant plays (one
	// clock for both, as the sound decides it), never before; libobs shows each as it comes
	// (unbuffered source).
	struct Held {
		uint64_t due;
		AVFrame *frame;
	};
	std::deque<Held> held;
	auto show = [&](bool all) {
		const uint64_t t = now();
		while (!held.empty() && (all || held.front().due <= t + 1000000)) {
			outputPicture(source, held.front().frame, t);
			av_frame_free(&held.front().frame);
			held.pop_front();
		}
	};
	auto dropHeld = [&] {
		for (Held &h : held)
			av_frame_free(&h.frame);
		held.clear();
	};
	while (!stop) {
		if (resetDecoders.exchange(false)) { // (also: the guest left - nothing held may be shown)
			avcodec_free_context(&video);
			avcodec_free_context(&audio);
			videoClock.reset();
			audioTime.reset();
			streams = {};
			need.reset();
			lastSound = 0;
			dropHeld();
			if (clearPicture.exchange(false))
				obs_source_output_video(source, nullptr);
		}
		show(false);
		Packet p;
		bool have = false;
		{
			std::unique_lock<std::mutex> lock(packetMutex);
			const uint64_t t = now();
			uint64_t wake = held.empty() ? UINT64_MAX : held.front().due;
			if (!packets.empty()) {
				if (packets.front().arrival <= t) {
					p = std::move(packets.front());
					packets.pop_front();
					have = true;
				} else {
					wake = std::min(wake, packets.front().arrival); // (--selftest's network model)
				}
			}
			if (!have && !stop && !resetDecoders) { // (both are set with packetMutex held: never missed)
				if (wake == UINT64_MAX)
					packetWake.wait(lock);
				else if (wake > t)
					packetWake.wait_for(lock, std::chrono::nanoseconds(wake - t));
			}
		}
		if (!have)
			continue;
		if (resetVideoDecoder.exchange(false))
			avcodec_free_context(&video); // its clock goes on: no jump in the picture's timing
		// A lost RTP packet can leave a picture with nothing in it (its only fragment with a start is gone).
		// FFmpeg takes an empty packet as "the stream ended" and then refuses everything, keyframes too: the
		// guest's picture froze while the sound went on (docs/25).
		if (p.data.empty()) {
			if (p.video) {
				emptyPictures++;
				wantKeyframe = true;
			}
			continue;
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
			if (errorLogBudget > 0) { // what the decoder refused (a few per stall, for the log)
				errorLogBudget--;
				char err[AV_ERROR_MAX_STRING_SIZE] = {};
				av_strerror(sent, err, sizeof(err));
				blog(LOG_INFO, "[obsMix Call] '%s': decoder refused %d bytes (%s), NAL types %s",
				     obs_source_get_name(source), packet->size, err, nalTypes(packet->data, packet->size).c_str());
			}
			if (sent == AVERROR_EOF) { // ended for whatever reason: it will never take another picture
				avcodec_free_context(&ctx); // (opened again with the next one)
				continue;
			}
		}
		// The picture's own timing, for when it cannot follow the sound.
		const uint64_t ownTime = p.video ? videoClock.map(p.rtp, p.arrival) : 0;
		if (p.video) {
			std::lock_guard<std::mutex> lock(reportMutex);
			if (reports[0].set && reports[1].set)
				streams.update(reports[0].ntp, reports[0].rtp, reports[1].ntp, reports[1].rtp);
		}
		uint32_t audioRtp = p.rtp; // the next block's RTP time (a packet may hold more than one)
		while (avcodec_receive_frame(ctx, frame) == 0) {
			if (p.video) {
				if (frame->flags & AV_FRAME_FLAG_KEY)
					wantKeyframe = false;
				if (frame->width != videoWidth || frame->height != videoHeight)
					blog(LOG_INFO, "[obsMix Call] '%s': guest picture %dx%d", obs_source_get_name(source),
					     frame->width, frame->height);
				videoWidth = frame->width;
				videoHeight = frame->height;
				videoFrames++;
				// When: with the sound of the same instant (the guest's sender reports say which), or
				// on its own clock while there is no sound.
				const uint64_t t = now();
				uint64_t due = ownTime;
				int64_t media = 0, at = 0;
				const bool sound = lastSound && t - lastSound < SoundGoneNs;
				if (sound && streams.set && audioTime.playout(streams.audioRtp(p.rtp), media, at)) {
					need.add(int64_t(t) - media);
					audioTime.follow = need.value;
					pictureNeedMs = int(need.needed / 1000000);
					due = uint64_t(std::max<int64_t>(at, 0));
					picturesSynced++;
					if (due + 5000000 < t)
						picturesLate++;
				} else {
					audioTime.follow = 0;
				}
				due = std::clamp(due, t, t + uint64_t(MaxPictureHoldNs));
				if (!held.empty())
					due = std::max(due, held.back().due); // in order
				if (held.size() >= MaxHeldPictures) {
					outputPicture(source, held.front().frame, t);
					av_frame_free(&held.front().frame);
					held.pop_front();
				}
				held.push_back({due, av_frame_clone(frame)});
				if (!held.back().frame)
					held.pop_back();
			} else {
				AudioTimeline::Place place;
				if (frame->nb_samples > 0 &&
				    audioTime.place(audioRtp, p.arrival, uint32_t(frame->nb_samples), quietBlock(frame), place)) {
					const int channels = std::min(frame->ch_layout.nb_channels, 2);
					if (place.silence)
						outputSilence(source, std::min<uint32_t>(place.silence, AudioTimeline::Rate), channels,
							      place.timestamp - uint64_t(place.silence) * 1000000000ULL / AudioTimeline::Rate);
					outputSound(source, frame, place.timestamp, place.keep);
					lastSound = now();
				}
				audioRtp += uint32_t(std::max(frame->nb_samples, 0));
				audioInserts = audioTime.inserts;
				audioTrims = audioTime.trims;
				audioGrows = audioTime.grows;
				audioLostSamples = audioTime.lostSamples;
				audioFrames++;
			}
			av_frame_unref(frame);
		}
	}
	dropHeld();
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
	sentBytes += size;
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
				sentBytes += quint64(packet->size);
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
