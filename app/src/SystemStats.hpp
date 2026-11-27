#pragma once

#include <QtGlobal>

#include <atomic>
#include <mutex>
#include <thread>

// CPU, GPU and memory use for the status bar, read the way the system monitor reads them
// (Windows: the same performance counters as Task Manager), so the numbers match it:
// - CPU: obsMix and the whole system, in "processor utility" (Task Manager counts turbo clocks,
//   so it shows more than plain processor time);
// - GPU: the busiest engine of the graphics card, for obsMix and for everything (Task Manager's
//   "GPU" column and its Performance tab);
// - memory: obsMix's dedicated video memory and its private working set (Task Manager's
//   "Memory" column).
// Reading some of the counters takes tens of milliseconds, so they are read on a thread of their
// own once a second; the status bar only takes the last values. -1 = not available here.
class SystemStats {
public:
	struct Values {
		double cpuProcess = -1, cpuTotal = -1; // %
		double gpuProcess = -1, gpuTotal = -1; // %
		qint64 gpuMemory = -1;                 // bytes of dedicated video memory used by obsMix
		qint64 ram = -1;                       // bytes, obsMix's private working set
		qint64 ramAvailable = -1;              // bytes the system can still give (Linux: MemAvailable); -1 = ask libobs
	};

	SystemStats();
	~SystemStats();
	Values latest() const;

private:
	void run();

	mutable std::mutex mutex;
	Values values;
	std::atomic<bool> stopping{false};
	std::thread worker;
};
