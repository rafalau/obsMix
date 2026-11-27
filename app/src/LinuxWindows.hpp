#pragma once

// Linux (X11 / XWayland) window details for a live switcher (docs/31):
// - obsMix's windows do not offer the window manager's "are you alive" ping (_NET_WM_PING). On GNOME 48
//   over XWayland the "not responding: Force Quit / Wait" dialog came up while obsMix answered every
//   ping within milliseconds (measured); one click on Force Quit would stop the show. Real stops of the
//   interface are logged by UiWatchdog instead.
class QApplication;

namespace LinuxWindows {

void install(QApplication &app); // no-op outside X11

} // namespace LinuxWindows
