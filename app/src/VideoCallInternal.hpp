#pragma once

// Video Call internals (VideoCall.cpp, VideoCallMedia.cpp). See VideoCall.hpp and docs/25.
//
// Threads, per input:
// - control thread (a QThread with its own event loop): all the call logic - the link to the call
//   server (Server-Sent Events in, POSTs out), guests joining and leaving, offer / answer /
//   candidates, the control channel with the guest page, keyframe requests. Connections are
//   created and closed only here.
// - libdatachannel's threads run the WebRTC connection; its callbacks only queue: events to the
//   control thread, encoded media to the decode thread.
// - decode thread: the guest's H.264 and Opus through FFmpeg, then obs_source_output_video/_audio.
// - return audio thread: the guest's return mix (an AudioTap) to Opus, sent to the guest.
// - the return video arrives already encoded (CallReturnVideo, libobs' encoder thread) and is
//   only handed to libdatachannel.

#include "AudioTap.hpp"
#include "VideoCall.hpp"
#include "VideoCallRtp.hpp"

#include <obs.h>

#include <rtc/rtc.hpp>

#include <QJsonArray>
#include <QJsonObject>
#include <QUrl>

#include <array>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QObject;
class QThread;
class QTimer;

namespace VideoCallImpl {

constexpr int VideoPayloadType = 96;        // guest -> obsMix
constexpr int AudioPayloadType = 111;
constexpr int ReturnVideoPayloadType = 102; // obsMix -> guest
constexpr int ReturnAudioPayloadType = 112;
constexpr size_t MaxQueuedPackets = 300;            // a stuck decoder never grows memory without end
constexpr uint64_t ReconnectDelayNs = 2000000000;   // server lost: try again after 2 s
constexpr uint64_t ServerSilenceNs = 45000000000;   // the server sends a keep-alive every 15 s
constexpr int GuestMaxKbps = 4000;
constexpr double ReturnPacingBitsPerSecond = 12e6; // 3x the highest return bitrate: smooth, still quick               // the guest page's own cap ("auto": up to 4 Mbps)
constexpr uint64_t StallKeyframeNs = 2000000000;   // picture stopped, sound going: ask a keyframe after 2 s
constexpr uint64_t StallDecoderResetNs = 3000000000; // ... open the decoder again after 3 s (the guest sees nothing)
constexpr uint64_t StallSenderRestartNs = 5000000000; // ... then the guest page restarts its picture (every 15 s)
constexpr uint64_t SenderRestartIntervalNs = 15000000000;
constexpr uint64_t StallReconnectNs = 6000000000;  // ... and connect to the guest again after 6 s
constexpr uint64_t KeyframeIntervalNs = 500000000;  // ask for a keyframe at most every 0.5 s
constexpr int64_t ReanchorNs = 2000000000;          // sender clock this far from arrival: start over
constexpr int64_t JitterMarginNs = 30000000;        // shown 30 ms after the fastest packet's delay
constexpr int64_t MaxPictureHoldNs = 600000000;     // a picture waits at most 600 ms for its sound (then shown late)
constexpr int64_t MaxSoundFollowNs = 300000000;     // the sound waits at most 300 ms for the pictures (a talk needs it quick)
constexpr int64_t PictureMarginNs = 15000000;       // the sound waits 15 ms more than the pictures needed
constexpr uint64_t SoundGoneNs = 1000000000;        // no sound for 1 s: the picture goes on its own clock
constexpr size_t MaxHeldPictures = 60;              // decoded pictures waiting for their time
constexpr uint64_t RtpLogIntervalNs = 300000000000; // the guest's video network figures to the log every 5 min
constexpr uint64_t ConnectTimeoutNs = 12000000000;  // a connection not up by then is tried again

uint64_t now();

struct Packet {
	bool video = false;
	rtc::binary data;
	uint32_t rtp = 0;
	uint64_t arrival = 0; // decoded from then on (later than now only with --selftest's network model)
};

// RTP time -> obsMix time (ns): the sender's own timing (smooth, whatever the network does), placed
// at the delay of the fastest packet so far plus a small margin for the network's jitter - as early
// as the stream can be shown without stopping. That delay follows a path that got slower by 1 ms a
// second and comes down (5 ms a packet at most) when packets get faster: no jumps of the timestamps,
// which libobs answered with dropped, late or frozen pictures. A long gap / a new sender clock
// starts over.
// The picture's own timing, used until the sound and the sender reports are there (then the
// picture follows the sound: AudioTimeline::playout, StreamMap).
struct Clock {
	explicit Clock(uint32_t rate_) : rate(rate_) {}
	uint32_t rate;
	bool set = false;
	uint32_t last = 0;
	int64_t ticks = 0;
	int64_t base = 0;       // arrival of the first packet (ns)
	int64_t offset = 0;     // delay of the fastest packet (ns, against `base`)
	int64_t lastArrival = 0;
	uint64_t map(uint32_t rtp, uint64_t arrival);
	void reset() { set = false; }
};

// What arrives on the guest's video track before it is put together into pictures (counted for
// the log when the picture stops). Padding (RTP P bit) is taken off here: a browser sends padding
// packets on the video's own stream to probe the network when its picture needs fewer bits than it
// may send (a still, flat picture - a green screen), and those bytes must never reach H.264.
struct RtpCounts {
	std::atomic<quint64> packets{0}, padded{0}, paddingOnly{0}, otherType{0}, lost{0}, broken{0};
};

class RtpGuard : public rtc::MediaHandler {
public:
	RtpGuard(std::shared_ptr<RtpCounts> counts, int payloadType) : counts(std::move(counts)), payloadType(payloadType) {}
	void incoming(rtc::message_vector &messages, const rtc::message_callback &send) override;

private:
	std::shared_ptr<RtpCounts> counts;
	int payloadType;
	bool haveSeq = false;
	uint16_t nextSeq = 0;
};

// The guest's sound on obsMix's clock as one unbroken run of samples: libobs never sees a jump (a
// jump of the stamps, forward or back, is a click) and never a stamp in the past (that grows the
// audio buffering of all of obsMix for good). The delay sits at what the network needed lately
// (95 % of the packets of the last 5 s) plus a margin:
// - a packet later than that: the sound starts again a little ahead (the gap is silent by itself: nothing is
//   sent for a time already gone);
// - more delay than needed (after a burst): taken back only from quiet blocks (shortened);
// - a lost packet: silence of its length (the rest stays in place).
// Measured with a model of libobs' placing (2026-12-03): half the clicks of following each late
// packet at moderate jitter, a fifth at heavy jitter, about the same delay.
struct AudioTimeline {
	static constexpr uint32_t Rate = 48000;
	static constexpr size_t History = 250; // 5 s of 20 ms packets
	struct Place {
		uint64_t timestamp = 0; // of the first sample (after the silence)
		uint32_t silence = 0;   // samples of silence before the block
		uint32_t keep = 0;      // samples of the block to use (from its start)
	};
	// false: an old or repeated packet, dropped.
	bool place(uint32_t rtp, uint64_t arrival, uint32_t samples, bool quiet, Place &out);
	void reset() { set = false; }
	// When the sample at `rtp` (sent or still to come) is played, and its sender time on this
	// timeline (`media`): the picture of the same instant is shown then (lip sync).
	bool playout(uint32_t rtp, int64_t &media, int64_t &at) const;
	// The delay the pictures need (against `media`, 0 = none): the sound takes it on in quiet
	// blocks (a little silence put in) and is not shortened below it.
	int64_t follow = 0;
	quint64 inserts = 0, trims = 0, grows = 0, lostSamples = 0;

private:
	bool set = false;
	uint32_t nextRtp = 0;  // RTP time of the next sample expected
	int64_t base = 0;      // obsMix time of RTP `rtpBase`
	uint32_t rtpBase = 0;
	int64_t next = 0;      // obsMix time of the next sample out
	std::array<int64_t, History> delays{};
	size_t count = 0, at = 0, sinceTarget = 0;
	int64_t target = 0;    // delay wanted (ns)
	int64_t mediaTime(uint32_t rtp) const { return base + int64_t(int32_t(rtp - rtpBase)) * 1000000000LL / Rate; }
};

// The guest's video RTP time -> audio RTP time of the same instant, from the two streams' sender
// reports. Changed only when the reports move it by more than 20 ms (each change moves the picture).
struct StreamMap {
	bool set = false;
	uint32_t audio = 0, video = 0; // a pair taken at the same instant on the guest's clock
	void update(uint64_t audioNtp, uint32_t audioRtp, uint64_t videoNtp, uint32_t videoRtp);
	uint32_t audioRtp(uint32_t videoRtp) const
	{
		return audio + uint32_t(int64_t(int32_t(videoRtp - video)) * 48000 / 90000);
	}
};

// How much delay the pictures need, against the sound's timeline: 95 % of the last 5 s.
struct PictureNeed {
	static constexpr size_t History = 150;
	void add(int64_t delay);
	void reset() { count = at = since = 0; value = needed = 0; }
	int64_t value = 0;  // what the sound takes on (MaxSoundFollowNs at most)
	int64_t needed = 0; // what it would take

private:
	std::array<int64_t, History> delays{};
	size_t count = 0, at = 0, since = 0;
};

struct Call : std::enable_shared_from_this<Call> {
	~Call();

	obs_source_t *source = nullptr;

	// Settings (from the UI thread) and what the UI reads - guarded by mutex.
	std::mutex mutex;
	std::string server, room, key;
	std::string access; // the server's access key (its ACCESS_KEY): sent as X-Access-Key
	bool settingsChanged = false;
	bool p2pOnly = false;
	bool autoReconnect = false; // picture stopped, sound going: connect again by itself (off: only tell the operator)
	QJsonObject guestConfig; // what the guest page is told (mic, cam, devices, quality...)
	std::string stateText = "Not connected";
	std::string guestNameShown;
	QJsonObject guestState, guestReport;
	QJsonObject guestChanges; // what the guest changed on their page (mic, cam...), for the settings
	QJsonObject guestPending; // the same, until the settings have it (callUpdate)
	QStringList chat;
	int guestMessages = 0; // messages from the guest so far (the main window tells the operator)
	QString lastGuestMessage;
	std::string videoStats, audioStats;
	std::atomic<bool> guestConnected{false};

	// Control thread: everything below is used there only.
	QThread *thread = nullptr;
	QObject *context = nullptr; // lives in `thread`; the target of post()
	QNetworkAccessManager *net = nullptr;
	QTimer *tick = nullptr;
	QNetworkReply *events = nullptr; // the server's message stream
	QByteArray eventBuffer;
	bool hosting = false;
	uint64_t lastServerData = 0;
	uint64_t reconnectAt = 0;
	QJsonArray outbox; // messages to send, in order
	bool sending = false;
	std::shared_ptr<rtc::PeerConnection> pc;
	std::shared_ptr<rtc::Track> videoTrack, audioTrack;
	std::shared_ptr<rtc::DataChannel> control;
	std::string guestId, guestName;
	std::deque<std::pair<std::string, std::string>> waiting; // guests in the room, not on this input
	uint64_t lastKeyframeAsk = 0;
	uint64_t retryPeerAt = 0;
	uint64_t connectDeadline = 0; // not connected by then: offer again (0 = connected / none)
	bool haveAnswer = false;
	std::vector<std::pair<std::string, std::string>> earlyCandidates; // before the answer: kept for after it
	uint64_t lastStats = 0;
	uint64_t videoStalledSince = 0;
	uint64_t lastRtpLog = 0;
	std::atomic<bool> stallReported{false}; // "picture stopped" shown (automatic reconnection off) // sound arriving but no picture since then (0 = picture fine)
	std::array<quint64, 4> lastCounts{}; // video / audio bytes, video / audio frames at lastStats
	std::vector<rtc::IceServer> iceServers; // from the call server ('hosting'): STUN and TURN
	int tally = 0;                          // 1 program, 2 preview (sent to the guest page)

	// Return tracks: used by the control thread and by the senders (encoder / return audio
	// threads) - guarded by returnMutex.
	std::mutex returnMutex;
	std::shared_ptr<rtc::Track> returnVideo, returnAudio;
	bool returnVideoNeedsKeyframe = true;
	std::shared_ptr<AudioTap> returnTap;

	// Decode thread
	std::thread decoder;
	std::mutex packetMutex;
	std::condition_variable packetWake;
	std::deque<Packet> packets;
	std::atomic<bool> stop{false};
	std::atomic<bool> resetDecoders{false};
	std::atomic<bool> clearPicture{false}; // with resetDecoders: the guest left, the input goes black
	std::atomic<bool> resetVideoDecoder{false}; // the picture's decoder only (picture stuck)
	// Lip sync: the guest's RTCP sender reports (which sender clock time each stream's RTP time is),
	// [0] audio, [1] video. Written by the network threads, read by the decode thread.
	struct SenderReport {
		bool set = false;
		uint64_t ntp = 0; // NTP 32.32
		uint32_t rtp = 0;
	};
	std::mutex reportMutex;
	SenderReport reports[2];
	void onSenderReport(bool video, uint64_t ntp, uint32_t rtp);
	std::atomic<bool> wantKeyframe{true};
	std::atomic<quint64> videoFrames{0}, audioFrames{0};
	// Picture-stall diagnostics (logged while it is stopped): packets in, decoder errors, keyframe requests.
	std::atomic<quint64> videoPackets{0}, decodeErrors{0}, keyframeAsks{0}, keyframeAsksSent{0};
	std::shared_ptr<RtpCounts> videoRtp = std::make_shared<RtpCounts>();
	// The connection (VideoCallRtp, VideoCallStats.cpp).
	std::shared_ptr<LinkCounts> link = std::make_shared<LinkCounts>();
	std::shared_ptr<ReturnReport> returnReport = std::make_shared<ReturnReport>();
	std::shared_ptr<std::atomic<int>> testLossPercent = std::make_shared<std::atomic<int>>(0);
	std::atomic<quint64> sentBytes{0};
	RateControl rate;       // control thread
	QueueDelay queue;       // control thread
	std::array<uint64_t, 4> lastLink{}; // expected, missed, lost, sent bytes a second ago (control thread)
	int badSecondsLogged = 0;           // control thread
	VideoCall::Health health;           // guarded by mutex
	void updateHealth(int videoKbps, int audioKbps, int fps, double seconds, bool camOn);
	std::atomic<quint64> emptyPictures{0}; // pictures left with nothing by a lost packet (not decoded)
	std::atomic<quint64> decoderResets{0};
	std::atomic<quint64> audioInserts{0}, audioTrims{0}, audioLostSamples{0}; // AudioTimeline (decode thread)
	std::atomic<quint64> audioGrows{0};       // silence put in for the picture (lip sync)
	std::atomic<quint64> picturesSynced{0}, picturesLate{0}; // shown with their sound / after it
	std::atomic<int> pictureNeedMs{0};
	// --selftest: an unsteady network (jitter in ms, holds now and then) on what arrives (0 = off).
	std::atomic<int> testJitterMs{0};
	uint64_t testLast[2] = {}, testHoldEnd = 0, testNextHold = 0; // guarded by packetMutex
	uint32_t testRandom = 1;
	bool decoderResetThisStall = false; // control thread
	uint64_t lastSenderRestart = 0;     // control thread: last "restartVideo" sent to the guest page
	std::atomic<quint64> senderRestarts{0}, peerStarts{0};
	std::atomic<quint64> testBrokenUntilRestart{0}; // --selftest: picture thrown away until this many restarts
	std::atomic<int> errorLogBudget{0};  // decode errors still to be written out in detail (log)
	std::atomic<quint64> videoBytes{0}, audioBytes{0};
	std::atomic<int> videoWidth{0}, videoHeight{0};

	// Return audio thread
	std::thread returnAudioThread;

	// Runs `f` on the control thread (from any thread; dropped once the input is gone).
	void post(std::function<void(Call *)> f);
	void setState(const std::string &text);
	void push(Packet packet);
	void testNetwork(Packet &packet, int jitter); // (packetMutex held)

	// Control thread (VideoCall.cpp)
	void start();
	void shutdown();
	void onTick();
	void connectServer();
	void disconnectServer();
	void onServerData();
	void onServerLost(const char *why = nullptr); // why: shown instead of "unreachable"
	void handleMessage(const QJsonObject &m);
	void send(const QJsonObject &m);
	void flush();
	QUrl endpoint(const char *path) const;
	void startPeer();
	void dropPeer(bool takeNext);
	void onPeerState(const std::string &guest, rtc::PeerConnection::State state);
	void onControl(const std::string &text);
	void sendControl(const QJsonObject &m);
	void sendConfig();
	void updateStats();

	// Media (VideoCallMedia.cpp)
	void decodeLoop();
	void returnAudioLoop();
	void sendReturnVideo(const uint8_t *data, size_t size, double seconds, bool keyframe);
};

Call *callOf(obs_source_t *source);

} // namespace VideoCallImpl
