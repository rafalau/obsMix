#pragma once

// "obsmix_caption" (docs/33): an input's caption - its name in a rounded box, centred at the bottom
// of the picture (Input Settings > General > Show Caption). The source is as big as the output and
// sits above everything in the input's scene. The box is drawn with QPainter on the source's own
// worker thread; the video thread only draws the finished texture.
// Settings: "text".
struct obs_source;
typedef struct obs_source obs_source_t;

namespace CaptionSource {

constexpr const char *SourceId = "obsmix_caption";

void registerSource();
// A layer's caption (docs/33): at the bottom of the layer's picture instead of the output's - the box
// it is placed in (output pixels: centre and size) and the picture, whose aspect gives the part of
// the box it fills.
void setAnchor(obs_source_t *caption, double centreX, double centreY, double width, double height, obs_source_t *picture);
// Waits (up to a few seconds) for the worker threads to finish; call before obs_shutdown().
void waitForWorkers();

} // namespace CaptionSource
