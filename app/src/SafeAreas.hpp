#pragma once

#include <QList>
#include <QString>

#include <cstdint>

// Safe areas and guides over the Preview / Program monitors (docs/30): never in the output.
// Several can be on at once (a bit each), chosen from the safe-area icon on the monitor's header.
namespace SafeAreas {

enum Flag : uint32_t {
	Broadcast = 1 << 0, // EBU / SMPTE: action safe 93 %, title safe 90 %, centre cross
	Percent = 1 << 1,   // 80 % and 90 % frames
	Grid3 = 1 << 2,     // thirds
	Grid4 = 1 << 3,     // quarters
	Square = 1 << 4,    // a 1:1 window in the middle
	Vertical = 1 << 5,  // the 9:16 window of portrait streaming (what stays when the sides are cut)
};

QList<Flag> all();
QString name(Flag flag);

// Draws the guides over the picture already rendered: call inside an obs display's draw callback,
// with the viewport set to the picture (w x h pixels). Graphics thread only.
void draw(uint32_t flags, int w, int h);

} // namespace SafeAreas
