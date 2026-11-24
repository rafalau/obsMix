#pragma once

#include <QObject>
#include <QPointer>
#include <QPointF>
#include <QTimer>

#include <functional>

class Engine;
class ObsDisplay;
struct Input;
namespace Ptz {
class Camera;
}

// A PTZ camera driven on the Preview / Program monitor (docs/26): when the input shown there
// controls a connected PTZ camera, dragging with the left button moves it like a joystick (the
// further from where the button went down, the faster; let go = stop) and the wheel zooms (it
// stops a moment after the wheel does). A plain click stays a click: the drag starts after a few
// pixels. The cursor is an open hand over such a camera, a closed one while dragging it.
class MonitorPtz : public QObject {
public:
	MonitorPtz(Engine *engine, ObsDisplay *display, std::function<Input *()> shown);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	Ptz::Camera *camera() const; // connected and ready, or nullptr
	void drag(const QPointF &at);
	void release();
	void wheel(double notches);

	Engine *engine;
	ObsDisplay *display;
	std::function<Input *()> shown;
	QPointF pressAt; // fractions of the display
	bool pressed = false, driving = false;
	double lastPan = 0.0, lastTilt = 0.0;
	QTimer zoomStop;
	// The camera being moved / zoomed: stopped even if the monitor shows another input by then.
	QPointer<Ptz::Camera> moving, zooming;
};
