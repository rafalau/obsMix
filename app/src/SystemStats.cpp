#include "SystemStats.hpp"

#include <algorithm>
#include <chrono>
#include <map>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#endif

namespace {

#ifdef _WIN32
// All instances of a wildcard counter: name -> value.
std::vector<std::pair<std::wstring, double>> readArray(PDH_HCOUNTER counter)
{
	std::vector<std::pair<std::wstring, double>> out;
	DWORD bytes = 0, count = 0;
	if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, nullptr) !=
	    PDH_MORE_DATA)
		return out;
	std::vector<char> buffer(bytes);
	auto *items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W *>(buffer.data());
	if (PdhGetFormattedCounterArrayW(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, &bytes, &count, items) != ERROR_SUCCESS)
		return out;
	for (DWORD i = 0; i < count; i++)
		if (items[i].FmtValue.CStatus == PDH_CSTATUS_VALID_DATA || items[i].FmtValue.CStatus == PDH_CSTATUS_NEW_DATA)
			out.emplace_back(items[i].szName, items[i].FmtValue.doubleValue);
	return out;
}

double readOne(PDH_HCOUNTER counter)
{
	PDH_FMT_COUNTERVALUE v;
	if (PdhGetFormattedCounterValue(counter, PDH_FMT_DOUBLE | PDH_FMT_NOCAP100, nullptr, &v) != ERROR_SUCCESS)
		return -1;
	return v.doubleValue;
}

// "pid_1234_luid_0x..._phys_0_eng_3_engtype_3D" -> the engine ("luid_..._eng_3") and the pid.
bool splitEngine(const std::wstring &name, unsigned long *pid, std::wstring *engine)
{
	if (name.rfind(L"pid_", 0) != 0)
		return false;
	*pid = std::wcstoul(name.c_str() + 4, nullptr, 10);
	const size_t luid = name.find(L"_luid_");
	const size_t type = name.find(L"_engtype_");
	if (luid == std::wstring::npos)
		return false;
	*engine = name.substr(luid, type == std::wstring::npos ? std::wstring::npos : type - luid);
	return true;
}

ULONGLONG fileTime(const FILETIME &f)
{
	return (ULONGLONG(f.dwHighDateTime) << 32) | f.dwLowDateTime;
}
#endif

} // namespace

SystemStats::SystemStats()
{
	worker = std::thread([this] { run(); });
}

SystemStats::~SystemStats()
{
	stopping = true;
	if (worker.joinable())
		worker.join();
}

SystemStats::Values SystemStats::latest() const
{
	std::lock_guard<std::mutex> lock(mutex);
	return values;
}

void SystemStats::run()
{
#ifdef _WIN32
	PDH_HQUERY query = nullptr;
	if (PdhOpenQueryW(nullptr, 0, &query) != ERROR_SUCCESS)
		return;
	PDH_HCOUNTER utility = nullptr, time = nullptr, gpuEngine = nullptr, gpuMemory = nullptr;
	PdhAddEnglishCounterW(query, L"\\Processor Information(_Total)\\% Processor Utility", 0, &utility);
	PdhAddEnglishCounterW(query, L"\\Processor Information(_Total)\\% Processor Time", 0, &time);
	PdhAddEnglishCounterW(query, L"\\GPU Engine(*)\\Utilization Percentage", 0, &gpuEngine);
	PdhAddEnglishCounterW(query, L"\\GPU Process Memory(*)\\Dedicated Usage", 0, &gpuMemory);
	PdhCollectQueryData(query);

	const unsigned long self = GetCurrentProcessId();
	HANDLE process = GetCurrentProcess();
	SYSTEM_INFO info;
	GetSystemInfo(&info);
	const double cores = std::max<DWORD>(1, info.dwNumberOfProcessors);
	FILETIME created, exited, kernel, user;
	GetProcessTimes(process, &created, &exited, &kernel, &user);
	ULONGLONG lastCpu = fileTime(kernel) + fileTime(user);
	auto lastAt = std::chrono::steady_clock::now();

	while (!stopping) {
		// One second between readings, in small steps so closing never waits long.
		for (int i = 0; i < 10 && !stopping; i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		if (stopping)
			break;
		PdhCollectQueryData(query);
		Values v;

		// CPU. The system: processor utility (what Task Manager shows). obsMix: its processor time
		// over all cores, scaled the same way (utility / time) so it matches Task Manager's column.
		const double util = utility ? readOne(utility) : -1;
		const double plain = time ? readOne(time) : -1;
		v.cpuTotal = util >= 0 ? std::min(100.0, util) : plain;
		GetProcessTimes(process, &created, &exited, &kernel, &user);
		const ULONGLONG cpu = fileTime(kernel) + fileTime(user);
		const auto now = std::chrono::steady_clock::now();
		const double elapsed100ns = std::chrono::duration<double>(now - lastAt).count() * 1e7;
		double processPct = elapsed100ns > 0 ? double(cpu - lastCpu) / elapsed100ns / cores * 100.0 : 0;
		if (util > 0 && plain > 0)
			processPct *= util / plain;
		v.cpuProcess = std::clamp(processPct, 0.0, 100.0);
		lastCpu = cpu;
		lastAt = now;

		// GPU: per engine, the sum of what every process uses; the card's use is its busiest engine
		// (like Task Manager), obsMix's is its own busiest engine.
		if (gpuEngine) {
			std::map<std::wstring, double> all, mine;
			for (const auto &[name, value] : readArray(gpuEngine)) {
				unsigned long pid = 0;
				std::wstring engine;
				if (!splitEngine(name, &pid, &engine))
					continue;
				all[engine] += value;
				if (pid == self)
					mine[engine] += value;
			}
			double busiest = 0, mineBusiest = 0;
			for (const auto &[e, value] : all)
				busiest = std::max(busiest, value);
			for (const auto &[e, value] : mine)
				mineBusiest = std::max(mineBusiest, value);
			v.gpuTotal = std::min(100.0, busiest);
			v.gpuProcess = std::min(100.0, mineBusiest);
		}
		if (gpuMemory) {
			double bytes = 0;
			for (const auto &[name, value] : readArray(gpuMemory)) {
				unsigned long pid = 0;
				std::wstring adapter;
				if (splitEngine(name, &pid, &adapter) && pid == self)
					bytes += value;
			}
			v.gpuMemory = qint64(bytes);
		}

		// RAM: the private working set (Task Manager's "Memory" column).
		PROCESS_MEMORY_COUNTERS_EX2 memory{};
		if (GetProcessMemoryInfo(process, reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&memory), sizeof(memory)))
			v.ram = qint64(memory.PrivateWorkingSetSize);

		std::lock_guard<std::mutex> lock(mutex);
		values = v;
	}
	PdhCloseQuery(query);
#endif
}
