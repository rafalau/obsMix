#include "NetFinder.hpp"

#include "Onvif.hpp"

#include <QApplication>
#include <QDateTime>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkInterface>
#include <QTimer>
#include <QUdpSocket>

namespace {
constexpr quint16 LinkPort = 29799;  // obsMix Link (app/src/Link.hpp)
constexpr qint64 ForgetMs = 10000;   // obsMix announces every 2 s
} // namespace

NetFinder *NetFinder::instance()
{
	static NetFinder *finder = new NetFinder(qApp);
	return finder;
}

NetFinder::NetFinder(QObject *parent) : QObject(parent)
{
	socket = new QUdpSocket(this);
	socket->bind(QHostAddress::AnyIPv4, LinkPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
	connect(socket, &QUdpSocket::readyRead, this, &NetFinder::read);
	// An obsMix that closed stops announcing: forget it even when nothing else is heard.
	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, [this] {
		if (prune())
			emit feedsChanged();
	});
	timer->start(3000);
}

void NetFinder::read()
{
	bool changed = false;
	while (socket->hasPendingDatagrams()) {
		QByteArray data(int(socket->pendingDatagramSize()), Qt::Uninitialized);
		QHostAddress from;
		socket->readDatagram(data.data(), data.size(), &from);
		const QJsonObject o = QJsonDocument::fromJson(data).object();
		if (o[QStringLiteral("obsmix")].toString() != QLatin1String("link"))
			continue;
		bool ok = false;
		const QHostAddress v4(from.toIPv4Address(&ok));
		Peer p;
		p.id = o[QStringLiteral("id")].toString();
		p.host = ok ? v4.toString() : from.toString();
		// The obsMix on this computer is heard once per network card: it is 127.0.0.1.
		if (QNetworkInterface::allAddresses().contains(ok ? v4 : from))
			p.host = QStringLiteral("127.0.0.1");
		p.name = o[QStringLiteral("name")].toString();
		p.seenMs = QDateTime::currentMSecsSinceEpoch();
		p.apiPort = o[QStringLiteral("api")].toInt(8088);
		const int port = o[QStringLiteral("rtsp")].toInt(8554);
		const QJsonArray shows = o[QStringLiteral("outputs")].toArray();
		for (const QJsonValue &v : o[QStringLiteral("rtspOutputs")].toArray()) {
			const int n = v.toInt();
			const QString what = shows.size() >= n ? shows[n - 1].toString() : QString();
			p.feeds.append({tr("%1 - Output %2%3").arg(p.name).arg(n).arg(what.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(what)),
					QStringLiteral("rtsp://%1:%2/output%3").arg(p.host).arg(port).arg(n)});
		}
		// One line per obsMix (its id): heard on the local network and on ZeroTier, the address already in
		// use stays while it is still heard (as obsMix Link does).
		auto it = std::find_if(peers.begin(), peers.end(), [&](const Peer &q) { return !p.id.isEmpty() ? q.id == p.id : q.host == p.host; });
		if (it != peers.end() && it->host != p.host && p.host != QLatin1String("127.0.0.1") && p.seenMs - it->seenMs < 6000) {
			it->seenMs = p.seenMs;
			continue;
		}
		if (it == peers.end()) {
			peers.append(p);
			changed = true;
		} else {
			bool same = it->feeds.size() == p.feeds.size() && it->name == p.name && it->apiPort == p.apiPort;
			for (int i = 0; same && i < p.feeds.size(); i++)
				same = it->feeds[i].url == p.feeds[i].url && it->feeds[i].label == p.feeds[i].label;
			changed = changed || !same || it->host != p.host;
			*it = p;
		}
	}
	if (prune() || changed)
		emit feedsChanged();
}

bool NetFinder::prune()
{
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	const auto gone = std::remove_if(peers.begin(), peers.end(), [now](const Peer &q) { return now - q.seenMs > ForgetMs; });
	if (gone == peers.end())
		return false;
	peers.erase(gone, peers.end());
	return true;
}

QVector<NetFinder::ObsMix> NetFinder::obsMixes() const
{
	QVector<ObsMix> all;
	for (const Peer &p : peers)
		all.append({p.name, p.host, p.apiPort});
	return all;
}

QString NetFinder::nameOf(const QString &host) const
{
	for (const Peer &p : peers)
		if (p.host == host)
			return p.name;
	return {};
}

QVector<NetFinder::Feed> NetFinder::rtspFeeds() const
{
	QVector<Feed> all;
	for (const Peer &p : peers)
		all += p.feeds;
	all += cameras;
	return all;
}

void NetFinder::searchCameras()
{
	if (cameraSearch)
		return;
	cameraSearch = true;
	emit feedsChanged();
	Onvif::discover(QString(), QString(), this, [this](const QVector<Onvif::Camera> &found) {
		cameras.clear();
		for (const Onvif::Camera &c : found)
			for (const Onvif::Camera::Stream &st : c.streams)
				cameras.append({QStringLiteral("%1 (%2) - %3").arg(c.name, c.address, st.profile), st.url});
		cameraSearch = false;
		emit feedsChanged();
	});
}
