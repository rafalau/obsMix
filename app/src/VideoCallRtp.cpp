// See VideoCallRtp.hpp.

#include "VideoCallRtp.hpp"

#include <util/platform.h>

#include <algorithm>
#include <chrono>
#include <cmath>

namespace VideoCallImpl {

namespace {

constexpr uint64_t Ms = 1000000;
constexpr uint64_t MinWaitNs = 120 * Ms, MaxWaitNs = 400 * Ms; // for a missing packet, then a keyframe
constexpr int MaxAsks = 6;
constexpr size_t MaxMissing = 250;              // more than this: a keyframe is quicker
constexpr int64_t MaxJump = 2000;               // numbering this far off: the guest started a new stream

struct Header {
	uint16_t seq = 0;
	uint32_t rtp = 0, ssrc = 0;
	bool marker = false;
	const uint8_t *payload = nullptr;
	size_t size = 0;
};

uint32_t read32(const uint8_t *b)
{
	return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
}

bool readHeader(const rtc::message_ptr &m, Header &h)
{
	const auto *b = reinterpret_cast<const uint8_t *>(m->data());
	const size_t size = m->size();
	if (size < 12)
		return false;
	size_t at = 12 + size_t(b[0] & 0x0F) * 4;
	if ((b[0] & 0x10) && size >= at + 4)
		at += 4 + (size_t(b[at + 2]) << 8 | b[at + 3]) * 4;
	if (at > size)
		return false;
	h.marker = b[1] & 0x80;
	h.seq = uint16_t(b[2] << 8 | b[3]);
	h.rtp = read32(b + 4);
	h.ssrc = read32(b + 8);
	h.payload = b + at;
	h.size = size - at;
	return true;
}

// Does a keyframe start with this packet: its parameter sets, or the first slice of an IDR picture.
bool startsKeyframe(const uint8_t *p, size_t size)
{
	if (size < 2)
		return false;
	const int type = p[0] & 0x1F;
	if (type == 7)
		return true;
	if (type == 5)
		return p[1] & 0x80; // first_mb_in_slice = 0
	if (type == 24) // several NAL units in one packet
		return size > 4 && ((p[3] & 0x1F) == 7 || ((p[3] & 0x1F) == 5 && (p[4] & 0x80)));
	if (type == 28) // a NAL unit in pieces: the first piece
		return size > 2 && (p[1] & 0x80) && (p[1] & 0x1F) == 5 && (p[2] & 0x80);
	return false;
}

} // namespace

void PacketOrder::deliver(rtc::message_ptr packet, Result &out)
{
	Header h;
	if (!readHeader(packet, h))
		return;
	if (needKey) {
		if (!startsKeyframe(h.payload, h.size)) {
			counts->skipped++;
			out.needKeyframe = true;
			return;
		}
		needKey = false;
	}
	lastRtp = h.rtp;
	pictureOpen = !h.marker;
	out.pass.push_back(std::move(packet));
}

// The packets missing before `upTo` are not waited for any more: every picture from there on builds
// on one that is not whole, so nothing is shown until the next keyframe (the last good one stays).
void PacketOrder::giveUp(int64_t upTo, Result &out)
{
	for (auto it = missing.begin(); it != missing.end() && it->first < upTo;) {
		counts->lost++;
		it = missing.erase(it);
	}
	next = upTo;
	needKey = true;
	out.needKeyframe = true;
	if (pictureOpen) // its end is gone: the depacketizer would hand over what it has
		counts->brokenPicture = uint64_t(1) << 32 | lastRtp;
	pictureOpen = false;
}

void PacketOrder::add(rtc::message_ptr packet, uint64_t now, Result &out)
{
	Header h;
	if (!readHeader(packet, h))
		return;
	int64_t seq = h.seq;
	if (started)
		seq = highest + int16_t(h.seq - uint16_t(highest));
	else
		seq += 1 << 20; // room for packets before the first one
	if (started && std::llabs(seq - highest) > MaxJump) {
		waiting.clear();
		missing.clear();
		giveUp(seq, out);
		highest = seq - 1;
	}
	if (!started) {
		started = true;
		next = seq;
		highest = seq - 1;
	}
	if (seq < next || waiting.count(seq))
		return; // repeated, or too late
	if (seq > highest) {
		counts->expected += uint64_t(seq - highest);
		for (int64_t s = highest + 1; s < seq; s++) {
			missing[s].since = now;
			counts->missed++;
		}
		highest = seq;
	} else if (auto it = missing.find(seq); it != missing.end()) {
		counts->recovered++;
		if (it->second.asks == 1 && now > it->second.asked)
			answerTime = (answerTime * 7 + (now - it->second.asked)) / 8;
		missing.erase(it);
	}
	waiting.emplace(seq, std::move(packet));

	auto pass = [&] {
		while (!waiting.empty() && waiting.begin()->first == next) {
			deliver(std::move(waiting.begin()->second), out);
			waiting.erase(waiting.begin());
			next++;
		}
	};
	pass();
	const uint64_t wait = std::clamp(answerTime * 3, MinWaitNs, MaxWaitNs);
	while (!waiting.empty() && !missing.empty() &&
	       (now - missing.begin()->second.since > wait || missing.size() > MaxMissing)) {
		giveUp(waiting.begin()->first, out);
		pass();
	}
	const uint64_t again = std::max(answerTime * 3 / 2, 30 * Ms);
	for (auto &[s, m] : missing) {
		// The first time at once: the next packet, the next chance to ask, may be a whole picture away.
		if (m.asks >= MaxAsks || (m.asks && now - m.asked < again))
			continue;
		m.asked = now;
		m.asks++;
		out.askAgain.push_back(uint16_t(s));
	}
}

// How long the packet was on the way, against an unknown constant: only its changes mean something.
void PacketOrderHandler::noteDelay(uint32_t rtp, uint64_t now)
{
	ticks += haveRtp ? int64_t(int32_t(rtp - lastRtp)) : 0;
	haveRtp = true;
	lastRtp = rtp;
	const int64_t delay = int64_t(now) - ticks * 100000 / 9; // (1 / 90000 s in ns)
	int64_t smallest = counts->minDelay.load();
	while (delay < smallest && !counts->minDelay.compare_exchange_weak(smallest, delay)) {
	}
}

void PacketOrderHandler::incoming(rtc::message_vector &messages, const rtc::message_callback &send)
{
	rtc::message_vector kept;
	PacketOrder::Result out;
	uint32_t ssrc = 0;
	const uint64_t now = os_gettime_ns();
	for (auto &m : messages) {
		if (!m || m->type == rtc::Message::Control) {
			kept.push_back(std::move(m));
			continue;
		}
		Header h;
		if (!readHeader(m, h))
			continue;
		ssrc = h.ssrc;
		noteDelay(h.rtp, now);
		order.add(std::move(m), now, out);
	}
	for (auto &m : out.pass)
		kept.push_back(std::move(m));
	messages.swap(kept);
	if (!out.askAgain.empty()) { // RTCP generic NACK (RFC 4585): a number and a mask of the 16 after it
		std::vector<std::pair<uint16_t, uint16_t>> parts;
		for (uint16_t s : out.askAgain) {
			const uint16_t after = parts.empty() ? uint16_t(0) : uint16_t(s - parts.back().first);
			if (!parts.empty() && after >= 1 && after <= 16)
				parts.back().second |= uint16_t(1u << (after - 1));
			else
				parts.emplace_back(s, uint16_t(0));
		}
		auto nack = rtc::make_message(12 + parts.size() * 4, rtc::Message::Control);
		auto *b = reinterpret_cast<uint8_t *>(nack->data());
		const size_t words = 2 + parts.size();
		b[0] = 0x81;
		b[1] = 205;
		b[2] = uint8_t(words >> 8);
		b[3] = uint8_t(words);
		for (int i = 0; i < 4; i++)
			b[4 + i] = b[8 + i] = uint8_t(ssrc >> (24 - i * 8));
		for (size_t i = 0; i < parts.size(); i++) {
			b[12 + i * 4] = uint8_t(parts[i].first >> 8);
			b[13 + i * 4] = uint8_t(parts[i].first);
			b[14 + i * 4] = uint8_t(parts[i].second >> 8);
			b[15 + i * 4] = uint8_t(parts[i].second);
		}
		send(nack);
	}
	if (out.needKeyframe)
		needKeyframe();
}

void TestLossHandler::incoming(rtc::message_vector &messages, const rtc::message_callback &)
{
	const int lose = percent->load();
	if (lose <= 0 && away.empty())
		return;
	const uint64_t now = os_gettime_ns();
	rtc::message_vector kept;
	while (!away.empty() && away.front().first <= now) {
		kept.push_back(std::move(away.front().second));
		away.pop_front();
	}
	for (auto &m : messages) {
		random = random * 1103515245u + 12345u;
		if (m && m->type != rtc::Message::Control && int((random >> 8) % 100) < lose)
			away.emplace_back(now + 60 * Ms, std::move(m));
		else
			kept.push_back(std::move(m));
	}
	messages.swap(kept);
}

void ReturnReportWatch::incoming(rtc::message_vector &messages, const rtc::message_callback &)
{
	for (const auto &m : messages) {
		if (!m || m->type != rtc::Message::Control)
			continue;
		const auto *b = reinterpret_cast<const uint8_t *>(m->data());
		for (size_t at = 0; at + 8 <= m->size();) {
			const size_t length = (size_t(b[at + 2]) << 8 | b[at + 3]) * 4 + 4;
			const int type = b[at + 1];
			if (at + length > m->size())
				break;
			if (type == 200 || type == 201) {
				size_t block = at + (type == 200 ? 28 : 8);
				for (int i = 0; i < (b[at] & 0x1F) && block + 24 <= at + length; i++, block += 24) {
					if (read32(b + block) != ssrc)
						continue;
					report->lossPermille = int(b[block + 4]) * 1000 / 256;
					const uint32_t sent = read32(b + block + 16), held = read32(b + block + 20);
					if (!sent)
						continue;
					// The time our last report left (the middle of its NTP time, libdatachannel takes it
					// from the system clock), in 1/65536 s.
					const double s = std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
					const uint32_t now = uint32_t(uint64_t(std::floor((s + 2208988800.0) * 65536.0)));
					const int32_t trip = int32_t(now - sent - held);
					if (trip >= 0 && trip < 10 * 65536)
						report->roundTripMs = int(int64_t(trip) * 1000 / 65536);
				}
			}
			at += length;
		}
	}
}

int RateControl::update(double missedNow, int queueMs, int receivedKbps, int ceilingKbps)
{
	missed = missed * 0.6 + missedNow * 0.4;
	const double missedPercent = missed;
	if (hold > 0)
		hold--;
	if (missedPercent > 3.0 || queueMs > 150) {
		calm = 0;
		if (hold == 0) { // the next step down waits until this one could show
			const double from = receivedKbps > 0 ? std::min(rate, double(receivedKbps)) : rate;
			const double down = from * (queueMs > 500 || missedPercent > 15.0 ? 0.5 : 0.75);
			// A little loss with nothing piling up is the radio, not too much being sent.
			const bool radio = queueMs <= 150 && missedPercent <= 10.0;
			rate = radio ? std::min(rate, std::max(down, double(LossFloor))) : down;
			hold = 2;
		}
	} else if (missedPercent < 1.0 && queueMs < 60) {
		// Not far above what really comes: a still picture says nothing about the network.
		if (++calm >= 4 && rate < std::max(receivedKbps * 2.0, 1000.0))
			rate *= 1.08;
	} else {
		calm = 0;
	}
	rate = std::clamp(rate, double(std::min(Floor, ceilingKbps)), double(ceilingKbps));
	return int(rate);
}

int QueueDelay::update(int64_t minDelay)
{
	if (minDelay == INT64_MAX)
		return 0;
	history.push_back(minDelay);
	if (history.size() > 30)
		history.pop_front();
	const int64_t base = *std::min_element(history.begin(), history.end());
	const int64_t queue = (minDelay - base) / int64_t(Ms);
	if (queue > 5000) { // a new clock on the guest's side (camera opened again)
		history.assign(1, minDelay);
		return 0;
	}
	return int(queue);
}

} // namespace VideoCallImpl
