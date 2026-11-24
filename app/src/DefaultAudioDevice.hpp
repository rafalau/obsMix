#pragma once

#include <functional>
#include <memory>

// Tells when the system's default playback device changes (Windows: IMMNotificationClient), so the
// outputs set to "default" can move to the new device without restarting. The callback runs on a
// system thread: post it on. Elsewhere (Linux, macOS) nothing is reported yet.
class DefaultAudioDevice {
public:
	explicit DefaultAudioDevice(std::function<void()> changed);
	~DefaultAudioDevice();
	DefaultAudioDevice(const DefaultAudioDevice &) = delete;
	DefaultAudioDevice &operator=(const DefaultAudioDevice &) = delete;

	// For a worker thread that opens audio devices (Windows: COM on that thread).
	struct ThreadScope {
		ThreadScope();
		~ThreadScope();
		bool com = false;
	};

private:
	struct Impl;
	std::unique_ptr<Impl> impl;
};
