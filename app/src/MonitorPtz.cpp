#include "MonitorPtz.hpp"

#include "Engine.hpp"
#include "ObsDisplay.hpp"
#include "Ptz.hpp"
#include "PtzManager.hpp"

#include <QEvent>

#include <algorithm>
#include <cmath>

namespace {
constexpr double StartPixels = 6.0;  // a drag starts after this (a click stays a click)
constexpr double FullSpeedAt = 0.25; // this far (a fraction of the picture) = full speed
constexpr double DeadZone = 0.06;
constexpr double ZoomSpeed = 0.6;
constexpr int ZoomStopMs = 250;
} // namespace

MonitorPtz::MonitorPtz(Engine *engine_, ObsDisplay *display_, std::function<Input *()> shown_)
	: QObject(display_), engine(engine_), display(display_), shown(std::move(shown_))
{
	zoomStop.setSingleShot(true);
	zoomStop.setInterval(ZoomStopMs);
	connect(&zoomStop, &QTimer::timeout, this, [this] {
		if (zooming)
			zooming->zoom(0.0);
		zooming = nullptr;
	});
	connect(display, &ObsDisplay::clickedAt, this, [this](const QPointF &at) {
		pressAt = at;
		pressed = true;
		driving = false;
	});
	connect(display, &ObsDisplay::draggedTo, this, [this](const QPointF &at) { drag(at); });
	connect(display, &ObsDisplay::released, this, [this] { release(); });
	connect(display, &ObsDisplay::wheelTurned, this, [this](double notches, bool) { wheel(notches); });
	display->installEventFilter(this); // the cursor
}

Ptz::Camera *MonitorPtz::camera() const
{
	Input *in = shown ? shown() : nullptr;
	PtzManager *ptz = engine->ptz();
	Ptz::Camera *cam = in && ptz ? ptz->camera(in) : nullptr;
	return cam && cam->state() == Ptz::Camera::State::Connected ? cam : nullptr;
}

void MonitorPtz::drag(const QPointF &at)
{
	if (!pressed)
		return;
	Ptz::Camera *cam = driving ? moving.data() : camera();
	if (!cam)
		return;
	const double dx = at.x() - pressAt.x(), dy = at.y() - pressAt.y();
	if (!driving) {
		if (std::hypot(dx * display->width(), dy * display->height()) < StartPixels)
			return;
		driving = true;
		moving = cam;
		display->setCursor(Qt::ClosedHandCursor); // holding the camera
		lastPan = lastTilt = 0.0;
	}
	// Joystick: the distance from where the button went down sets the speed.
	auto speed = [](double d) {
		const double s = std::clamp(d / FullSpeedAt, -1.0, 1.0);
		return std::abs(s) < DeadZone ? 0.0 : s;
	};
	const double pan = speed(dx), tilt = -speed(dy); // up on the screen = up
	if (std::abs(pan - lastPan) < 0.05 && std::abs(tilt - lastTilt) < 0.05)
		return; // the same move: no need to tell the camera again
	lastPan = pan;
	lastTilt = tilt;
	cam->move(pan, tilt);
	if (Input *in = shown())
		engine->ptz()->movedByHand(in);
}

void MonitorPtz::release()
{
	if (driving && moving)
		moving->move(0.0, 0.0);
	if (driving) {
		if (camera())
			display->setCursor(Qt::OpenHandCursor);
		else
			display->unsetCursor();
	}
	moving = nullptr;
	pressed = driving = false;
}

void MonitorPtz::wheel(double notches)
{
	Ptz::Camera *cam = camera();
	if (!cam || notches == 0.0)
		return;
	if (zooming && zooming != cam)
		zooming->zoom(0.0); // another camera came to this monitor
	zooming = cam;
	cam->zoom(notches > 0 ? ZoomSpeed : -ZoomSpeed);
	if (Input *in = shown())
		engine->ptz()->movedByHand(in);
	zoomStop.start(); // stops a moment after the last notch
}

bool MonitorPtz::eventFilter(QObject *watched, QEvent *event)
{
	if (watched == display && (event->type() == QEvent::Enter || event->type() == QEvent::HoverMove)) {
		if (camera())
			display->setCursor(Qt::OpenHandCursor); // a hand, like on the PTZ page
		else
			display->unsetCursor();
	}
	return false;
}
