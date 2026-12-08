#pragma once

#include <QJsonObject>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <functional>
#include <vector>
#include <memory>

struct obs_source;
typedef struct obs_source obs_source_t;
class AudioTap;

// Video Call input (docs/25): a guest joins from a web page (our own, served by our call server,
// server/) and their camera and microphone come in over WebRTC, received natively - no browser
// inside obsMix. The guest gets a return feed (one of the 4 Outputs + a mix without their own
// voice) and the operator controls their microphone, camera, devices and quality.
// libdatachannel does the WebRTC part on its own threads; FFmpeg decodes H.264 / Opus on a worker
// thread per input; the video / audio threads only get finished frames. A call that drops never
// takes anything else down: the input just shows black until the guest is back.
//
// Settings (obs_data of the source):
//   call_server, call_room, call_key       the room on the call server
//   call_video_source  0 none, 1..4 Output (return video)       } read by the Engine
//   call_audio_source  AudioTap::Mix (return audio)              } (EngineCall.cpp)
//   call_return_quality CallReturnVideo quality index            }
//   call_p2p_only      no TURN relay ("Allow only direct peer to peer connections")
//   guest: call_mic, call_cam (on), call_mic_id, call_cam_id (device ids, "" = default),
//          call_height (360/540/720/1080), call_fps, call_guest_kbps (0 = auto),
//          call_agc, call_ns, call_ec (browser audio processing), call_locked (guest cannot
//          change anything), call_self_view (the guest's own picture shown on their page),
//          call_self_corner (where: 0 top left, 1 top right, 2 bottom left, 3 bottom right)
namespace VideoCall {

constexpr const char *SourceId = "obsmix_call";

void registerSource();

QString newRoomId();
QString newKey();
QString guestLink(const QString &server, const QString &room); // what the guest opens
QString guestLink(obs_source_t *source);

// For the UI and the checks (never block).
QString state(obs_source_t *source); // "Waiting for a guest", "Ana - connected", ...
bool guestConnected(obs_source_t *source);
quint64 videoFrames(obs_source_t *source);
quint64 audioFrames(obs_source_t *source);

struct Guest {
	QString name;
	bool connected = false;
	QJsonObject state;  // what the guest page reports: mic, cam, devices, size... ({} before)
	QString videoStats; // "1280x720 1958 kbps 30 fps"
	QString audioStats; // "48000 Hz 42 kbps"
	QStringList chat;   // "Name: text", oldest first
	QJsonObject report; // test page only: what it received (frames, levels)
};
Guest guest(obs_source_t *source);

// The connection with the guest, measured every second (Call Manager).
struct Health {
	enum Level { None, Good, Fair, Bad };
	struct Second {
		int receivedKbps = 0, sentKbps = 0, fps = 0;
		Level level = None;
	};
	Level level = None;
	int width = 0, height = 0, fps = 0;
	int videoKbps = 0, audioKbps = 0; // from the guest
	int sentKbps = 0;                 // the return (picture and sound)
	int roundTripMs = -1;             // -1: not known yet
	double missedPercent = 0;         // the guest's packets that did not come in their turn
	double lostPercent = 0;           // ... and did not come when asked for again either
	double returnLossPercent = -1;    // what the guest loses of the return (-1: not known)
	int queueMs = 0;                  // packets piling up on the way
	int allowedKbps = 0;              // what the guest may send now
	QString route;                    // "Direct" / "Via server"
	std::vector<Second> history;      // oldest first, the last 2 min
};
Health health(obs_source_t *source);
// Messages the guest has sent so far (only counts up) and the last one, "Name: text" (cheap: for a timer).
int guestMessages(obs_source_t *source, QString *last = nullptr);
// What the guest changed on their own page since the last call (keys of the config: mic, cam,
// micId, camId, selfView, selfCorner). The Engine writes them into the settings, so they stay
// until the operator or the guest changes them again.
QJsonObject takeGuestChanges(obs_source_t *source);
// Input > Reset: connects to the guest again (a fresh connection, picture and sound); the guest stays.
void reconnect(obs_source_t *source);
// The guest's picture stopped while the sound goes on (and nothing reconnected it): the operator is told.
bool pictureStopped(obs_source_t *source);
// A stopped picture comes back by itself without a new connection: the decoder opened again, then
// the guest page restarts sending its picture (counted here; peerStarts = connections made).
struct Recovery {
	quint64 decoderReopens = 0, senderRestarts = 0, peerStarts = 0;
};
Recovery recovery(obs_source_t *source);
// --selftest: the guest's picture is thrown away until the guest page is asked to restart it.
void testBreakPicture(obs_source_t *source);
// --selftest: an empty picture, as a lost packet leaves; the next ones must go on.
void testEmptyPicture(obs_source_t *source);
// --selftest: an unsteady network on what arrives from the guest (jitter in ms, 0 = off).
void testNetwork(obs_source_t *source, int jitterMs);
// --selftest: this many % of the guest's video packets never arrive (0 = off), and what became of them.
void testLoss(obs_source_t *source, int percent);
struct Link {
	quint64 missed = 0, recovered = 0, lost = 0;
};
Link link(obs_source_t *source);
// Lip sync: pictures shown with the sound of their instant, those that came after it, silence put
// in so the sound waits for the picture, and the delay the pictures need (against the sound).
struct Sync {
	quint64 picturesSynced = 0, picturesLate = 0, soundLengthened = 0, soundLate = 0;
	int pictureNeedMs = 0;
};
Sync sync(obs_source_t *source);

// Return feed (Engine, EngineCall.cpp). The sink can be called from any thread, also after the
// input is gone (then it does nothing).
using VideoSink = std::function<void(const uint8_t *data, size_t size, double seconds, bool keyframe)>;
VideoSink videoSink(obs_source_t *source);
void setReturnAudio(obs_source_t *source, std::shared_ptr<AudioTap> tap); // nullptr: none

void setTally(obs_source_t *source, bool program, bool preview);
void sendChat(obs_source_t *source, const QString &text);
void disconnect(obs_source_t *source); // "Disconnect": the guest is told and dropped

} // namespace VideoCall
