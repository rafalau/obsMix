#pragma once

#include <QColor>

// obsMix's own chroma key (docs/18): a filter `obsmix_chroma_key` that keys by colour difference.
// The key colour's hue is turned to green; a pixel's "expected" green is the average of its red and
// blue (a little more when those two differ a lot, so yellows and light blues stay), and the green
// above that goes: alpha = 1 - 2 (extra / spread)^3, spread = 1 - Threshold. The cubic keeps the
// person solid and the edge firm, and a dark pixel cannot have much extra green, so shadows, hair
// and dark clothes stay. Spill: the extra green is shared out equally among the three channels
// (brightness kept). Worked on sRGB values, as the video arrives.
//
// Also a hard key (inside key colour +- Tolerance per channel, and green above red and blue by Key
// Gap) and Anti Aliasing: Low pulls the edge in by the fully keyed pixels around it, Medium / High
// blur the edge over 3x3 / 5x5 points.
//
// Settings: "key_color" (0xAABBGGRR, as clicked), "filter" (the colour-difference key), "threshold"
// 0..100 (more = more of the screen goes), "key_gap" 0..64, "tolerance_red" / "_green" / "_blue"
// 0..255, "anti_alias" 0 off, 1 low, 2 medium, 3 high, "view_matte" (the matte in black and white).
namespace ChromaKey {
constexpr const char *FilterId = "obsmix_chroma_key";
constexpr int DefaultThreshold = 70; // preset 1
constexpr int DefaultKeyGap = 64;
void registerFilter();
} // namespace ChromaKey
