// --selftest: NetClock (RTSP, OMT; docs/28, docs/22) on simulated cameras, 10 minutes each, computed at once: a camera
// clock 2000 ppm fast or slow, the network jittering and holding everything 300 ms every 8 s, and a camera whose own
// times jump 5 s (RTCP aligning its streams, a wrap). The delay at the end must be the delay at the start, frames must
// not come late outside the holds, the picture never goes back in time, and a jump of the camera's times must not
// freeze it. OBSMIX_SELFTEST_ONLY=netclock runs only these (also part of the full run).

#include "SelfTest.hpp"

#include "NetClock.hpp"

#include <algorithm>
#include <cstdint>

namespace {

struct ClockRun {
	double firstMs = 0, lastMs = 0; // delay (placed - captured) averaged over the first and the last minute
	int lateOutsideHolds = 0;        // frames placed before they arrived, not in or right after a hold
	double backwardsMs = 0;          // most a frame was placed before the one before it
	double longestGapMs = 0;         // longest time between two frames placed (a freeze)
};

ClockRun simulate(int ppm, int stallEveryMs, int stallMs, int64_t timeJumpAtMs)
{
	NetClock clock;
	ClockRun run;
	const int64_t period = 1001000000LL / 30; // 29.97 fps by the camera's clock
	const int64_t start = 1000000000000LL;    // our clock at the camera's frame 0
	const int64_t minutes = 10;
	const int64_t frames = minutes * 60 * 30;
	uint32_t random = 12345u;
	double firstSum = 0, lastSum = 0;
	int firstCount = 0, lastCount = 0;
	int64_t lastPlaced = 0;
	for (int64_t n = 0; n < frames; n++) {
		// When the camera took the frame, on our clock, and its own timestamp for it.
		const int64_t captured = start + int64_t(double(n * period) / (1.0 + ppm / 1e6));
		int64_t cameraTime = n * period;
		if (timeJumpAtMs && captured - start >= timeJumpAtMs * 1000000LL)
			cameraTime += 5000000000LL;
		// The network: 20 ms plus up to 15 ms of jitter; a hold delivers what it held at its end.
		random = random * 1103515245u + 12345u;
		int64_t arrival = captured + 20000000LL + int64_t((random >> 8) % 15000u) * 1000LL;
		bool held = false;
		if (stallMs > 0) {
			const int64_t every = int64_t(stallEveryMs) * 1000000LL, stall = int64_t(stallMs) * 1000000LL;
			const int64_t in = (arrival - start) % every;
			if (arrival - start >= every && in < stall) {
				arrival += stall - in;
				held = true;
			}
			// right after a hold the next few frames are still catching up
			if (arrival - start >= every && in >= stall && in < stall + 200000000LL)
				held = true;
		}
		const int64_t placed = clock.placeVideo(cameraTime, arrival);
		const double delayMs = double(placed - captured) / 1e6;
		if (captured - start < 60000000000LL) {
			if (captured - start > 5000000000LL) { // after settling
				firstSum += delayMs;
				firstCount++;
			}
		} else if (captured - start > (minutes - 1) * 60000000000LL) {
			lastSum += delayMs;
			lastCount++;
		}
		if (placed < arrival && !held && captured - start > 5000000000LL)
			run.lateOutsideHolds++;
		if (lastPlaced) {
			run.backwardsMs = std::max(run.backwardsMs, double(lastPlaced - placed) / 1e6);
			run.longestGapMs = std::max(run.longestGapMs, double(placed - lastPlaced) / 1e6);
		}
		lastPlaced = placed;
	}
	run.firstMs = firstCount ? firstSum / firstCount : 0;
	run.lastMs = lastCount ? lastSum / lastCount : 0;
	return run;
}

} // namespace

void SelfTest::addNetClockChecks()
{
	add(0, [this] {
		struct Case {
			const char *name;
			int ppm, every, stall;
			int64_t jumpAtMs;
		};
		const Case cases[] = {
			{"relógio da câmera 2000 ppm adiantado, rede segurando 300 ms a cada 8 s", 2000, 8000, 300, 0},
			{"relógio da câmera 2000 ppm atrasado, rede segurando 300 ms a cada 8 s", -2000, 8000, 300, 0},
			{"relógio certo, rede só irregular", 0, 0, 0, 0},
			{"o tempo da câmera pula 5 s no meio", 0, 0, 0, 120000},
		};
		for (const Case &c : cases) {
			const ClockRun r = simulate(c.ppm, c.every, c.stall, c.jumpAtMs);
			const QString numbers = QStringLiteral("10 min: delay %1 ms first minute, %2 ms last minute; %3 late outside holds; "
							       "back in time %4 ms; longest gap %5 ms")
							.arg(r.firstMs, 0, 'f', 1)
							.arg(r.lastMs, 0, 'f', 1)
							.arg(r.lateOutsideHolds)
							.arg(r.backwardsMs, 0, 'f', 1)
							.arg(r.longestGapMs, 0, 'f', 1);
			// A hold delivers late (the gap is the hold); outside holds, at most a frame period of gap.
			const double gapAllowed = c.stall > 0 ? c.stall + 60.0 : 60.0;
			check(QStringLiteral("NetClock: %1").arg(QString::fromUtf8(c.name)),
			      std::abs(r.lastMs - r.firstMs) < 15.0 && r.lastMs < 120.0 && r.lateOutsideHolds < 30 && r.backwardsMs < 5.0 &&
				      r.longestGapMs < gapAllowed,
			      numbers);
		}
	});
}
