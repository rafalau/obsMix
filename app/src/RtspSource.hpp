#pragma once

struct obs_source;
typedef struct obs_source obs_source_t;

// IP camera over RTSP (docs/28): obsMix's own source "obsmix_rtsp", built on FFmpeg, on Windows and
// Linux. Each input receives and decodes on a thread of its own (never on the video / audio / UI
// threads): low delay (no demuxer buffering, frames shown as they arrive), the GPU decoder when
// there is one (D3D11VA / DXVA2 on Windows, VAAPI on Linux; the CPU otherwise), the camera's sound,
// and it reconnects by itself when the camera or the network drops.
//
// Settings: rtsp_host, rtsp_port, rtsp_stream ("/stream1"), rtsp_user, rtsp_pass, rtsp_protocol
// ("tcp" | "udp" | "auto"), hw_decode ("auto" | "d3d11va" | "dxva2" | "vaapi" | "cpu"), unbuffered
// (low delay), freeze_on_disconnect (keep the last picture), obsmix_no_audio (no sound decoded).
namespace Rtsp {

constexpr const char *SourceId = "obsmix_rtsp";

void registerSource();
void reconnect(obs_source_t *source); // Input > Reset
bool connected(obs_source_t *source);
unsigned long long videoFrames(obs_source_t *source);
unsigned long long audioFrames(obs_source_t *source);

} // namespace Rtsp
