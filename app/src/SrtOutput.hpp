#pragma once

#include "Engine.hpp"

#include <QString>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>

// The Output sent over SRT (Settings > Outputs > gear > SRT Settings; docs/20): H.264 + AAC in
// MPEG-TS through our own SRT output (SrtSender), managed from a thread of its own so that starting,
// connecting and stopping never block the interface or the video. While enabled it keeps itself up: when the other side goes
// away, a listener listens again and a caller calls again.
class SrtOutput {
public:
	explicit SrtOutput(QString name); // in the log and the network report: "Output 1", "Link Output 1 Bus A"
	~SrtOutput(); // stops and waits for the thread (at most a few seconds)

	// Thread-safe. A new configuration restarts the connection.
	// video: what it encodes (the Program, or the view of the output); nullptr = the Program.
	void configure(bool enabled, const SrtSettings &settings, video_t *video = nullptr);
	// Stops and drops the output and its encoders, and waits for that (before the video format
	// changes: they are bound to the old video). configure() brings it back.
	void suspend();

	Engine::SrtState state() const { return Engine::SrtState(stateValue.load()); }
	QString statusText() const;
	int droppedFrames() const { return dropped.load(); }

private:
	void run();
	static void onStop(void *data, struct calldata *params);

	QString name;
	std::thread thread;
	mutable std::mutex mutex;
	std::condition_variable wake;
	bool quit = false;
	bool enabled = false;
	bool suspended = false;
	SrtSettings wanted;
	video_t *wantedVideo = nullptr;
	uint64_t generation = 1; // bumped by every change; the thread compares
	uint64_t applied = 0;    // generation the thread runs (guarded by mutex for suspend)
	std::condition_variable appliedChanged;
	QString status;          // guarded by mutex

	std::atomic<int> stateValue{int(Engine::SrtState::Off)};
	std::atomic<bool> stopped{true}; // the output is not running (never started, or stopped / failed)
	std::atomic<int> lastCode{0};
	std::atomic<int> dropped{0};
};
