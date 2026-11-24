#pragma once

#include <cstdint>
#include <functional>
#include <string>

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
		int latencyMs = 200;
		std::string passphrase; // empty = not encrypted
		int keyLength = 32;     // bytes
		std::string streamId;
	};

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
	int socket = -1;   // SRTSOCKET
	int listener = -1; // listener mode: the listening socket
};
