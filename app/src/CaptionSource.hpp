#pragma once

// "obsmix_caption" (docs/33): an input's caption - its name in a rounded box, centred at the bottom
// of the picture (Input Settings > General > Show Caption). The source is as big as the output and
// sits above everything in the input's scene. The box is drawn with QPainter on the source's own
// worker thread; the video thread only draws the finished texture.
// Settings: "text".
namespace CaptionSource {

constexpr const char *SourceId = "obsmix_caption";

void registerSource();
// Waits (up to a few seconds) for the worker threads to finish; call before obs_shutdown().
void waitForWorkers();

} // namespace CaptionSource
