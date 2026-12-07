#pragma once

#include <QString>

class QWidget;

// A short notice floating at the bottom right of a window ("Saving...", "Saved"), gone by itself after a
// moment: feedback that does not need a click and does not use the status bar (the operator did
// not want notices there). One per window: a new text replaces the one showing.
namespace Toast {
enum class Kind { Busy, Done, Error, Message }; // Message: a guest's chat line (blue)
void show(QWidget *window, const QString &text, Kind kind = Kind::Done, int ms = 1600);
} // namespace Toast
