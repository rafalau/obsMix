#pragma once

#include <obs.h>

#include <QString>

#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

class RtspServer;

// One output served over RTSP (Settings > Outputs > RTSP; docs/34): its own H.264 encoder (NVENC on
// the GPU when there is one: low latency, no B-frames, a keyframe every second) and AAC, sent to the
// RtspServer as rtsp://<computer>:<port>/outputN. Encoders are made and started on a thread of its
// own (the GPU encoder takes a moment), never on the interface's.
class RtspOutput {
public:
	RtspOutput(int outputNumber, std::shared_ptr<RtspServer> server, video_t *video, int videoKbps, int audioKbps,
		   bool hardware);
	~RtspOutput(); // stops and waits (a moment)

	QString path() const { return streamPath; }
	QString url() const;
	int receivers() const;
	bool running() const { return started.load(); }
	int droppedFrames() const { return dropped.load(); }

	static constexpr const char *OutputId = "obsmix_rtsp_output";
	static void registerOutput();

private:
	void run();

	QString streamPath;
	std::shared_ptr<RtspServer> server;
	video_t *video;
	int videoKbps, audioKbps;
	bool hardware;
	std::thread thread;
	std::mutex mutex;
	std::condition_variable wake;
	bool quit = false;
	std::atomic<bool> started{false};
	std::atomic<int> dropped{0};
};
