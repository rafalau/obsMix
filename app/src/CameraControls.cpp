// Camera controls (CameraControls.hpp): on Linux the V4L2 controls of a UVC webcam (a C920: exposure
// auto / time, white balance auto / temperature, focus auto / absolute, brightness, contrast, gain,
// power-line frequency, zoom...), read and written on a worker thread through the device's own node.
// A capture that is running keeps streaming: V4L2 lets another handle change the controls.
#include "CameraControls.hpp"

#include <QCoreApplication>
#include <QMetaObject>

#include <map>
#include <mutex>
#include <thread>

#if defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace CameraControls {

#if defined(__linux__)
namespace {

int xioctl(int fd, unsigned long request, void *arg)
{
	int r;
	do
		r = ::ioctl(fd, request, arg);
	while (r == -1 && errno == EINTR);
	return r;
}

int openDevice(const QString &device)
{
	return ::open(device.toUtf8().constData(), O_RDWR | O_NONBLOCK);
}

bool writeOne(int fd, uint32_t id, int value)
{
	v4l2_control c{};
	c.id = id;
	c.value = value;
	return xioctl(fd, VIDIOC_S_CTRL, &c) == 0;
}

// Values waiting to be written, per device, and whether a worker is draining them.
struct Pending {
	std::map<uint32_t, int> values;
	std::vector<std::function<void()>> written;
	bool busy = false;
};
std::mutex pendingMutex;
std::map<QString, Pending> pending;

void drain(QString device)
{
	for (;;) {
		std::map<uint32_t, int> values;
		std::vector<std::function<void()>> written;
		{
			std::lock_guard<std::mutex> lock(pendingMutex);
			Pending &p = pending[device];
			if (p.values.empty()) {
				p.busy = false;
				return;
			}
			values.swap(p.values);
			written.swap(p.written);
		}
		const int fd = openDevice(device);
		if (fd >= 0) {
			// Automatic modes first: a manual value is only accepted once its automatic mode is off.
			for (const bool autoPass : {true, false})
				for (const auto &[id, value] : values) {
					const bool isAuto = id == V4L2_CID_EXPOSURE_AUTO || id == V4L2_CID_AUTO_WHITE_BALANCE ||
							    id == V4L2_CID_FOCUS_AUTO || id == V4L2_CID_AUTOGAIN;
					if (isAuto == autoPass)
						writeOne(fd, id, value);
				}
			::close(fd);
		}
		for (auto &done : written)
			if (done)
				QMetaObject::invokeMethod(qApp, done, Qt::QueuedConnection);
	}
}

void queue(const QString &device, const QList<QPair<uint32_t, int>> &values, std::function<void()> written)
{
	if (device.isEmpty())
		return;
	bool start = false;
	{
		std::lock_guard<std::mutex> lock(pendingMutex);
		Pending &p = pending[device];
		for (const auto &[id, value] : values)
			p.values[id] = value;
		if (written)
			p.written.push_back(std::move(written));
		start = !p.busy;
		p.busy = true;
	}
	if (start)
		std::thread(drain, device).detach();
}

} // namespace
#endif

bool supported()
{
#if defined(__linux__)
	return true;
#else
	return false;
#endif
}

QList<Control> list(const QString &device)
{
	QList<Control> out;
#if defined(__linux__)
	const int fd = openDevice(device);
	if (fd < 0)
		return out;
	QString group;
	v4l2_queryctrl q{};
	q.id = V4L2_CTRL_FLAG_NEXT_CTRL;
	while (xioctl(fd, VIDIOC_QUERYCTRL, &q) == 0) {
		const uint32_t id = q.id;
		q.id |= V4L2_CTRL_FLAG_NEXT_CTRL;
		if (q.type == V4L2_CTRL_TYPE_CTRL_CLASS) {
			group = QString::fromUtf8(reinterpret_cast<const char *>(q.name));
			continue;
		}
		if (q.flags & V4L2_CTRL_FLAG_DISABLED)
			continue;
		Control c;
		c.id = id;
		c.name = QString::fromUtf8(reinterpret_cast<const char *>(q.name));
		c.group = group;
		c.minimum = q.minimum;
		c.maximum = q.maximum;
		c.step = q.step > 0 ? q.step : 1;
		c.defaultValue = q.default_value;
		c.inactive = (q.flags & (V4L2_CTRL_FLAG_INACTIVE | V4L2_CTRL_FLAG_READ_ONLY)) != 0;
		switch (q.type) {
		case V4L2_CTRL_TYPE_INTEGER:
			c.kind = Control::Kind::Integer;
			break;
		case V4L2_CTRL_TYPE_BOOLEAN:
			c.kind = Control::Kind::Boolean;
			break;
		case V4L2_CTRL_TYPE_MENU:
		case V4L2_CTRL_TYPE_INTEGER_MENU: {
			c.kind = Control::Kind::Menu;
			for (int i = q.minimum; i <= q.maximum; i++) {
				v4l2_querymenu m{};
				m.id = id;
				m.index = uint32_t(i);
				if (xioctl(fd, VIDIOC_QUERYMENU, &m) != 0)
					continue;
				c.choices.append({i, q.type == V4L2_CTRL_TYPE_MENU
							     ? QString::fromUtf8(reinterpret_cast<const char *>(m.name))
							     : QString::number(m.value)});
			}
			break;
		}
		default:
			continue; // buttons, strings, compound controls: nothing to set here
		}
		v4l2_control value{};
		value.id = id;
		if (xioctl(fd, VIDIOC_G_CTRL, &value) == 0)
			c.value = value.value;
		else
			c.value = c.defaultValue;
		out.append(c);
	}
	::close(fd);
#else
	(void)device;
#endif
	return out;
}

void setAsync(const QString &device, uint32_t id, int value, std::function<void()> written)
{
#if defined(__linux__)
	queue(device, {{id, value}}, std::move(written));
#else
	(void)device;
	(void)id;
	(void)value;
	(void)written;
#endif
}

void applyAsync(const QString &device, const QList<QPair<uint32_t, int>> &values)
{
#if defined(__linux__)
	if (!values.isEmpty())
		queue(device, values, {});
#else
	(void)device;
	(void)values;
#endif
}

} // namespace CameraControls
