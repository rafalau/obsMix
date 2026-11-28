#pragma once

#include <QImage>
#include <QString>
#include <QStringList>

// The pictures of a Raffle wheel (docs/32), drawn on the raffle source's worker thread (no libobs
// here). Angles are clockwise from the top, in degrees: slice i covers [i, i + 1) * 360 / n, and the
// pointer stands at the top, so a wheel turned by `a` degrees shows at the pointer the slice under -a.
namespace RaffleWheel {

// The wheel, `diameter` pixels square (premultiplied ARGB); `s` scales lines and pins (1 at 1920 wide).
QImage drawWheel(const QStringList &entries, int diameter, double s);
// The pointer above the wheel, its tip at the bottom centre of the picture.
QImage drawPointer(int wheelDiameter, double s);
// The winner's card, shown over the middle of the wheel when it stops.
QImage drawWinner(const QString &winner, int maxWidth, double s);

// The turn (degrees) that brings the middle of `slice` (plus `offset`, -0.5..0.5 of a slice) under
// the pointer, at least `turns` full turns after `from`.
double landingAngle(double from, int slice, int slices, double offset, int turns);
// Which slice is under the pointer when the wheel is turned by `angle`.
int sliceAt(double angle, int slices);

} // namespace RaffleWheel
