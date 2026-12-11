#pragma once

#include <QHash>
#include <QObject>
#include <QPair>
#include <QString>
#include <QVector>

class QJsonObject;
class QNetworkAccessManager;
class QUdpSocket;

// obsMix computers and returns found on the network (docs/44): obsMix computers announce themselves (obsMix Link's broadcast,
// UDP 29799) with the Outputs they serve over RTSP; IP cameras answer ONVIF (the same search as obsMix's
// Add Input > RTSP). Qt network on the UI thread, nothing blocks.
class NetFinder : public QObject {
	Q_OBJECT
public:
	struct Feed {
		QString label; // "STUDIO - Output 1 (Program)"
		QString url;   // rtsp://192.168.0.5:8554/output1
	};
	struct ObsMix {
		QString name; // the computer's name in obsMix Link
		QString host; // the address it was heard from (local network or ZeroTier)
		int apiPort = 8088;
	};
	struct Network {
		QString name;    // the network card ("Ethernet", "ZeroTier One [...]")
		QString address; // this computer's address on it
		QString range;   // what is searched, "192.168.1.0/24"
		bool zeroTier = false;
	};
	static NetFinder *instance();
	QVector<Network> networks() const; // of the last search
	void searchNetworks(int extraPort = 0); // asks every address of every network; feedsChanged as they answer
	bool searchingNetworks() const { return scanLeft > 0; }
	static bool inRange(const QString &host, const QString &range);
	QVector<ObsMix> obsMixes() const; // heard in the last 10 s
	QString nameOf(const QString &host) const; // empty when not heard
	QVector<Feed> rtspFeeds() const; // obsMix Outputs heard lately, then the cameras of the last search
	void searchCameras();            // ONVIF, ~3 s; feedsChanged when done
	bool searching() const { return cameraSearch; }

signals:
	void feedsChanged();

private:
	explicit NetFinder(QObject *parent);
	void read();
	bool accept(const QJsonObject &o, const QString &from);
	void knock();
	void askInfo(const QString &host, quint16 port);
	bool prune(); // forgets the quiet ones; true when one went

	struct Peer {
		QString id, name, host;
		int apiPort = 8088;
		QVector<Feed> feeds;
		qint64 seenMs = 0;
	};
	QUdpSocket *socket;
	QNetworkAccessManager *http;
	QVector<Network> nets;
	QVector<QPair<quint32, quint16>> queue; // addresses still to knock
	int scanLeft = 0;
	QHash<QString, quint16> asked; // found by the search: asked again every 3 s
	QVector<Peer> peers;
	QVector<Feed> cameras;
	bool cameraSearch = false;
};
