#pragma once
// The obsMix Controller has no libobs: the steady clock libobs offers (os_gettime_ns), for the code it
// shares with obsMix.
#include <chrono>
#include <cstdint>

inline uint64_t os_gettime_ns()
{
	return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count());
}
