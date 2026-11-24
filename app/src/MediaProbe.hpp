#pragma once

#include <QString>

// Reads media information straight from the file with FFmpeg (the copy that ships with OBS),
// without creating a libobs source. Safe to call from a worker thread.
namespace MediaProbe {

// Duration in milliseconds, or -1 when unknown (not a media file, live stream, unreadable).
qint64 durationMs(const QString &path);

} // namespace MediaProbe
