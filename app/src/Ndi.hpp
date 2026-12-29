#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

struct obs_source;
typedef struct obs_source obs_source_t;

// NDI input ("NDI / Desktop Capture"). Uses the NDI runtime installed on the machine (NDI
// Tools / NDI Runtime), loaded when first needed, so obsMix runs without it. Each NDI input
// receives on its own thread (never on the video/audio/UI threads) through NDI's frame-sync,
// pulled once per Output frame (the delay never grows when the camera's clock differs from ours or
// the network stalls), video + audio, and sends tally (red = on air, green = preview) and PTZ back
// to the camera.
namespace Ndi {

constexpr const char *SourceId = "obsmix_ndi";

// Loads the runtime (once). On failure, *error says why and where to get it.
bool available(QString *error = nullptr);
QString runtimeVersion();
QString downloadUrl();

void registerSource();
// At exit, after every NDI input / output is gone: stops discovery and closes the runtime, so no
// NDI network or decoder work is left running while the process ends.
void shutdown();
// Starts looking for NDI sources on the network (in the background). Cheap to call again.
void startDiscovery();
// Cameras on another subnet (or that block discovery) are found by IP: "192.168.1.50,10.0.0.7".
// Restarts discovery; saved by the caller.
void setExtraIps(const QString &ips);
QString extraIps();
// NDI sources seen so far ("MACHINE (Source name)"); never blocks.
QStringList sources();
// The network address of a source seen on the network ("192.168.1.4"), empty if unknown. Lets the
// PTZ page fill in a camera's IP.
QString hostOf(const QString &sourceName);

// Thumbnails of NDI sources (Add Input): one still picture per source, taken from NDI's
// preview stream (lowest bandwidth, made for this) on a thread of its own; the receiver closes as
// soon as the picture arrives. Pictures are handed to onPicture on that thread. Stops when destroyed.
class Previews {
public:
	explicit Previews(std::function<void(const QString &source, const QImage &picture)> onPicture);
	~Previews();
	void setSources(const QStringList &sources);

private:
	struct State;
	std::unique_ptr<State> state;
};

// Input > Reset: the receiver closes and connects again (on its own thread).
void reconnect(obs_source_t *source);
// Tally for the sender (cameras show it): program = on air, preview = in Preview.
void setTally(obs_source_t *source, bool program, bool preview);
// Frames received so far by an NDI input (self-test / diagnostics).
quint64 videoFrames(obs_source_t *source);
quint64 audioFrames(obs_source_t *source);

// Self-test only: sends a test pattern + tone as an NDI source named `name` until stopped; with
// jitterMs, each frame leaves up to that late (uneven arrival, like a busy sender or network);
// with audioTimecodeJitterMs, each audio packet's timecode is off by up to that much either way
// (like a sender whose audio timecodes jump about: the user's CAMERA 1, 2026-11-17).
bool startTestSender(const QString &name, int jitterMs = 0, int audioTimecodeJitterMs = 0);
// Self-test: a camera whose clock runs clockPpm fast against this machine's (it sends 29.97 fps by its
// own clock, timecodes evenly spaced), and a network that holds everything for stallMs every
// stallEveryMs and then delivers it at once (a TCP retransmit, a busy switch).
struct TestSenderOptions {
	int jitterMs = 0;
	int audioTimecodeJitterMs = 0;
	int clockPpm = 0;
	int stallEveryMs = 0;
	int stallMs = 0;
};
bool startTestSender(const QString &name, const TestSenderOptions &options);
void stopTestSender();
// Self-test: follows the test pattern's moving bar in every frame leaving the Output (the test
// source must be on air, full screen) and counts frames shown twice and frames skipped.
struct OutputSmoothness {
	quint64 frames = 0, repeats = 0, skips = 0, unreadable = 0;
	double latencyMs = -1, maxLatencyMs = 0; // from the test sender sending a frame to it leaving the Output
	int longestHold = 0;                      // most Output frames in a row showing the same picture
	double firstLatencyMs = -1, lastLatencyMs = -1; // average over the first and the last 3 s
};
void startOutputWatch();
OutputSmoothness stopOutputWatch();

} // namespace Ndi
