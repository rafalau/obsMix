#pragma once

#include <QImage>
#include <QObject>
#include <QString>

#include <memory>

// Pictures of a video file at given moments, transparency kept (the Stinger window shows the one at the
// cut point). Reads and decodes on its own thread; asking again while it works keeps only the last one
// asked for, so dragging a slider never queues up.
class VideoFrames : public QObject {
	Q_OBJECT

public:
	explicit VideoFrames(QObject *parent = nullptr);
	~VideoFrames() override;

	void open(const QString &path); // empty: nothing open
	void request(qint64 ms);

signals:
	void opened(const QString &path, qint64 lengthMs, double frameMs); // lengthMs -1: not readable
	void frameReady(const QString &path, qint64 ms, const QImage &image);

private:
	struct Shared;
	static void run(std::shared_ptr<Shared> shared);

	std::shared_ptr<Shared> shared; // the thread keeps it: closing never waits for a slow disk
};
