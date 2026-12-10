#pragma once

#include <QObject>
#include <QString>
#include <QVector>

class QUdpSocket;

// Returns found on the network (docs/44): obsMix computers announce themselves (obsMix Link's broadcast,
// UDP 29799) with the Outputs they serve over RTSP; IP cameras answer ONVIF (the same search as obsMix's
// Add Input > RTSP). Qt network on the UI thread, nothing blocks.
class NetFinder : public QObject {
	Q_OBJECT
public:
	struct Feed {
		QString label; // "STUDIO - Output 1 (Program)"
		QString url;   // rtsp://192.168.0.5:8554/output1
	};
	static NetFinder *instance();
	QVector<Feed> rtspFeeds() const; // obsMix Outputs heard lately, then the cameras of the last search
	void searchCameras();            // ONVIF, ~3 s; feedsChanged when done
	bool searching() const { return cameraSearch; }

signals:
	void feedsChanged();

private:
	explicit NetFinder(QObject *parent);
	void read();

	struct Peer {
		QString name, host;
		QVector<Feed> feeds;
		qint64 seenMs = 0;
	};
	QUdpSocket *socket;
	QVector<Peer> peers;
	QVector<Feed> cameras;
	bool cameraSearch = false;
};
