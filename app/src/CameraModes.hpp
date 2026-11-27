#pragma once

#include <QList>
#include <QPair>
#include <QString>
#include <QStringList>

#include <cstdint>

// Linux cameras and capture cards (V4L2, docs/12): the picture sizes and frame rates a device offers, asked
// straight from it, for Add Input > Camera's Resolution / Frame Rate (and Input Settings > Change). A size is
// offered in several pixel formats (raw YUYV / NV12..., MJPEG, H.264), each with its own frame rates - a USB 2
// webcam does 1080p at 5 fps raw but 30 fps in MJPEG - so the lists are the union, and the format is picked
// when the input is made: the one that reaches the frame rate, raw first (no decoding), then MJPEG, then H.264.
// Opening the device takes a moment: call from a worker thread (Engine::askDevices).
namespace CameraModes {

// "1920x1080", biggest first.
QStringList resolutions(const QString &device);
// (label, packed frame interval as OBS's V4L2 source takes it in "framerate"), fastest first.
QList<QPair<QString, qint64>> frameRates(const QString &device, const QString &resolution);

struct Choice {
	bool valid = false;
	uint32_t pixelFormat = 0; // V4L2 fourcc
	int64_t resolution = -1;  // packed as the V4L2 source's "resolution"
	int64_t frameRate = -1;   // packed as its "framerate" (-1 = the device's own)
};
// The pixel format for a size and frame rate (0 = the fastest the size allows).
Choice choose(const QString &device, const QString &resolution, qint64 frameRate);

} // namespace CameraModes
