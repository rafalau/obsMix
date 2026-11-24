#pragma once

#include <QString>

#include <array>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

struct video_data;
struct audio_data;
struct video_output;
typedef struct video_output video_t;
struct obs_output;
typedef struct obs_output obs_output_t;

// An output and the Master audio sent as an NDI or OMT source (Settings > Outputs > NDI / OMT;
// docs/20, docs/22). A raw libobs output hands every frame (NV12, as the video runs: no conversion)
// and every block of the Master mix to callbacks that only copy them into buffers made in advance;
// a thread of its own gives them to NDI / OMT, which compress and send them. A slow network drops
// video frames here, never on the video or audio threads.
class NetSender {
public:
	enum class Protocol { Ndi, Omt };
	static void registerType(); // the libobs output type, once at startup
	// name: e.g. "obsMix - Output 1"; video: what it sends (obs_get_video() or a view's video).
	NetSender(Protocol protocol, const QString &name, video_t *video);
	~NetSender();

	bool ok() const { return send != nullptr && output != nullptr; }
	int connections() const; // receivers watching

	// libobs' callbacks (from the output type)
	static void onVideo(void *param, struct video_data *frame);
	static void onAudio(void *param, size_t mix, struct audio_data *data);
	obs_output_t *output = nullptr;

private:
	void run();
	const char *tag() const { return protocol == Protocol::Omt ? "OMT" : "NDI"; }

	Protocol protocol = Protocol::Ndi;
	void *send = nullptr; // NDIlib_send_instance_t / omt_send_t
	uint32_t width = 0, height = 0, fpsNum = 30000, fpsDen = 1001;
	uint32_t channels = 2, sampleRate = 48000;

	std::mutex mutex;
	std::condition_variable wake;
	bool quit = false;
	// Video: the newest frame waits in `pending`; the thread swaps it with `sending`.
	std::vector<uint8_t> pending, sending;
	bool hasPending = false;
	int64_t pendingTime = 0;
	// Audio: a ring of blocks made in advance (no allocation on the audio thread).
	static constexpr int AudioSlots = 64, SlotFrames = 4096;
	struct AudioBlock {
		std::vector<float> samples; // planar: channel 0, then channel 1...
		uint32_t frames = 0;
		int64_t time = 0;
	};
	std::array<AudioBlock, AudioSlots> audio;
	int audioHead = 0, audioCount = 0;
	std::thread thread;
	uint64_t framesIn = 0, framesSent = 0, blocksSent = 0, blocksDropped = 0; // logged at the end
};
