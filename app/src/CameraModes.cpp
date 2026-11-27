#include "CameraModes.hpp"

#ifdef __linux__

#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

struct Mode {
	uint32_t format;
	int width, height;
	uint32_t num, den; // frame interval (seconds): fps = den / num
	double fps() const { return num ? double(den) / double(num) : 0.0; }
};

int64_t pack(int64_t a, int64_t b)
{
	return int64_t((uint64_t(a) << 32) | (uint64_t(b) & 0xffffffffu)); // OBS's PACK64
}

// What OBS's V4L2 source can show (v4l2-helpers.h), and its order of preference: raw first, then compressed.
int rank(uint32_t format)
{
	switch (format) {
	case V4L2_PIX_FMT_YUYV:
	case V4L2_PIX_FMT_UYVY:
	case V4L2_PIX_FMT_YVYU:
	case V4L2_PIX_FMT_NV12:
	case V4L2_PIX_FMT_YUV420:
	case V4L2_PIX_FMT_YVU420:
	case V4L2_PIX_FMT_BGR24:
#ifdef V4L2_PIX_FMT_XBGR32
	case V4L2_PIX_FMT_XBGR32:
#endif
#ifdef V4L2_PIX_FMT_ABGR32
	case V4L2_PIX_FMT_ABGR32:
#endif
		return 0;
	case V4L2_PIX_FMT_MJPEG:
		return 1;
	case V4L2_PIX_FMT_H264:
		return 2;
	default:
		return -1; // not shown by OBS's source
	}
}

int xioctl(int fd, unsigned long request, void *arg)
{
	int r;
	do
		r = ioctl(fd, request, arg);
	while (r == -1 && errno == EINTR);
	return r;
}

void addRates(int fd, uint32_t format, int w, int h, std::vector<Mode> *out)
{
	v4l2_frmivalenum iv = {};
	iv.pixel_format = format;
	iv.width = uint32_t(w);
	iv.height = uint32_t(h);
	if (xioctl(fd, VIDIOC_ENUM_FRAMEINTERVALS, &iv) != 0)
		return;
	if (iv.type == V4L2_FRMIVAL_TYPE_DISCRETE) {
		do
			out->push_back({format, w, h, iv.discrete.numerator, iv.discrete.denominator});
		while (++iv.index, xioctl(fd, VIDIOC_ENUM_FRAMEINTERVALS, &iv) == 0);
		return;
	}
	// A range: the usual broadcast rates inside it.
	const double slowest = double(iv.stepwise.max.denominator) / std::max(1u, iv.stepwise.max.numerator);
	const double fastest = double(iv.stepwise.min.denominator) / std::max(1u, iv.stepwise.min.numerator);
	const std::pair<uint32_t, uint32_t> common[] = {{1, 60}, {1001, 60000}, {1, 50}, {1, 30}, {1001, 30000}, {1, 25}, {1, 24}};
	for (const auto &[num, den] : common) {
		const double fps = double(den) / num;
		if (fps >= slowest - 0.01 && fps <= fastest + 0.01)
			out->push_back({format, w, h, num, den});
	}
}

std::vector<Mode> modes(const QString &device)
{
	std::vector<Mode> out;
	const int fd = open(device.toUtf8().constData(), O_RDWR | O_NONBLOCK);
	if (fd < 0)
		return out;
	v4l2_fmtdesc fmt = {};
	fmt.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	for (; xioctl(fd, VIDIOC_ENUM_FMT, &fmt) == 0; fmt.index++) {
		if (rank(fmt.pixelformat) < 0)
			continue;
		v4l2_frmsizeenum size = {};
		size.pixel_format = fmt.pixelformat;
		if (xioctl(fd, VIDIOC_ENUM_FRAMESIZES, &size) != 0)
			continue;
		if (size.type == V4L2_FRMSIZE_TYPE_DISCRETE) {
			do
				addRates(fd, fmt.pixelformat, int(size.discrete.width), int(size.discrete.height), &out);
			while (++size.index, xioctl(fd, VIDIOC_ENUM_FRAMESIZES, &size) == 0);
			continue;
		}
		// A range of sizes (some capture cards): the usual ones inside it.
		const std::pair<int, int> common[] = {{3840, 2160}, {2560, 1440}, {1920, 1080}, {1280, 720},
						      {720, 576},   {720, 480},   {640, 480}};
		for (const auto &[w, h] : common)
			if (uint32_t(w) >= size.stepwise.min_width && uint32_t(w) <= size.stepwise.max_width &&
			    uint32_t(h) >= size.stepwise.min_height && uint32_t(h) <= size.stepwise.max_height)
				addRates(fd, fmt.pixelformat, w, h, &out);
	}
	close(fd);
	return out;
}

bool parseSize(const QString &text, int *w, int *h)
{
	const QStringList parts = text.split(QLatin1Char('x'));
	bool okW = false, okH = false;
	if (parts.size() == 2) {
		*w = parts[0].trimmed().toInt(&okW);
		*h = parts[1].trimmed().toInt(&okH);
	}
	return okW && okH;
}

QString fpsLabel(double fps)
{
	const double whole = std::round(fps);
	return std::fabs(fps - whole) < 0.005 ? QString::number(int(whole)) : QString::number(fps, 'f', 2);
}

} // namespace

QStringList CameraModes::resolutions(const QString &device)
{
	std::vector<std::pair<int, int>> sizes;
	for (const Mode &m : modes(device))
		if (std::find(sizes.begin(), sizes.end(), std::make_pair(m.width, m.height)) == sizes.end())
			sizes.emplace_back(m.width, m.height);
	std::sort(sizes.begin(), sizes.end(), [](const auto &a, const auto &b) {
		return a.first * a.second != b.first * b.second ? a.first * a.second > b.first * b.second : a.first > b.first;
	});
	QStringList out;
	for (const auto &[w, h] : sizes)
		out << QStringLiteral("%1x%2").arg(w).arg(h);
	return out;
}

QList<QPair<QString, qint64>> CameraModes::frameRates(const QString &device, const QString &resolution)
{
	int w = 0, h = 0;
	QList<QPair<QString, qint64>> out;
	if (!parseSize(resolution, &w, &h))
		return out;
	std::vector<Mode> rates;
	for (const Mode &m : modes(device))
		if (m.width == w && m.height == h &&
		    std::none_of(rates.begin(), rates.end(), [&m](const Mode &r) { return std::fabs(r.fps() - m.fps()) < 0.001; }))
			rates.push_back(m);
	std::sort(rates.begin(), rates.end(), [](const Mode &a, const Mode &b) { return a.fps() > b.fps(); });
	for (const Mode &m : rates)
		out.append({fpsLabel(m.fps()), pack(m.num, m.den)});
	return out;
}

CameraModes::Choice CameraModes::choose(const QString &device, const QString &resolution, qint64 frameRate)
{
	Choice c;
	int w = 0, h = 0;
	if (!parseSize(resolution, &w, &h))
		return c;
	const double wanted = frameRate > 0 ? double(uint32_t(frameRate)) / std::max<uint32_t>(1, uint32_t(uint64_t(frameRate) >> 32)) : 0;
	const Mode *best = nullptr;
	const std::vector<Mode> all = modes(device);
	for (const Mode &m : all) {
		if (m.width != w || m.height != h)
			continue;
		if (wanted > 0 && std::fabs(m.fps() - wanted) > 0.01)
			continue;
		// A given rate: the simplest format that has it. Any rate: the fastest, then the simplest format.
		if (!best || (wanted <= 0 && m.fps() > best->fps() + 0.01) ||
		    (std::fabs(m.fps() - best->fps()) <= 0.01 && rank(m.format) < rank(best->format)))
			best = &m;
	}
	if (!best)
		return c;
	c.valid = true;
	c.pixelFormat = best->format;
	c.resolution = pack(w, h);
	c.frameRate = frameRate > 0 ? frameRate : pack(best->num, best->den);
	return c;
}

#else

QStringList CameraModes::resolutions(const QString &)
{
	return {};
}
QList<QPair<QString, qint64>> CameraModes::frameRates(const QString &, const QString &)
{
	return {};
}
CameraModes::Choice CameraModes::choose(const QString &, const QString &, qint64)
{
	return {};
}

#endif
