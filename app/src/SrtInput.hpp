#pragma once

struct obs_source;
typedef struct obs_source obs_source_t;

// SRT input (Add Input > Stream / SRT, docs/20): obsMix's own source "obsmix_srt_input". The connection is
// SrtLink (libsrt straight, no FFmpeg SRT: one failing SRT connection there drops the others); the MPEG-TS
// it carries is demuxed and decoded like the RTSP camera's (RtspSource.cpp: own thread, GPU decoder,
// frames on the stream's timestamps, reconnects by itself). Settings: "obsmix_srt" (SrtSettings JSON),
// obsmix_no_audio. Projects with the old FFmpeg media source open with this one (same settings).
namespace SrtInput {

constexpr const char *SourceId = "obsmix_srt_input";

void registerSource();
void reconnect(obs_source_t *source); // Input > Reset
bool receiving(obs_source_t *source); // connected and picture / sound arriving

} // namespace SrtInput
