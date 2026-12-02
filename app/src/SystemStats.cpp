#include "SystemStats.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <map>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dxgi.h>
#include <pdh.h>
#include <pdhmsg.h>
#include <psapi.h>
#elif defined(__linux__)
#include <dlfcn.h>
#include <unistd.h>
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

// "pid_1234_luid_0x..._phys_0_eng_3_engtype_3D" -> the engine ("_luid_..._eng_3") and the pid.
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

// The card an engine belongs to: "_luid_0x00000000_0x00014a22_phys_0_eng_3" -> "luid_0x00000000_0x00014a22".
// Lower case: the counters may write the hex digits either way ("0x00014A22").
std::wstring adapterOf(const std::wstring &engine)
{
	std::wstring luid = engine.size() > 27 ? engine.substr(1, 26) : std::wstring();
	for (wchar_t &c : luid)
		c = wchar_t(std::towlower(c));
	return luid;
}

struct Adapter {
	std::wstring luid; // as the counters name it
	QString name;
	SIZE_T memory = 0;
};

// The real graphics cards, the one with the most video memory first (the one obsMix renders on:
// pickBestGpu). Named by maker; the full name only when two share one.
std::vector<Adapter> listAdapters()
{
	std::vector<Adapter> out;
	IDXGIFactory1 *factory = nullptr;
	if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
		return out;
	std::vector<DXGI_ADAPTER_DESC1> descs;
	IDXGIAdapter1 *adapter = nullptr;
	for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; i++) {
		DXGI_ADAPTER_DESC1 desc = {};
		adapter->GetDesc1(&desc);
		adapter->Release();
		if ((desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || (desc.VendorId == 0x1414 && desc.DeviceId == 0x8c))
			continue;
		descs.push_back(desc);
	}
	factory->Release();
	auto maker = [](UINT vendor) {
		switch (vendor) {
		case 0x10DE: return QStringLiteral("NVIDIA");
		case 0x8086: return QStringLiteral("Intel");
		case 0x1002:
		case 0x1022: return QStringLiteral("AMD");
		default: return QString();
		}
	};
	for (const DXGI_ADAPTER_DESC1 &d : descs) {
		wchar_t luid[40];
		std::swprintf(luid, 40, L"luid_0x%08lx_0x%08lx", static_cast<unsigned long>(d.AdapterLuid.HighPart),
			      static_cast<unsigned long>(d.AdapterLuid.LowPart));
		QString name = maker(d.VendorId);
		const bool shared = std::count_if(descs.begin(), descs.end(), [&](const DXGI_ADAPTER_DESC1 &o) {
					    return o.VendorId == d.VendorId;
				    }) > 1;
		if (name.isEmpty() || shared)
			name = QString::fromWCharArray(d.Description);
		out.push_back({luid, name, d.DedicatedVideoMemory});
	}
	std::stable_sort(out.begin(), out.end(), [](const Adapter &a, const Adapter &b) { return a.memory > b.memory; });
	return out;
}

ULONGLONG fileTime(const FILETIME &f)
{
	return (ULONGLONG(f.dwHighDateTime) << 32) | f.dwLowDateTime;
}
#elif defined(__linux__)

// --- Linux: /proc for CPU and memory (as top / the system monitor), NVML for an NVIDIA card --------

struct CpuTimes {
	unsigned long long busy = 0, total = 0;
};

CpuTimes systemCpu()
{
	CpuTimes t;
	FILE *f = std::fopen("/proc/stat", "r");
	if (!f)
		return t;
	unsigned long long v[10] = {};
	if (std::fscanf(f, "cpu %llu %llu %llu %llu %llu %llu %llu %llu %llu %llu", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5],
			&v[6], &v[7], &v[8], &v[9]) >= 4) {
		// user nice system idle iowait irq softirq steal (guest time is already inside user / nice)
		for (int i = 0; i < 8; i++)
			t.total += v[i];
		t.busy = t.total - v[3] - v[4];
	}
	std::fclose(f);
	return t;
}

unsigned long long processTicks()
{
	FILE *f = std::fopen("/proc/self/stat", "r");
	if (!f)
		return 0;
	char line[1024] = {};
	const size_t n = std::fread(line, 1, sizeof(line) - 1, f);
	std::fclose(f);
	line[n] = 0;
	const char *p = std::strrchr(line, ')'); // the name may hold spaces
	unsigned long long utime = 0, stime = 0;
	if (p && std::sscanf(p + 2, "%*c %*d %*d %*d %*d %*d %*u %*u %*u %*u %*u %llu %llu", &utime, &stime) == 2)
		return utime + stime;
	return 0;
}

// The process's own memory, not shared libraries: RssAnon (closest to Windows' private working set).
qint64 privateMemory()
{
	FILE *f = std::fopen("/proc/self/status", "r");
	if (!f)
		return -1;
	char line[256];
	qint64 kb = -1;
	while (std::fgets(line, sizeof(line), f))
		if (std::sscanf(line, "RssAnon: %lld kB", &kb) == 1)
			break;
	std::fclose(f);
	return kb >= 0 ? kb * 1024 : -1;
}

// Memory the system can still give: MemAvailable counts the disk cache as free (it is handed back at once),
// like `free` and the system monitor. libobs' os_get_sys_free_size leaves the cache out, so the RAM looked full.
qint64 availableMemory()
{
	FILE *f = std::fopen("/proc/meminfo", "r");
	if (!f)
		return -1;
	char line[256];
	qint64 kb = -1;
	while (std::fgets(line, sizeof(line), f))
		if (std::sscanf(line, "MemAvailable: %lld kB", &kb) == 1)
			break;
	std::fclose(f);
	return kb >= 0 ? kb * 1024 : -1;
}

// NVML (libnvidia-ml.so.1, with the NVIDIA driver), looked up at run time: no NVIDIA card = no GPU numbers.
struct Nvml {
	typedef int (*InitFn)();
	typedef int (*CountFn)(unsigned *);
	typedef int (*HandleFn)(unsigned, void **);
	struct Utilization {
		unsigned gpu, memory;
	};
	typedef int (*UtilFn)(void *, Utilization *);
	typedef int (*CodecUtilFn)(void *, unsigned *, unsigned *);
	struct Sample {
		unsigned pid;
		unsigned long long timeStamp;
		unsigned smUtil, memUtil, encUtil, decUtil;
	};
	typedef int (*ProcessUtilFn)(void *, Sample *, unsigned *, unsigned long long);
	struct ProcessInfo {
		unsigned pid;
		unsigned long long usedGpuMemory;
		unsigned gpuInstanceId, computeInstanceId;
	};
	typedef int (*ProcessesFn)(void *, unsigned *, ProcessInfo *);

	UtilFn utilization = nullptr;
	CodecUtilFn encoder = nullptr, decoder = nullptr;
	ProcessUtilFn processUtilization = nullptr;
	ProcessesFn graphics = nullptr, compute = nullptr;
	std::vector<void *> devices;
	std::map<void *, unsigned long long> lastSeen; // per card: the newest process sample read
	std::vector<Sample> samples;

	bool open()
	{
		void *lib = dlopen("libnvidia-ml.so.1", RTLD_NOW);
		if (!lib)
			return false;
		auto init = reinterpret_cast<InitFn>(dlsym(lib, "nvmlInit_v2"));
		auto count = reinterpret_cast<CountFn>(dlsym(lib, "nvmlDeviceGetCount_v2"));
		auto handle = reinterpret_cast<HandleFn>(dlsym(lib, "nvmlDeviceGetHandleByIndex_v2"));
		utilization = reinterpret_cast<UtilFn>(dlsym(lib, "nvmlDeviceGetUtilizationRates"));
		encoder = reinterpret_cast<CodecUtilFn>(dlsym(lib, "nvmlDeviceGetEncoderUtilization"));
		decoder = reinterpret_cast<CodecUtilFn>(dlsym(lib, "nvmlDeviceGetDecoderUtilization"));
		processUtilization = reinterpret_cast<ProcessUtilFn>(dlsym(lib, "nvmlDeviceGetProcessUtilization"));
		graphics = reinterpret_cast<ProcessesFn>(dlsym(lib, "nvmlDeviceGetGraphicsRunningProcesses_v3"));
		compute = reinterpret_cast<ProcessesFn>(dlsym(lib, "nvmlDeviceGetComputeRunningProcesses_v3"));
		unsigned n = 0;
		if (!init || !count || !handle || !utilization || init() != 0 || count(&n) != 0)
			return false;
		for (unsigned i = 0; i < n; i++) {
			void *d = nullptr;
			if (handle(i, &d) == 0)
				devices.push_back(d);
		}
		return !devices.empty();
	}

	// Like Task Manager: the busiest engine (3D / video encode / video decode), for the card and for us.
	void read(unsigned self, SystemStats::Values *v)
	{
		double total = 0, mine = 0;
		qint64 memory = 0;
		bool memoryKnown = false;
		for (void *d : devices) {
			Utilization u{};
			if (utilization(d, &u) == 0)
				total = std::max(total, double(u.gpu));
			unsigned codec = 0, period = 0;
			if (encoder && encoder(d, &codec, &period) == 0)
				total = std::max(total, double(codec));
			if (decoder && decoder(d, &codec, &period) == 0)
				total = std::max(total, double(codec));
			if (processUtilization) {
				// The buffer it wants (it asks for room for every process sample it keeps, ~72 here).
				unsigned long long &since = lastSeen[d];
				unsigned n = 0;
				processUtilization(d, nullptr, &n, since);
				samples.resize(std::max(1u, n));
				n = unsigned(samples.size());
				if (n && processUtilization(d, samples.data(), &n, since) == 0) {
					double sm = 0, enc = 0, dec = 0;
					int count = 0;
					for (unsigned i = 0; i < n; i++) {
						since = std::max(since, samples[i].timeStamp);
						if (samples[i].pid != self)
							continue;
						sm += samples[i].smUtil;
						enc += samples[i].encUtil;
						dec += samples[i].decUtil;
						count++;
					}
					if (count)
						mine = std::max(mine, std::max({sm, enc, dec}) / count);
				}
			}
			for (ProcessesFn list : {graphics, compute}) {
				if (!list)
					continue;
				ProcessInfo info[64];
				unsigned n = 64;
				if (list(d, &n, info) != 0)
					continue;
				for (unsigned i = 0; i < n; i++)
					if (info[i].pid == self && info[i].usedGpuMemory != ~0ULL) {
						memory += qint64(info[i].usedGpuMemory);
						memoryKnown = true;
					}
				if (memoryKnown)
					break; // a process in both lists holds the same memory
			}
		}
		v->gpus = {{QStringLiteral("NVIDIA"), std::min(100.0, mine), std::min(100.0, total)}};
		if (memoryKnown)
			v->gpuMemory = memory;
	}
};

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

	const std::vector<Adapter> adapters = listAdapters();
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

		// GPU, per card: per engine, the sum of what every process uses; the card's use is its busiest
		// engine (like Task Manager), obsMix's is its own busiest engine there.
		if (gpuEngine && !adapters.empty()) {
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
			for (const Adapter &a : adapters) {
				SystemStats::Values::Gpu g;
				g.name = a.name;
				for (const auto &[e, value] : all)
					if (adapterOf(e) == a.luid)
						g.total = std::max(g.total, std::min(100.0, value));
				for (const auto &[e, value] : mine)
					if (adapterOf(e) == a.luid)
						g.process = std::max(g.process, std::min(100.0, value));
				v.gpus.push_back(g);
			}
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
#elif defined(__linux__)
	const double cores = std::max(1L, sysconf(_SC_NPROCESSORS_ONLN));
	const double ticksPerSecond = std::max(1L, sysconf(_SC_CLK_TCK));
	Nvml nvml;
	const bool gpu = nvml.open();
	const unsigned self = unsigned(getpid());
	CpuTimes lastSystem = systemCpu();
	unsigned long long lastProcess = processTicks();
	auto lastAt = std::chrono::steady_clock::now();
	while (!stopping) {
		for (int i = 0; i < 10 && !stopping; i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		if (stopping)
			break;
		Values v;
		const CpuTimes system = systemCpu();
		if (system.total > lastSystem.total)
			v.cpuTotal = std::clamp(100.0 * double(system.busy - lastSystem.busy) / double(system.total - lastSystem.total), 0.0, 100.0);
		const unsigned long long process = processTicks();
		const auto now = std::chrono::steady_clock::now();
		const double seconds = std::chrono::duration<double>(now - lastAt).count();
		if (seconds > 0) // over all cores, like Windows' Task Manager (top would show up to 100 % per core)
			v.cpuProcess = std::clamp(double(process - lastProcess) / ticksPerSecond / seconds / cores * 100.0, 0.0, 100.0);
		lastSystem = system;
		lastProcess = process;
		lastAt = now;
		if (gpu)
			nvml.read(self, &v);
		v.ram = privateMemory();
		v.ramAvailable = availableMemory();
		std::lock_guard<std::mutex> lock(mutex);
		values = v;
	}
#endif
}
