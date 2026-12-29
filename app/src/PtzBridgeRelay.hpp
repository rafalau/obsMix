#pragma once

#include <QHash>
#include <QHostAddress>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QVector>

class QTimer;

// The network side of the PTZ bridge (docs/49), on a thread of its own: listens on the ZeroTier address of
// this computer and passes everything to the camera and back, unread. The exception is the video of the
// camera's own web page (Target::videoPort, cameras with ZLMediaKit): over WebRTC the camera tells the browser to
// fetch it at its local address, which means nothing from far away, so that answer is rewritten.
class PtzBridgeRelay : public QObject {
	Q_OBJECT

public:
	struct Service {
		const char *id;
		int offset;     // port on this side = 10000 + camera * 100 + offset
		int cameraPort; // 0: the one in Target
		bool udp;
	};
	static const QVector<Service> &services();
	static int port(int camera, const Service &service) { return 10000 + camera * 100 + service.offset; }
	// By the service's id ("srt", "rtsp", "visca-ip"...): the port of a camera on the bridge (0: no such
	// service), and the camera a bridge port belongs to (0: not a bridge port of that service).
	static int portOf(int camera, const char *serviceId);
	static int cameraOfPort(int port, const char *serviceId);
	static constexpr int WebRtcOffset = 90;

	struct Target {
		int number = 0;
		QString address;
		int srtPort = 0, videoPort = 0, webRtcPort = 0;
	};

	explicit PtzBridgeRelay(const QString &bind) : testBind(bind) {}
	// On the relay's thread:
	void start();
	void stop();
	void configure(const QVector<Target> &targets);

	static QByteArray rewriteWebRtc(QByteArray answer, const QString &camera, const QString &bridge, int webRtcPort, int number);
	static int cameraOfPage(const QByteArray &origin); // http://address:1NN80 -> NN; 0: not a camera's page

signals:
	// The ZeroTier addresses, the ports it could not listen on, and when each camera last answered.
	void state(const QStringList &addresses, const QSet<QString> &failed, const QHash<QString, qint64> &heard);

private:
	void sync();

	const QString testBind;
	QVector<Target> cameras;
	QHash<QString, QObject *> open; // "udp|address:port"
	QHash<QString, qint64> heard;   // camera address -> ms since the epoch
	QTimer *timer = nullptr;
};
