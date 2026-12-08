#pragma once

// Video Call on a bad network (docs/25): the guest's video packets put back in order, the lost ones
// asked for again (NACK), no picture with a piece missing ever decoded, and the bitrate the guest may
// send following what the network takes. VideoCallRtp.cpp; used by VideoCall.cpp.

#include <rtc/rtc.hpp>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <vector>

namespace VideoCallImpl {

// What the network did to the guest's video (written by the network thread, read by the others).
struct LinkCounts {
	std::atomic<uint64_t> expected{0};  // packets the guest sent, as far as the numbering tells
	std::atomic<uint64_t> missed{0};    // not there in their turn
	std::atomic<uint64_t> recovered{0}; // ... that came after all (asked for again, or only late)
	std::atomic<uint64_t> lost{0};      // ... given up
	std::atomic<uint64_t> skipped{0};   // good packets not used while waiting for a keyframe
	std::atomic<int64_t> minDelay{INT64_MAX}; // smallest (arrival - sender time) since last read (ns)
	std::atomic<uint64_t> brokenPicture{0};   // 1 << 32 | RTP time of a picture cut short: not to be decoded
};

// Puts the packets in order. No libobs, no network: what to pass on and what to ask for again come
// out of add(), so the selftest drives it with a model.
class PacketOrder {
public:
	explicit PacketOrder(std::shared_ptr<LinkCounts> counts) : counts(std::move(counts)) {}
	struct Result {
		rtc::message_vector pass;         // in order, whole pictures from a keyframe on
		std::vector<uint16_t> askAgain;   // sequence numbers
		bool needKeyframe = false;
	};
	void add(rtc::message_ptr packet, uint64_t now, Result &out);

private:
	struct Missing {
		uint64_t since = 0, asked = 0;
		int asks = 0;
	};
	void deliver(rtc::message_ptr packet, Result &out);
	void giveUp(int64_t upTo, Result &out);
	std::shared_ptr<LinkCounts> counts;
	bool started = false;
	int64_t next = 0, highest = -1; // sequence numbers without the 16-bit wrap
	std::map<int64_t, rtc::message_ptr> waiting;
	std::map<int64_t, Missing> missing;
	bool needKey = true;
	bool pictureOpen = false; // the last packet passed on did not end its picture
	uint32_t lastRtp = 0;
	uint64_t answerTime = 100000000; // how long an asked packet takes to come (ns, smoothed)
};

// PacketOrder on the guest's video track, between the depacketizer and the RTCP session.
class PacketOrderHandler : public rtc::MediaHandler {
public:
	PacketOrderHandler(std::shared_ptr<LinkCounts> counts_, std::function<void()> needKeyframe)
		: counts(counts_), order(std::move(counts_)), needKeyframe(std::move(needKeyframe))
	{
	}
	void incoming(rtc::message_vector &messages, const rtc::message_callback &send) override;

private:
	void noteDelay(uint32_t rtp, uint64_t now);
	std::shared_ptr<LinkCounts> counts;
	PacketOrder order;
	std::function<void()> needKeyframe;
	bool haveRtp = false;
	uint32_t lastRtp = 0;
	int64_t ticks = 0; // the sender's time (90 kHz), without the 32-bit wrap
};

// --selftest: takes packets out as they arrive and gives them back 60 ms later, as the guest's browser
// sending them again would. (Its real answer cannot be used: the encryption layer has seen the first
// copy and refuses the second as a replay. The test page reports how many it sent again.)
class TestLossHandler : public rtc::MediaHandler {
public:
	explicit TestLossHandler(std::shared_ptr<std::atomic<int>> percent) : percent(std::move(percent)) {}
	void incoming(rtc::message_vector &messages, const rtc::message_callback &send) override;

private:
	std::shared_ptr<std::atomic<int>> percent;
	std::deque<std::pair<uint64_t, rtc::message_ptr>> away;
	uint32_t random = 1;
};

// The guest's reports on the return picture: round trip and how much of it they lose.
struct ReturnReport {
	std::atomic<int> roundTripMs{-1};
	std::atomic<int> lossPermille{-1};
};
class ReturnReportWatch : public rtc::MediaHandler {
public:
	ReturnReportWatch(std::shared_ptr<ReturnReport> report, uint32_t ssrc) : report(std::move(report)), ssrc(ssrc) {}
	void incoming(rtc::message_vector &messages, const rtc::message_callback &send) override;

private:
	std::shared_ptr<ReturnReport> report;
	uint32_t ssrc;
};

// What the guest may send (kbps), once a second: down at once when packets go missing or pile up on
// the way (queue), up slowly after some calm seconds.
class RateControl {
public:
	static constexpr int Floor = 300, LossFloor = 600, Start = 1500; // LossFloor: some loss, nothing piling up
	void reset() { *this = RateControl(); }
	int update(double missedPercent, int queueMs, int receivedKbps, int ceilingKbps);
	int kbps() const { return int(rate); }

private:
	double rate = Start;
	double missed = 0; // smoothed: a second of a still picture is only a few packets
	int calm = 0, hold = 0;
};

// Delay above the path's own (ms): the packets piling up on the way. Once a second.
class QueueDelay {
public:
	int update(int64_t minDelay); // INT64_MAX: nothing arrived
	void reset() { history.clear(); }

private:
	std::deque<int64_t> history; // the smallest of each of the last 30 s
};

} // namespace VideoCallImpl
