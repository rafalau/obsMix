#pragma once

#include <QString>
#include <QStringList>

struct obs_source;
typedef struct obs_source obs_source_t;

// Open Media Transport (OMT, https://www.openmediatransport.org, MIT; docs/22): the open video-over-
// LAN protocol other switchers speak too. libomt (+ libvmx, its codec) ships next to obsmix.exe and is loaded
// at run time, so obsMix runs without it. Like the NDI input: each OMT input receives on a thread of
// its own (never on the video / audio / UI threads), shows frames on the sender's clock, and sends
// tally (on air / in Preview) back. Discovery (DNS-SD) runs on its own thread too.
namespace Omt {

constexpr const char *SourceId = "obsmix_omt";
// Windows only: left out of the Linux version (2026-11-27), where libomt has no ready build.
#if defined(_WIN32)
constexpr bool Supported = true;
#else
constexpr bool Supported = false;
#endif

bool available(QString *error = nullptr); // loads libomt once
QString version();

void registerSource();
void startDiscovery();   // cheap to call again
QStringList sources();   // "MACHINE (Source name)" seen so far; never blocks
void shutdown();         // before libobs goes away: stops discovery, then omt_shutdown

void setTally(obs_source_t *source, bool program, bool preview);
void reconnect(obs_source_t *source); // Input > Reset
quint64 videoFrames(obs_source_t *source);
quint64 audioFrames(obs_source_t *source);

// Sending (NetSender). An opaque sender; nullptr when OMT is missing.
void *sendCreate(const QString &name);
void sendDestroy(void *sender);
void sendVideoNv12(void *sender, const unsigned char *data, int width, int height, int fpsNum, int fpsDen,
		   long long timestampNs);
void sendAudioPlanar(void *sender, const float *data, int frames, int channels, int sampleRate, long long timestampNs);
int sendConnections(void *sender); // receivers watching

} // namespace Omt
