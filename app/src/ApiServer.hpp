#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include <memory>

class Engine;
class QThread;

// The control API over the network (docs/15), the common switcher one: HTTP on port 8088
// (GET /api/?Function=Name&Input=..&Value=.., or /api for the state XML) and the TCP API on 8099
// (FUNCTION / XML / TALLY / ACTS / SUBSCRIBE / VERSION / QUIT, lines ending in \r\n).
// Sockets live on a thread of their own; each command is handed to the UI thread (queued, like a
// click) and the answer comes back queued: nothing ever waits on the other side.
// Settings: api/enabled (default on), api/httpPort, api/tcpPort.
class ApiServer : public QObject {
	Q_OBJECT

public:
	// Ports 0: the ones in Settings (the selftest gives its own, beside a running obsMix).
	explicit ApiServer(Engine *engine, QObject *parent = nullptr, quint16 httpPort = 0, quint16 tcpPort = 0);
	~ApiServer() override;

	static ApiServer *instance() { return current; } // the running one (Settings), or null
	// What it listens on, for the log / Settings ("HTTP 8088, TCP 8099", "busy", "off").
	QString status() const { return statusText; }
	quint16 httpPort() const { return listeningHttp; } // 0 while off
	// Settings changed (api/enabled, ports): listen again with them.
	void reconfigure();
	// A plugin's JSON (docs/47), served as-is at /api/plugin/<name> (any thread; read from memory, never waits).
	static void publish(const QString &name, const QByteArray &json);
	static QByteArray published(const QString &name); // empty = none

private:
	void start();
	void stop();
	static inline ApiServer *current = nullptr;

	void pushChanges(); // tally / activators to the TCP subscribers

	Engine *engine;
	quint16 fixedHttp = 0, fixedTcp = 0;
	quint16 listeningHttp = 0;
	QThread *thread = nullptr;
	class Worker;
	Worker *worker = nullptr;
	std::shared_ptr<bool> alive;
	QString statusText;
	QString lastTally;
	QHash<QString, QString> lastActs;
};
