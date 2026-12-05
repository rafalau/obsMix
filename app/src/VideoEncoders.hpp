#pragma once

// The H.264 encoder each output uses (recording, stream, RTSP, SRT, the Video Call's return), the same
// choice everywhere: the graphics card's own encoder when there is one - NVIDIA (NVENC), else Intel / AMD
// (Linux: VA-API; Windows: Quick Sync, then AMF) - else x264 on the processor. A computer without an
// NVIDIA card no longer encodes every output on the processor (several 1080p60 x264 at once lose frames).
// OBSMIX_ENCODER=nvenc|vaapi|qsv|amf|x264 starts the list there (to try a smaller computer's path).

#include <obs.hpp>

#include <QString>

namespace VideoEncoders {

struct Options {
	int kbps = 6000;
	int keyintSec = 2;
	bool lowLatency = false;    // no B-frames, no look-ahead (RTSP, SRT, Video Call)
	bool repeatHeaders = false; // headers on every keyframe (receivers joining mid-stream)
	bool baseline = false;      // H.264 Constrained Baseline (a browser's WebRTC)
	int vbvMs = 0;              // > 0: a rate buffer this long (no huge frame at a cut)
	QString nvencPreset;        // NVENC p1..p7 (empty: its default)
};

bool available(const char *id);
// Hardware first (unless `hardware` is false: only x264), each one tried until one is created. The
// caller owns the encoder (obs_encoder_release, or keep it in an OBSEncoderAutoRelease).
obs_encoder_t *create(const char *name, const Options &options, bool hardware = true);
// A hardware encoder takes the picture straight from the GPU, so a scaled size is scaled there too.
bool isHardware(obs_encoder_t *encoder);
// For the log and the Performance window: "NVENC", "VA-API", "Quick Sync", "AMF" or "x264 (processor)".
QString label(obs_encoder_t *encoder);

} // namespace VideoEncoders
