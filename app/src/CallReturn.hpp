#pragma once

#include <QString>

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>

struct video_output;
typedef struct video_output video_t;
struct obs_output;
typedef struct obs_output obs_output_t;
struct obs_encoder;
typedef struct obs_encoder obs_encoder_t;
struct encoder_packet;

// The return video of Video Call guests (docs/25): one of the 4 Outputs encoded once in H.264 at
// one of the return qualities, shared by every guest who gets it. A libobs encoder (NVENC on
// the GPU where there is one, else x264) feeds an encoded-packet output whose callback hands each
// packet to the guests' calls (which only queue it for libdatachannel): nothing here runs on the
// video, audio or UI threads.
class CallReturnVideo {
public:
	// "Return Video Bandwidth (To Guest)".
	struct Quality {
		const char *name;
		int height;
		int kbps;
	};
	static constexpr int QualityCount = 6;
	static const Quality qualities[QualityCount];
	static constexpr int DefaultQuality = 3; // "Default 720p 1200 Kbps"

	using Sink = std::function<void(const uint8_t *data, size_t size, double seconds, bool keyframe)>;

	static void registerType();
	CallReturnVideo(video_t *video, int quality, const QString &name);
	~CallReturnVideo();
	bool ok() const { return output != nullptr; }

	int subscribe(Sink sink);
	void unsubscribe(int id);
	bool empty() const;

	void onPacket(encoder_packet *packet); // libobs' encoder thread
	obs_output_t *output = nullptr;

private:
	obs_encoder_t *encoder = nullptr;
	mutable std::mutex mutex;
	std::map<int, Sink> sinks;
	int nextId = 1;
};
