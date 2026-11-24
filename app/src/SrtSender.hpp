#pragma once

// "obsmix_srt_output": an encoded output (H.264 + AAC from libobs' encoders) muxed to MPEG-TS and
// sent over SRT by FFmpeg (docs/20). OBS's own SRT output tears down the whole SRT library when a
// connection attempt fails (srt_cleanup twice, an epoll released that is not its own), which drops
// every SRT input of the program; FFmpeg's SRT, which the inputs use too, keeps them apart.
// Connecting (or a listener waiting for a caller) runs on a thread of its own and is interrupted
// at once on stop; packets are written by another thread, so a slow network never holds up the
// encoders. Setting: "url" (srt://...).
namespace SrtSender {

constexpr const char *OutputId = "obsmix_srt_output";
void registerOutput();

} // namespace SrtSender
