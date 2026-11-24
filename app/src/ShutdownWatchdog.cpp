#include "ShutdownWatchdog.hpp"

#include <util/base.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <mutex>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {
std::mutex mutex;
std::condition_variable over;
bool armed = false, done = false;
} // namespace

void ShutdownWatchdog::arm(int seconds)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (armed)
			return;
		armed = true;
	}
	std::thread([seconds] {
		std::unique_lock<std::mutex> lock(mutex);
		if (over.wait_for(lock, std::chrono::seconds(seconds), [] { return done; }))
			return;
		blog(LOG_ERROR, "[obsMix] closing took more than %d s (a device driver did not let go): ending the process so "
				"Windows frees the cameras, capture cards and microphones", seconds);
		std::fflush(nullptr); // the log file
#ifdef _WIN32
		TerminateProcess(GetCurrentProcess(), 0);
#else
		_exit(0);
#endif
	}).detach();
}

void ShutdownWatchdog::disarm()
{
	std::lock_guard<std::mutex> lock(mutex);
	done = true;
	over.notify_all();
}
