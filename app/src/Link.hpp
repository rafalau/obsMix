#pragma once

#include <QHash>
#include <QObject>
#include <QString>
#include <QStringList>

#include <vector>

class Engine;
class QNetworkAccessManager;
class QTimer;
class QUdpSocket;
struct Input;

// obsMix Link (docs/42): obsMix machines on the same network (a ZeroTier network, the local one) find each other
// and receive each other's Outputs over SRT with one click (Add Input > obsMix).
// - Each obsMix announces itself every 2 s by UDP broadcast on port 29799 (Engine::linkInfo: id, name, API port,
//   its Outputs, the buses that are on), on every IPv4 network; a ZeroTier network carries broadcasts like a
//   local one. Nothing goes to the internet.
// - Every link input (an SRT caller input with "obsmix_link" settings) asks the other side's /api/link every 4 s:
//   that starts the feed there and keeps it alive; when the other obsMix moved to another address (found again by
//   its id), the input follows it.
// All on the UI thread: small packets and asynchronous HTTP, nothing waits.
class LinkManager : public QObject {
	Q_OBJECT

public:
	struct Peer {
		QString id, name, host;
		int api = 8088;
		QStringList outputs;   // what each Output 1-4 shows
		std::vector<int> buses; // the buses that are on (1-7 = A-G)
		qint64 seenMs = 0;
	};

	LinkManager(Engine *engine, QObject *parent);
	~LinkManager() override;
	static LinkManager *instance() { return current; }

	std::vector<Peer> peers() const; // the obsMix found, by name
	// Asks an address typed by hand (no broadcast reaches it): the answer comes as peersChanged.
	void ask(const QString &host, int api = 8088);
	// An input receiving another obsMix (it has "obsmix_link" settings).
	static bool isLink(const Input *input);

	static constexpr quint16 Port = 29799; // far from the 9000s used by hand for SRT

signals:
	void peersChanged();

private:
	void announce();
	void read();
	void keepFeeds();

	static inline LinkManager *current = nullptr;
	Engine *engine;
	QUdpSocket *socket = nullptr;
	QNetworkAccessManager *http = nullptr;
	QTimer *announceTimer = nullptr, *feedTimer = nullptr;
	QHash<QString, Peer> found;
	QString ownId;
};
