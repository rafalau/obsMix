#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

#include <vector>

class Engine;
class QComboBox;
class QNetworkAccessManager;
class QTimer;
class QUdpSocket;
struct Input;

// obsMix Link (docs/42): obsMix machines on the same network (a ZeroTier network, the local one) find each other
// and receive each other's Outputs over SRT with one click (Add Input > obsMix).
// - Each obsMix announces itself every 2 s by UDP broadcast on port 29799 (Engine::linkInfo: id, name, API port,
//   its Outputs, the buses that are on), on every IPv4 network; a ZeroTier network carries broadcasts like a
//   local one. Nothing goes to the internet.
// - Every link input (an SRT Rendezvous input with "obsmix_link" settings) asks the other obsMix for its feed by
//   UDP: at once as an answer to each of its announcements, and every 4 s. That starts the feed there (an SRT
//   Rendezvous back to this one) and keeps it alive; when the other obsMix moved to another address (found again
//   by its id), the input follows it.
// Why not HTTP and a Caller / Listener: the Windows firewall of one side often blocks what comes in from the
// network (ZeroTier networks are "Public"). Answers to what a side sent itself pass, so every packet here is
// either sent to both sides at once (Rendezvous) or an answer: the announcements also go by unicast to every
// obsMix known, and requests go back to where announcements came from.
// All on the UI thread: small packets, nothing waits.
class LinkManager : public QObject {
	Q_OBJECT

public:
	struct Peer {
		QString id, name, host;
		int api = 8088;
		QStringList outputs;   // what each Output 1-4 shows
		std::vector<int> buses; // the buses that are on (1-7 = A-G)
		QJsonObject ptz;        // its PTZ bridge, when on: {"at": ZeroTier address, "cameras": [...]} (docs/49)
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
	// The Output, Sound and Quality lists of an obsMix (Add Input > obsMix and the input's settings): every bus,
	// the ones off over there marked.
	static void fillChoices(const Peer &peer, QComboBox *output, QComboBox *audio, QComboBox *quality);
	void refresh() { keepFeeds(); } // a link input changed: follow it and ask now

	static constexpr quint16 Port = 29799; // far from the 9000s used by hand for SRT

signals:
	void peersChanged();

private:
	void announce();
	void read();
	void keepFeeds();
	void askFeeds(const QString &peerId, const QString &host); // the link inputs of that obsMix ask for their feeds
	QStringList knownHosts() const;

	static inline LinkManager *current = nullptr;
	Engine *engine;
	QUdpSocket *socket = nullptr;
	QNetworkAccessManager *http = nullptr;
	QTimer *announceTimer = nullptr, *feedTimer = nullptr;
	QHash<QString, Peer> found;
	QHash<QString, qint64> askers; // host -> last time it asked for a feed (it hears our announcements by unicast)
	QString ownId;
};
