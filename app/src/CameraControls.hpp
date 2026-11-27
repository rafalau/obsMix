#pragma once

// A camera's own picture controls (exposure, white balance, focus, brightness, contrast, gain,
// power-line frequency...), like the camera settings window of the program the operator knows:
// on Linux the V4L2 controls the driver offers (docs/12). Everything here talks to the device, so it
// runs on a worker thread, never on the UI / video / audio threads. Windows: not yet (supported()).
#include <QList>
#include <QMetaType>
#include <QPair>
#include <QString>

#include <cstdint>
#include <functional>

namespace CameraControls {

struct Control {
	enum class Kind { Integer, Boolean, Menu };
	uint32_t id = 0;
	QString name;     // as the driver names it ("Exposure Time, Absolute", "White Balance, Automatic")
	QString group;    // "User Controls", "Camera Controls"...
	Kind kind = Kind::Integer;
	int minimum = 0, maximum = 0, step = 1, defaultValue = 0, value = 0;
	bool inactive = false;              // greyed by the driver (e.g. exposure time while exposure is automatic)
	QList<QPair<int, QString>> choices; // Menu: value -> name
};

bool supported();

// Blocking (worker thread only): the controls of a device (/dev/videoN) with their current values.
QList<Control> list(const QString &device);

// Sets one control on a worker thread. Values sent quickly (a slider being dragged) are merged: only
// the latest value of each control is written. `written` runs on the UI thread afterwards (to read
// the controls again: setting an automatic mode enables or greys others).
void setAsync(const QString &device, uint32_t id, int value, std::function<void()> written = {});

// Writes saved values (id -> value) on a worker thread (the input opened, or the camera came back).
void applyAsync(const QString &device, const QList<QPair<uint32_t, int>> &values);

} // namespace CameraControls

Q_DECLARE_METATYPE(QList<CameraControls::Control>)
