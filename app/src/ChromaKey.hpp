#pragma once

#include <QColor>

// obsMix's own chroma key (docs/18): a filter `obsmix_chroma_key` that keys by colour difference
// instead of by distance to one colour. The key colour's hue is turned to green, and a pixel is as
// transparent as it is "greener than its other channels", relative to its own brightness: a
// shadow, a hotspot and a slightly different shade of the same screen key alike, while greys,
// skin and dark clothes stay. Spill (the screen's colour reflected on the person) is taken off the
// same way (green brought down to the stronger of the other channels, brightness kept).
//
// Measured (docs/18) on a frame with an uneven screen, 4:2:0 colour and spill: as good as OBS's
// chroma key at its best setting, but good over a much wider range of settings (31 % of the
// combinations tried within 2 % of the best, against 2 % for OBS's), and the spill fully removed
// without greying the edge.
//
// Settings: "key_color" (0xAABBGGRR, as clicked), "tolerance" 0..100 (more = more of the screen's
// shades go), "softness" 0..100 (width of the edge between kept and keyed), "spill" 0..100,
// "edge_blur" (soften the matte's edge over 0..10 pixels: no jagged edges, no 4:2:0 colour fringes),
// "shrink" (the edge in / out, -10..10 px), "clip_black" / "clip_white" (matte levels 0..100) and
// "view_matte" (the matte in black and white while adjusting).
namespace ChromaKey {
constexpr const char *FilterId = "obsmix_chroma_key";
constexpr int DefaultTolerance = 55;
constexpr int DefaultSoftness = 10;
constexpr int DefaultSpill = 100;
void registerFilter();
} // namespace ChromaKey
