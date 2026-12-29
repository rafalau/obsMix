#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVector>

#include <atomic>
#include <memory>

class PtzBridgeRelay;
class QThread;
class QTimer;

// PTZ bridge (docs/49): the PTZ cameras of this network reached from far away through the ZeroTier network
// already on this computer, with no port opened on the router. Each camera has a number, and with it fixed
// ports on the ZeroTier address: 10000 + number * 100 + the service's own (PtzBridgeRelay.hpp).
// This object lives on the UI thread and only keeps the list; the sockets are on a thread of their own
// (PtzBridgeRelay) and the search on another (PtzBridgeScan). Settings: ptzBridge/enabled (default off),
// ptzBridge/cameras (of this computer, not of the project).
class PtzBridge : public QObject {
	Q_OBJECT

public:
	struct Camera {
		int number = 0;
		QString name;
		QString mac;     // the camera keeps its number by it, whatever its address is
		QString address; // where it is now; empty: not found on this network yet
		// As set in the camera; the usual ones until the operator changes them.
		int srtPort = 4578;    // 0: no SRT
		int videoPort = 30080; // where the camera's web page asks for its video (0: no such port)
		int webRtcPort = 8000; // where that video comes from
		QString srtPassword; // only for the link shown: SRT goes through still encrypted
		bool manual = false; // address typed by the operator
		qint64 heardAt = 0;  // ms since the epoch
		bool online() const;
	};
	struct Found { // by the search
		QString address, mac, name;
		bool visca = false;
	};
	struct Line { // an address to use from the other side
		QString service, address;
		bool failed = false; // its port is taken on this computer
	};

	// `bind`: the selftest's address, instead of ZeroTier's (no settings, no search).
	explicit PtzBridge(QObject *parent = nullptr, const QString &bind = {});
	~PtzBridge() override;
	static PtzBridge *instance() { return current; } // the running one, or null

	bool enabled() const { return on; }
	void setEnabled(bool enabled);
	const QVector<Camera> &cameras() const { return list; }
	const QVector<Found> &others() const { return otherCameras; } // ONVIF only: never bridged by themselves
	const QStringList &addresses() const { return zeroTier; }     // of this computer in ZeroTier
	bool searching() const { return scan != nullptr; }
	QVector<Line> lines(const Camera &camera) const;

	void search();
	bool add(const QString &address, QString *error);
	// `number`: the camera's number now; changing to a number in use swaps the two.
	bool update(int number, const Camera &changed, QString *error);
	void remove(int number);
	void merge(QVector<Found> found, const QSet<QString> &busy = {}); // public for the selftest

signals:
	void changed();

private:
	void start();
	void stop();
	void save();
	void configure();
	Camera *find(int number);
	Camera *append(const QString &address, const QString &mac);

	static inline PtzBridge *current = nullptr;
	const QString testBind;
	bool on = false;
	QVector<Camera> list;
	QVector<Found> otherCameras;
	QStringList zeroTier;
	QSet<QString> failedPorts; // "address:port"
	QThread *thread = nullptr;
	PtzBridgeRelay *relay = nullptr; // on `thread`
	QThread *scan = nullptr;
	std::shared_ptr<std::atomic_bool> scanCancel;
	QTimer *scanTimer = nullptr;
};
