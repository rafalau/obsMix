#include "LinuxWindows.hpp"

#include <QApplication>
#include <QEvent>
#include <QTimer>
#include <QWidget>

#if defined(__linux__)
#include <QGuiApplication>
#include <xcb/xcb.h>

#include <cstdlib>
#include <cstring>
#include <vector>
#endif

namespace LinuxWindows {

#if defined(__linux__)
namespace {

xcb_atom_t atom(xcb_connection_t *c, const char *name)
{
	xcb_intern_atom_reply_t *r = xcb_intern_atom_reply(c, xcb_intern_atom(c, 0, uint16_t(strlen(name)), name), nullptr);
	const xcb_atom_t a = r ? r->atom : xcb_atom_t(XCB_ATOM_NONE);
	free(r);
	return a;
}

// Takes _NET_WM_PING out of a window's WM_PROTOCOLS (Qt puts it in when it creates the window).
void withoutPing(xcb_connection_t *c, xcb_window_t window)
{
	static const xcb_atom_t protocols = atom(c, "WM_PROTOCOLS");
	static const xcb_atom_t ping = atom(c, "_NET_WM_PING");
	if (!protocols || !ping)
		return;
	xcb_get_property_reply_t *r =
		xcb_get_property_reply(c, xcb_get_property(c, 0, window, protocols, XCB_ATOM_ATOM, 0, 32), nullptr);
	if (!r)
		return;
	const auto *list = static_cast<const xcb_atom_t *>(xcb_get_property_value(r));
	const int count = xcb_get_property_value_length(r) / int(sizeof(xcb_atom_t));
	std::vector<xcb_atom_t> kept;
	for (int i = 0; i < count; i++)
		if (list[i] != ping)
			kept.push_back(list[i]);
	if (int(kept.size()) != count)
		xcb_change_property(c, XCB_PROP_MODE_REPLACE, window, protocols, XCB_ATOM_ATOM, 32, uint32_t(kept.size()),
				    kept.data());
	free(r);
	xcb_flush(c);
}

// Every top-level window, each time it is shown.
class Filter : public QObject {
public:
	Filter(QObject *parent, xcb_connection_t *connection) : QObject(parent), c(connection) {}

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (event->type() == QEvent::Show && watched->isWidgetType()) {
			auto *w = static_cast<QWidget *>(watched);
			// Right after the window is mapped (Qt writes WM_PROTOCOLS again while showing it); the
			// window manager reads the property again when it changes.
			if (w->isWindow())
				QTimer::singleShot(0, w, [this, w] { withoutPing(c, xcb_window_t(w->winId())); });
		}
		return QObject::eventFilter(watched, event);
	}

private:
	xcb_connection_t *c;
};

} // namespace
#endif

void install(QApplication &app)
{
#if defined(__linux__)
	auto *x11 = app.nativeInterface<QNativeInterface::QX11Application>();
	if (!x11 || !x11->connection())
		return;
	app.installEventFilter(new Filter(&app, x11->connection()));
#else
	(void)app;
#endif
}

} // namespace LinuxWindows
