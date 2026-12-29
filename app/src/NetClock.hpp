#pragma once

#include <util/platform.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>

// Network inputs (OMT, RTSP; docs/22, docs/28; NDI uses NDI's frame-sync instead, docs/10): the sender's time on this
// machine's clock, for both audio and video (libobs keeps one timing for a source's audio and video).
//
// local = sender time + one offset. The offset follows the smallest delay seen lately (arrival - sender time, over the
// last 2-4 s, for video and for audio, the larger of the two) plus a lead for network jitter, so:
//  - a frame the network held does not move it (the smallest delay did not change): the picture holds while the
//    network holds it and comes back at the same delay;
//  - the sender's clock running fast or slow against ours moves it slowly (it follows the smallest delay), so the
//    delay stays the same all show long;
//  - inside a dead band it stays put (no hunting); out of it it moves gently (up 40 ms/s, down 10 ms/s) and jumps
//    only when far off (a sender restarted).
// The first version only ever moved forward (each late frame pushed it, back only past 400 ms ahead): every network
// hiccup and a camera clock running slow added delay for good (measured on NDI: 87 -> 594 ms in 40 s, 2026-12-29).
// A stream whose own timestamps jump (an RTSP camera's RTCP aligning its streams a few seconds in, a wrap) is rebased:
// its picture does not freeze waiting for the new times.
// Audio runs continuously on the sender's time (each packet where the last one ended): its timestamps may jump about
// (seen: ~115 ms per packet on an NDI camera). Receive thread only.
struct NetClock {
	static constexpr int64_t LeadNs = 40000000LL;         // ahead of the smallest delay: room for network jitter
	static constexpr int64_t DeadBandNs = 8000000LL;      // closer than this to where it should be: stays
	static constexpr int64_t UpPerSecNs = 40000000LL;     // moving later (frames would be late)
	static constexpr int64_t DownPerSecNs = 10000000LL;   // moving earlier (delay to give back)
	static constexpr int64_t JumpNs = 500000000LL;        // further off: jump (the sender restarted)
	static constexpr int64_t WindowNs = 2000000000LL;     // the smallest delay is kept over 2-4 s
	static constexpr int64_t StreamJumpNs = 300000000LL;  // a stream's own times jumping this much: rebased
	static constexpr int64_t AudioJumpNs = 200000000LL;   // audio timestamps further off: a real break

	struct Delay {
		int64_t current = INT64_MAX, previous = INT64_MAX; // smallest delay in this window and in the one before
		int64_t windowStart = 0;
		int64_t bias = 0;      // added to this stream's sender times after a jump of its own
		int64_t lastNs = 0;    // last arrival (0: none yet)
		int64_t last = 0;      // last delay seen
		int64_t smallest() const { return std::min(current, previous); }
		bool recent(int64_t now) const { return lastNs && now - lastNs < 2 * WindowNs; }
	};

	static constexpr int64_t SettleNs = 2000000000LL;     // first 2 s of a connection: straight to where it should be

	int64_t offset = 0;
	bool offsetSet = false;
	int64_t startNs = 0;  // first packet
	int64_t movedNs = 0;  // when the offset was last moved toward its target
	bool newTimeline = false; // the offset jumped: libobs must start a new timeline (obs_source_resync_async_media)

	// True once after the offset jumped (connected, settling, a sender restart): the caller then calls
	// obs_source_resync_async_media before handing the frame / block to libobs, else libobs holds the picture
	// for a forward jump (its own clock) and glues the sound to where it was.
	bool takeNewTimeline()
	{
		const bool was = newTimeline;
		newTimeline = false;
		return was;
	}
	Delay video, audioDelay;
	int64_t audioNext = 0; // sender's time, ns

	// A video frame's sender time (ns) on this machine's clock.
	uint64_t local(int64_t senderNs) { return uint64_t(place(video, senderNs, int64_t(os_gettime_ns()))); }

	// An audio packet stamped `senderNs` with `samples` at `rate`: continuous on the sender's time.
	uint64_t audio(int64_t senderNs, int samples, int rate)
	{
		if (!audioNext || std::llabs(senderNs - audioNext) > AudioJumpNs)
			audioNext = senderNs;
		const uint64_t ts = uint64_t(place(audioDelay, audioNext, int64_t(os_gettime_ns())));
		if (rate > 0)
			audioNext += int64_t(samples) * 1000000000LL / int64_t(rate);
		return ts;
	}

	// Self-test (SelfTestNetClock.cpp): the same with the arrival time given.
	int64_t placeVideo(int64_t senderNs, int64_t arrivalNs) { return place(video, senderNs, arrivalNs); }

private:
	int64_t place(Delay &d, int64_t senderNs, int64_t arrival)
	{
		int64_t sender = senderNs + d.bias;
		int64_t delay = arrival - sender;
		// This stream's own times jumped (not the network: arrivals keep coming): continue from where it was.
		if (d.lastNs && std::llabs(delay - d.last) > StreamJumpNs && arrival - d.lastNs < StreamJumpNs) {
			d.bias += delay - d.last;
			sender = senderNs + d.bias;
			delay = d.last;
		}
		if (!d.windowStart || arrival - d.windowStart > WindowNs) {
			d.previous = d.windowStart && arrival - d.windowStart <= 2 * WindowNs ? d.current : INT64_MAX;
			d.current = INT64_MAX;
			d.windowStart = arrival;
		}
		d.current = std::min(d.current, delay);
		d.last = delay;
		d.lastNs = arrival;

		// Where the offset should be: the larger smallest delay of the streams that are coming, plus the lead.
		int64_t smallest = d.smallest();
		const Delay &other = &d == &video ? audioDelay : video;
		if (other.recent(arrival) && other.smallest() != INT64_MAX)
			smallest = std::max(smallest, other.smallest());
		const int64_t target = smallest + LeadNs;
		if (!offsetSet) {
			offset = target;
			offsetSet = true;
			startNs = movedNs = arrival;
			newTimeline = true;
		} else {
			const int64_t gap = target - offset;
			const int64_t elapsed = std::clamp<int64_t>(arrival - movedNs, 0, 1000000000LL);
			movedNs = arrival;
			// Settling (the picture comes after the sound: keyframe, decoder) or far off: straight there.
			if (std::llabs(gap) > JumpNs || (arrival - startNs < SettleNs && gap > DeadBandNs)) {
				offset = target;
				newTimeline = true;
			}
			else if (gap > DeadBandNs)
				offset += std::min<int64_t>(gap - DeadBandNs, UpPerSecNs * elapsed / 1000000000LL);
			else if (gap < -DeadBandNs)
				offset -= std::min<int64_t>(-gap - DeadBandNs, DownPerSecNs * elapsed / 1000000000LL);
		}
		return sender + offset;
	}
};
