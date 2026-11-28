#pragma once

#include <QFont>
#include <QImage>
#include <QString>
#include <QStringList>

#include <cstdint>

// The pictures of a Raffle's Shuffle screen (docs/32), drawn on the raffle source's worker thread
// (no libobs here). The screen is laid out for a 1920-wide page and scaled to the output
// (s = width / 1920).
namespace RafflePictures {

double scaleOf(uint32_t cx);
QFont screenFont(double pixels);
// Font size of the value: a number very big (26 % of the width), a name like a headline.
double valuePixels(bool names, uint32_t cx);
// The wheel: 82 % of the height, a little below the middle (the pointer stands above it).
int wheelDiameter(uint32_t cy);
double wheelCentreY(uint32_t cy);
// Premultiplied RGBA, as the textures take it.
QImage gpuImage(const QImage &image);
// The page background: a light diagonal gradient with a teal and a blue glow.
QImage drawBackground(uint32_t cx, uint32_t cy);
// The value: one line for a number (smaller if it does not fit), names wrapped to the width.
QImage drawText(const QString &value, bool names, uint32_t cx);
// The numbers drawn, as small round chips in rows (at most 896 wide), centred.
QImage drawHistory(const QStringList &history, uint32_t cx);

} // namespace RafflePictures
