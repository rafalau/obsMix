#include "SrtLink.hpp"

#ifdef OBSMIX_OWN_SRT // other systems: SRT inputs stay on OBS's media source (Engine.cpp sourceIdFor)

#include <util/base.h>
#include <util/platform.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <dlfcn.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#endif

#include <srt/srt.h>

#include <algorithm>
#include <chrono>
#include <cstring>
#include <mutex>
#include <thread>

namespace {

// libsrt's functions, from the copy already in the program (FFmpeg's).
struct Api {
	bool loaded = false;
	std::string why;
	decltype(&srt_startup) startup = nullptr;
	decltype(&srt_create_socket) createSocket = nullptr;
	decltype(&srt_setsockflag) setFlag = nullptr;
	decltype(&srt_connect) connect = nullptr;
	decltype(&srt_bind) bind = nullptr;
	decltype(&srt_listen) listen = nullptr;
	decltype(&srt_accept) accept = nullptr;
	decltype(&srt_rendezvous) rendezvous = nullptr;
	decltype(&srt_recvmsg) recvmsg = nullptr;
	decltype(&srt_sendmsg) sendmsg = nullptr;
	decltype(&srt_close) close = nullptr;
	decltype(&srt_getsockstate) state = nullptr;
	decltype(&srt_getlasterror) lastError = nullptr;
	decltype(&srt_getlasterror_str) lastErrorText = nullptr;
	decltype(&srt_setloglevel) setLogLevel = nullptr;
	decltype(&srt_bstats) bstats = nullptr;
};

const Api &api()
{
	static Api a;
	static std::once_flag once;
	std::call_once(once, [] {
#ifdef _WIN32
		// srt.dll next to obsmix.exe (obs-deps): the copy FFmpeg's avformat uses.
		HMODULE lib = GetModuleHandleW(L"srt.dll");
		if (!lib)
			lib = LoadLibraryW(L"srt.dll");
		auto symbol = [lib](const char *name) { return reinterpret_cast<void *>(GetProcAddress(lib, name)); };
#else
		void *lib = nullptr;
		for (const char *name : {"libsrt-gnutls.so.1.5", "libsrt-openssl.so.1.5", "libsrt.so.1.5", "libsrt.so.1"}) {
			lib = dlopen(name, RTLD_NOW | RTLD_NOLOAD); // the copy FFmpeg loaded
			if (lib)
				break;
		}
		for (const char *name : {"libsrt-gnutls.so.1.5", "libsrt-openssl.so.1.5", "libsrt.so.1.5", "libsrt.so.1"}) {
			if (lib)
				break;
			lib = dlopen(name, RTLD_NOW);
		}
		auto symbol = [lib](const char *name) { return dlsym(lib, name); };
#endif
		if (!lib) {
			a.why = "libsrt not found";
			return;
		}
		bool ok = true;
		auto get = [&](auto &fn, const char *name) {
			fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(symbol(name));
			ok = ok && fn;
		};
		get(a.startup, "srt_startup");
		get(a.createSocket, "srt_create_socket");
		get(a.setFlag, "srt_setsockflag");
		get(a.connect, "srt_connect");
		get(a.bind, "srt_bind");
		get(a.listen, "srt_listen");
		get(a.accept, "srt_accept");
		get(a.rendezvous, "srt_rendezvous");
		get(a.recvmsg, "srt_recvmsg");
		get(a.sendmsg, "srt_sendmsg");
		get(a.close, "srt_close");
		get(a.state, "srt_getsockstate");
		get(a.lastError, "srt_getlasterror");
		get(a.lastErrorText, "srt_getlasterror_str");
		get(a.setLogLevel, "srt_setloglevel");
		get(a.bstats, "srt_bstats");
		if (!ok) {
			a.why = "libsrt is missing functions";
			return;
		}
		a.startup(); // once, never cleaned up: the library stays up while obsMix runs
		// libsrt prints every receive timeout and empty accept (each 100 ms): only real trouble.
		a.setLogLevel(2 /* LOG_CRIT */);
		a.loaded = true;
	});
	return a;
}

bool resolve(const std::string &host, int port, sockaddr_storage *out, int *length)
{
	addrinfo hints = {};
	hints.ai_family = AF_INET;
	hints.ai_socktype = SOCK_DGRAM;
	addrinfo *found = nullptr;
	const std::string service = std::to_string(port);
	if (getaddrinfo(host.empty() ? "0.0.0.0" : host.c_str(), service.c_str(), &hints, &found) != 0 || !found)
		return false;
	std::memcpy(out, found->ai_addr, found->ai_addrlen);
	*length = int(found->ai_addrlen);
	freeaddrinfo(found);
	return true;
}

// The connections open now, for the network report.
std::mutex registryMutex;
std::vector<SrtLink *> registry;

std::string lastErrorText()
{
	const char *text = api().lastErrorText();
	return text ? text : "SRT error";
}

} // namespace

bool SrtLink::available(std::string *why)
{
	const Api &a = api();
	if (why)
		*why = a.why;
	return a.loaded;
}

SrtLink::~SrtLink()
{
	close();
}

void SrtLink::close()
{
	if (!api().loaded)
		return;
	if (listed) {
		std::lock_guard<std::mutex> lock(registryMutex);
		registry.erase(std::remove(registry.begin(), registry.end(), this), registry.end());
		listed = false;
		const Report &r = report;
		if (socket >= 0 && r.packets > 0)
			blog(LOG_INFO, "[obsMix SRT] '%s' closed after %lld s: %lld packets %s, %lld lost, %lld resent, %lld too late",
			     r.label.c_str(), (long long)r.seconds, (long long)r.packets, r.sending ? "sent" : "received",
			     (long long)r.lost, (long long)r.resent, (long long)r.tooLate);
	}
	if (socket >= 0)
		api().close(socket);
	if (listener >= 0)
		api().close(listener);
	socket = listener = -1;
}

bool SrtLink::open(const Options &o, const std::function<bool()> &cancelled, int64_t timeoutNs, std::string *error)
{
	close();
	const Api &a = api();
	if (!a.loaded) {
		*error = a.why;
		return false;
	}
	auto setInt = [&](int s, SRT_SOCKOPT option, int value) { return a.setFlag(s, option, &value, sizeof(value)) == 0; };
	auto setString = [&](int s, SRT_SOCKOPT option, const std::string &value) {
		return value.empty() || a.setFlag(s, option, value.data(), int(value.size())) == 0;
	};
	auto configure = [&](int s) {
		setInt(s, SRTO_RCVSYN, 0); // connecting is polled (no epoll, see the header)
		setInt(s, SRTO_LATENCY, o.latencyMs);
		setInt(s, SRTO_CONNTIMEO, 3000);
		// A network that reorders (Wi-Fi, ZeroTier): a packet coming a little after the next ones is not lost.
		// Without this every reordered packet is asked for again at once: the sender repeats it for nothing
		// and the link shows a loss that is not there.
		setInt(s, SRTO_LOSSMAXTTL, maxReorderWait(o.latencyMs));
		if (!o.passphrase.empty()) {
			setInt(s, SRTO_PBKEYLEN, o.keyLength);
			setString(s, SRTO_PASSPHRASE, o.passphrase);
		}
	};
	const int64_t until = timeoutNs > 0 ? int64_t(os_gettime_ns()) + timeoutNs : 0;
	auto expired = [&] { return cancelled() || (until && int64_t(os_gettime_ns()) > until); };

	sockaddr_storage local = {}, remote = {};
	int localLength = 0, remoteLength = 0;
	const int localPort = o.mode == Mode::Rendezvous && o.localPort > 0 ? o.localPort : o.port;
	if (!resolve(std::string(), localPort, &local, &localLength)) {
		*error = "bad port";
		return false;
	}
	if (o.mode != Mode::Listener && !resolve(o.host, o.port, &remote, &remoteLength)) {
		*error = "unknown host " + o.host;
		return false;
	}

	int s = a.createSocket();
	if (s < 0) {
		*error = lastErrorText();
		return false;
	}
	configure(s);
	if (o.mode == Mode::Listener) {
		listener = s;
		if (a.bind(s, reinterpret_cast<sockaddr *>(&local), localLength) != 0 || a.listen(s, 1) != 0) {
			*error = lastErrorText();
			close();
			return false;
		}
		// Waits for the caller (non-blocking accept, polled).
		while (!expired()) {
			const int accepted = a.accept(s, nullptr, nullptr);
			if (accepted >= 0) {
				socket = accepted;
				a.close(listener); // one caller per input
				listener = -1;
				break;
			}
			if (a.lastError(nullptr) != SRT_EASYNCRCV) { // the listening socket broke: start over
				*error = lastErrorText();
				close();
				return false;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(50));
		}
		if (socket < 0) {
			*error = cancelled() ? "stopped" : "nobody called";
			close();
			return false;
		}
	} else {
		socket = s;
		setString(s, SRTO_STREAMID, o.streamId);
		int started;
		if (o.mode == Mode::Rendezvous) {
			setInt(s, SRTO_RENDEZVOUS, 1);
			started = a.rendezvous(s, reinterpret_cast<sockaddr *>(&local), localLength,
					       reinterpret_cast<sockaddr *>(&remote), remoteLength);
		} else {
			started = a.connect(s, reinterpret_cast<sockaddr *>(&remote), remoteLength);
		}
		if (started == SRT_ERROR) {
			*error = lastErrorText();
			close();
			return false;
		}
		for (;;) {
			const SRT_SOCKSTATUS st = a.state(s);
			if (st == SRTS_CONNECTED)
				break;
			if (st != SRTS_INIT && st != SRTS_OPENED && st != SRTS_CONNECTING) {
				*error = "connection failed (nobody answered on the other side?)";
				close();
				return false;
			}
			if (expired()) {
				*error = cancelled() ? "stopped" : "connection timed out";
				close();
				return false;
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(20));
		}
	}
	// Reading: blocking with a short timeout, so the receive thread sees `stop`.
	setInt(socket, SRTO_RCVSYN, 1);
	setInt(socket, SRTO_RCVTIMEO, 100);
	setInt(socket, SRTO_SNDSYN, 1);
	setInt(socket, SRTO_SNDTIMEO, 200); // stopping waits for at most this
	{
		std::lock_guard<std::mutex> lock(registryMutex);
		report = Report{};
		report.label = o.label;
		report.sending = o.sending;
		registry.push_back(this);
		listed = true;
	}
	connectedAt = os_gettime_ns();
	nextMeasure = connectedAt + 1000000000ULL;
	nextLog = connectedAt + 10000000000ULL;
	loggedLost = loggedLate = loggedResent = loggedPackets = received = 0;
	marks.clear();
	return true;
}

void SrtLink::measure()
{
	const uint64_t now = os_gettime_ns();
	if (now < nextMeasure || socket < 0)
		return;
	nextMeasure = now + 1000000000ULL;
	SRT_TRACEBSTATS s = {};
	if (api().bstats(socket, &s, 1) != 0) // 1: the "last second" counters start again
		return;
	Report r;
	r.sending = report.sending;
	r.latencyMs = r.sending ? s.msSndTsbPdDelay : s.msRcvTsbPdDelay;
	r.rttMs = s.msRTT;
	r.mbps = r.sending ? s.mbpsSendRate : s.mbpsRecvRate;
	r.packets = r.sending ? s.pktSentUniqueTotal : s.pktRecvUniqueTotal;
	received += s.pktRcvRetrans; // libsrt keeps no total of these
	belatedTotal += s.pktRcvBelated; // per second in libsrt too
	r.resent = r.sending ? s.pktRetransTotal : received;
	// Receiving: libsrt counts every gap in the order as lost, also the ones filled a moment later by the
	// packet itself (a network that reorders). Really lost = repeats that were needed: the repeats that came
	// minus the packets that came anyway after their repeat.
	r.lost = r.sending ? s.pktSndLossTotal : std::max<int64_t>(0, received - belatedTotal);
	r.tooLate = r.sending ? s.pktSndDropTotal : s.pktRcvDropTotal;
	reorderMax = std::max(reorderMax, s.pktReorderDistance);
	r.belated = belatedTotal;
	r.reorderDistance = reorderMax;
	r.reorderTolerance = s.pktReorderTolerance;
	r.seconds = int64_t((now - connectedAt) / 1000000000ULL);
	const Mark previous = marks.empty() ? Mark{now, r.lost, r.tooLate, r.packets} : marks.back();
	marks.push_back({now, r.lost, r.tooLate, r.packets});
	while (marks.size() > 1 && now - marks.front().at > 10500000000ULL)
		marks.erase(marks.begin());
	r.lostRecent = r.lost - marks.front().lost;
	r.tooLateRecent = r.tooLate - marks.front().late;
	r.packetsRecent = r.packets - marks.front().packets;
	{
		std::lock_guard<std::mutex> lock(registryMutex);
		r.label = report.label;
		r.history = std::move(report.history);
		const bool many = Report::manyLost(r.lost - previous.lost, r.packets - previous.packets);
		const uint8_t level = r.tooLate > previous.late ? 2 : many ? 1 : 0;
		r.history.push_back({float(r.mbps), level});
		if (r.history.size() > 120)
			r.history.erase(r.history.begin());
		report = r; // r is still logged below
	}
	// In the log only when something was lost, every 10 s at most: after the show, when it broke can be found.
	if (now >= nextLog) {
		nextLog = now + 10000000000ULL;
		std::string order; // receiving: how much the network reorders
		if (!r.sending)
			order = ", out of order up to " + std::to_string(r.reorderDistance) + " packets (waits " +
				std::to_string(r.reorderTolerance) + "), " + std::to_string(r.belated - loggedBelated) +
				" came after their repeat";
		if (r.lost > loggedLost || r.tooLate > loggedLate)
			blog(LOG_INFO,
			     "[obsMix SRT] '%s' last 10 s: %lld packets %s, %lld lost, %lld resent, %lld too late (broken picture); "
			     "round trip %.0f ms, latency %d ms, %.1f Mbps%s",
			     r.label.c_str(), (long long)(r.packets - loggedPackets), r.sending ? "sent" : "received",
			     (long long)(r.lost - loggedLost), (long long)(r.resent - loggedResent), (long long)(r.tooLate - loggedLate),
			     r.rttMs, r.latencyMs, r.mbps, order.c_str());
		loggedBelated = r.belated;
		loggedLost = r.lost;
		loggedLate = r.tooLate;
		loggedResent = r.resent;
		loggedPackets = r.packets;
	}
}

std::vector<SrtLink::Report> SrtLink::reports()
{
	std::vector<Report> out;
	std::lock_guard<std::mutex> lock(registryMutex);
	for (const SrtLink *l : registry)
		out.push_back(l->report);
	return out;
}

bool SrtLink::write(const uint8_t *data, int size)
{
	if (socket < 0)
		return false;
	measure();
	if (api().sendmsg(socket, reinterpret_cast<const char *>(data), size, -1, 1) >= 0)
		return true;
	return api().lastError(nullptr) == SRT_EASYNCSND; // full for a moment: this one is dropped, not the link
}

int SrtLink::read(uint8_t *buffer, int size)
{
	if (socket < 0)
		return -1;
	measure();
	const int n = api().recvmsg(socket, reinterpret_cast<char *>(buffer), size);
	if (n >= 0)
		return n;
	const int code = api().lastError(nullptr);
	if (code == SRT_EASYNCRCV || code == SRT_ETIMEOUT)
		return 0;
	return -1;
}

#else

bool SrtLink::available(std::string *why)
{
	if (why)
		*why = "not on this system";
	return false;
}
SrtLink::~SrtLink() = default;
void SrtLink::close() {}
bool SrtLink::open(const Options &, const std::function<bool()> &, int64_t, std::string *error)
{
	*error = "not on this system";
	return false;
}
std::vector<SrtLink::Report> SrtLink::reports()
{
	return {};
}
int SrtLink::read(uint8_t *, int)
{
	return -1;
}
bool SrtLink::write(const uint8_t *, int)
{
	return false;
}

#endif
