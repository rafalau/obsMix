#pragma once

#include <util/platform.h>

#include <cstdint>
#include <cstdlib>

// Network inputs (OMT, RTSP; docs/22, docs/28; NDI uses NDI's frame-sync instead, docs/10): the sender's time on this machine's clock, for
// both audio and video (libobs keeps one timing for a source's audio and video).
//
// The sender's time plus one offset, a little ahead of the arrival. A frame late against it (the
// network slowed, or the two machines' clocks drift apart) moves the offset, instead of libobs
// adding audio buffering for all of obsMix - which it never takes back (seen: ~1 s with the
// user's NDI CAMERA 1, 2026-11-17). Audio runs continuously on the sender's time (each packet
// where the last one ended): its timestamps may jump about (CAMERA 1: ~115 ms per packet).
// Receive thread only.
struct NetClock {
	static constexpr int64_t LeadNs = 40000000LL;      // ahead of the arrival: room for network jitter
	static constexpr int64_t AheadMaxNs = 400000000LL; // further ahead (sender restarted): back to it
	static constexpr int64_t AudioJumpNs = 200000000LL; // audio timestamps further off: a real break

	int64_t offset = 0;
	bool offsetSet = false;
	int64_t audioNext = 0; // sender's time, ns

	// A video frame's sender time (ns) on this machine's clock: never behind the arrival.
	uint64_t local(int64_t senderNs)
	{
		const int64_t arrival = int64_t(os_gettime_ns());
		if (!offsetSet) {
			offset = arrival + LeadNs - senderNs;
			offsetSet = true;
		}
		int64_t ts = senderNs + offset;
		if (ts < arrival || ts > arrival + AheadMaxNs) {
			offset += arrival + LeadNs - ts;
			ts = arrival + LeadNs;
		}
		return uint64_t(ts);
	}

	// An audio packet stamped `senderNs` with `samples` at `rate`: continuous on the sender's time.
	uint64_t audio(int64_t senderNs, int samples, int rate)
	{
		if (!audioNext || std::llabs(senderNs - audioNext) > AudioJumpNs)
			audioNext = senderNs;
		const uint64_t ts = local(audioNext);
		if (rate > 0)
			audioNext += int64_t(samples) * 1000000000LL / int64_t(rate);
		return ts;
	}
};
