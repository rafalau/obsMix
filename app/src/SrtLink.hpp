#pragma once

#include <algorithm>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

// Where obsMix's own SRT connection is used (SRT inputs and the SRT output); elsewhere FFmpeg's SRT.
#if defined(__linux__) || defined(_WIN32)
#define OBSMIX_OWN_SRT 1
#endif

// One SRT connection for an input (docs/20), straight on libsrt, without FFmpeg's SRT protocol: in one
// program, FFmpeg's SRT lets a connection that fails (a caller with nobody listening) take the other SRT
// inputs down with it ("no sockets to check, this would deadlock" on their epoll; reproduced outside
// obsMix with FFmpeg 7.1 + libsrt 1.5.4, 2026-11-24). Plain sockets, no epoll: connecting polls the
// socket's state, reading waits with a receive timeout, so `stop` is seen within ~100 ms.
//
// libsrt is the one FFmpeg already loaded (looked up at run time, never a second copy). Receive thread only.
class SrtLink {
public:
	enum class Mode { Caller, Listener, Rendezvous };
	struct Options {
		Mode mode = Mode::Caller;
		std::string host; // caller / rendezvous: the other side
		int port = 9001;
		int localPort = 0;  // rendezvous: the port on this side (0 = port)
		int latencyMs = 200;
		std::string passphrase; // empty = not encrypted
		int keyLength = 32;     // bytes
		std::string streamId;
		std::string label;        // in the log and the network report ("Output 1", the input's name)
		bool sending = false;     // the SRT output (else an input)
	};

	// What the connection is doing, read by the link's own thread once a second (libsrt's statistics).
	struct Report {
		std::string label;
		bool sending = false;
		int latencyMs = 0;   // agreed with the other side
		double rttMs = 0;    // round trip
		double mbps = 0;     // last second
		int64_t packets = 0; // sent / received, no repeats
		int64_t lost = 0;    // packets missing on the way (sender: reported by the receiver)
		int64_t resent = 0;  // sent again (sender) / arrived again (receiver)
		int64_t tooLate = 0; // never made it in time: a broken picture
		int64_t lostRecent = 0, tooLateRecent = 0, packetsRecent = 0; // the last 10 s
		// Unsteady: more than 0.5 % had to be sent again (a few repaired packets are normal on the internet).
		static bool manyLost(int64_t lost, int64_t packets) { return lost * 200 > std::max<int64_t>(packets, 1); }
		// Receiving: packets that came out of order (a later one first). Most "lost" packets on a network that
		// reorders are only late; the receiver waits up to `reorderTolerance` packets before asking again.
		int reorderDistance = 0;  // the largest disorder seen (packets)
		int reorderTolerance = 0; // how far the receiver waits now (grows by itself up to MaxReorderWait)
		int64_t belated = 0;      // arrived after being asked for again (the repeat was not needed)
		int64_t seconds = 0; // connected for
		// One a second, the last 2 minutes: Mbps and how that second went (0 fine, 1 packets lost and resent,
		// 2 some too late), for the graph of the connection window (SrtStatsWindow).
		struct Second {
			float mbps;
			uint8_t level;
		};
		std::vector<Second> history;
	};
	static std::vector<Report> reports(); // every connection open now (any thread)
	// Receiving: how many packets a gap may wait for a reordered packet before it is reported lost
	// (SRTO_LOSSMAXTTL; libsrt raises its tolerance only when it sees reordering, up to this): a quarter of
	// the latency in packets at ~1 packet/ms (10 Mbps), so a real loss is still asked for in good time.
	static int maxReorderWait(int latencyMs) { return std::clamp(latencyMs / 4, 16, 256); }

	static bool available(std::string *why = nullptr);

	SrtLink() = default;
	~SrtLink();
	SrtLink(const SrtLink &) = delete;
	SrtLink &operator=(const SrtLink &) = delete;

	// Connects (a listener waits for its caller); false on failure, `cancelled` or the timeout (0 = none).
	bool open(const Options &options, const std::function<bool()> &cancelled, int64_t timeoutNs, std::string *error);
	// One message (an MPEG-TS packet group, up to 1456 bytes); 0 = nothing within ~100 ms, < 0 = broken.
	int read(uint8_t *buffer, int size);
	// Sends one message (up to 1316 bytes of MPEG-TS); false = the connection broke.
	bool write(const uint8_t *data, int size);
	void close();

private:
	void measure(); // the link's own thread: at most once a second

	int socket = -1;   // SRTSOCKET
	int listener = -1; // listener mode: the listening socket
	Report report;     // guarded by the registry's mutex (SrtLink.cpp)
	bool listed = false;
	uint64_t nextMeasure = 0, nextLog = 0, connectedAt = 0;
	int64_t received = 0; // resent packets that arrived
	int64_t loggedLost = 0, loggedLate = 0, loggedResent = 0, loggedPackets = 0, loggedBelated = 0;
	int64_t belatedTotal = 0; // packets that came after being asked for again
	int reorderMax = 0;       // the largest disorder seen
	struct Mark { uint64_t at; int64_t lost, late, packets; };
	std::vector<Mark> marks; // one a second, for the last 10 s
};
