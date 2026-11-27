#pragma once

// Writes to the log when the interface thread stays busy for more than a quarter of a second (and for
// how long), so a "not responding" from the system or a stuck click can be told apart from a real stop
// afterwards (docs/09). A timer on the interface thread marks it alive every 100 ms; a small thread of
// its own watches the mark. Nothing else is done on either thread.
class QObject;

namespace UiWatchdog {

void start(QObject *app); // once, on the interface thread
void stop();              // before the application object goes away

} // namespace UiWatchdog
