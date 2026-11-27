#include "UiWatchdog.hpp"

#include <util/base.h>

#include <QObject>
#include <QTimer>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace {

using Clock = std::chrono::steady_clock;

constexpr int BeatMs = 100;   // the interface marks itself alive this often
constexpr int StuckMs = 250;  // longer than this without a mark is logged

std::atomic<long long> lastBeat{0}; // ms since the clock's epoch
std::mutex waitMutex;
std::condition_variable wake;
bool stopping = false;
std::thread watcher;

long long nowMs()
{
	return std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now().time_since_epoch()).count();
}

void watch()
{
	long long worst = 0;
	for (;;) {
		{
			std::unique_lock<std::mutex> lock(waitMutex);
			if (wake.wait_for(lock, std::chrono::milliseconds(50), [] { return stopping; }))
				return;
		}
		const long long gap = nowMs() - lastBeat.load();
		if (gap > StuckMs + BeatMs) {
			worst = std::max(worst, gap - BeatMs);
		} else if (worst) {
			blog(LOG_WARNING, "[obsMix] the interface was busy for %lld ms", worst);
			worst = 0;
		}
	}
}

} // namespace

void UiWatchdog::start(QObject *app)
{
	lastBeat = nowMs();
	auto *beat = new QTimer(app);
	beat->setInterval(BeatMs);
	QObject::connect(beat, &QTimer::timeout, [] { lastBeat = nowMs(); });
	beat->start();
	watcher = std::thread(watch);
}

void UiWatchdog::stop()
{
	{
		std::lock_guard<std::mutex> lock(waitMutex);
		stopping = true;
	}
	wake.notify_all();
	if (watcher.joinable())
		watcher.join();
}
