#include "NetFinder.hpp"

#include "Onvif.hpp"

#include <QApplication>

#include <algorithm>
#include <memory>
#include <QDateTime>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QTcpSocket>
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
	http = new QNetworkAccessManager(this);
	socket = new QUdpSocket(this);
	socket->bind(QHostAddress::AnyIPv4, LinkPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint);
	connect(socket, &QUdpSocket::readyRead, this, &NetFinder::read);
	// An obsMix that closed stops announcing: forget it even when nothing else is heard.
	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, [this] {
		for (auto it = asked.constBegin(); it != asked.constEnd(); ++it)
			askInfo(it.key(), it.value());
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
		bool ok = false;
		const QHostAddress v4(from.toIPv4Address(&ok));
		changed = accept(QJsonDocument::fromJson(data).object(), ok ? v4.toString() : from.toString()) || changed;
	}
	if (prune() || changed)
		emit feedsChanged();
}

// One obsMix's announcement (broadcast) or answer (/api/link/info, from the search): true when the list changed.
bool NetFinder::accept(const QJsonObject &o, const QString &from)
{
	if (o[QStringLiteral("obsmix")].toString() != QLatin1String("link"))
		return false;
	Peer p;
	p.id = o[QStringLiteral("id")].toString();
	p.host = from;
	// The obsMix on this computer is heard once per network card: it is 127.0.0.1.
	if (QNetworkInterface::allAddresses().contains(QHostAddress(from)))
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
	// One line per obsMix (its id): heard on the local network and on ZeroTier, the address already in use stays
	// while it is still heard (as obsMix Link does).
	auto it = std::find_if(peers.begin(), peers.end(), [&](const Peer &q) { return !p.id.isEmpty() ? q.id == p.id : q.host == p.host; });
	if (it != peers.end() && it->host != p.host && p.host != QLatin1String("127.0.0.1") && p.seenMs - it->seenMs < 6000) {
		it->seenMs = p.seenMs;
		return false;
	}
	if (it == peers.end()) {
		peers.append(p);
		return true;
	}
	bool same = it->host == p.host && it->feeds.size() == p.feeds.size() && it->name == p.name && it->apiPort == p.apiPort;
	for (int i = 0; same && i < p.feeds.size(); i++)
		same = it->feeds[i].url == p.feeds[i].url && it->feeds[i].label == p.feeds[i].label;
	*it = p;
	return !same;
}

bool NetFinder::inRange(const QString &host, const QString &range)
{
	return QHostAddress(host).isInSubnet(QHostAddress::parseSubnet(range));
}

QVector<NetFinder::Network> NetFinder::networks() const
{
	return nets;
}

// Every network this computer is on (local, ZeroTier, VPN...): ask each address for obsMix's API, so an obsMix shows
// even where broadcast does not pass (ZeroTier networks that block it, routed VPNs). A quick TCP knock first
// (0.8 s, 96 at a time), then /api/link/info on the ones that answer. Asynchronous, nothing blocks.
void NetFinder::searchNetworks(int extraPort)
{
	if (scanLeft > 0)
		return;
	nets.clear();
	queue.clear();
	QList<quint16> ports{8088};
	if (extraPort > 0 && extraPort != 8088)
		ports << quint16(extraPort);
	for (const QNetworkInterface &nic : QNetworkInterface::allInterfaces()) {
		if (!(nic.flags() & QNetworkInterface::IsUp) || (nic.flags() & QNetworkInterface::IsLoopBack))
			continue;
		// Windows' own virtual switches (WSL, Hyper-V) and Docker bridges lead to no other computer.
		const QString card = nic.humanReadableName();
		if (card.startsWith(QLatin1String("vEthernet")) || nic.name().startsWith(QLatin1String("docker")) ||
		    nic.name().startsWith(QLatin1String("br-")) || nic.name().startsWith(QLatin1String("virbr")))
			continue;
		for (const QNetworkAddressEntry &e : nic.addressEntries()) {
			if (e.ip().protocol() != QAbstractSocket::IPv4Protocol || e.ip().isLinkLocal())
				continue;
			Network n;
			n.name = nic.humanReadableName();
			const QString lower = (n.name + nic.name()).toLower();
			n.zeroTier = lower.contains(QLatin1String("zerotier")) || nic.name().startsWith(QLatin1String("zt"));
			n.address = e.ip().toString();
			// Big networks (ZeroTier /16): only this computer's /24, or the search would take minutes.
			const int prefix = e.prefixLength() >= 22 ? e.prefixLength() : 24;
			if (prefix > 30)
				continue;
			const quint32 mask = prefix == 0 ? 0 : 0xFFFFFFFFu << (32 - prefix);
			const quint32 base = e.ip().toIPv4Address() & mask;
			n.range = QStringLiteral("%1/%2").arg(QHostAddress(base).toString()).arg(prefix);
			nets.append(n);
			const quint32 own = e.ip().toIPv4Address();
			for (quint32 h = base + 1; h < base + ~mask; h++)
				if (h != own)
					for (quint16 port : ports)
						queue.append({h, port});
		}
	}
	scanLeft = int(queue.size());
	emit feedsChanged();
	for (int i = 0; i < 96 && !queue.isEmpty(); i++)
		knock();
	if (scanLeft == 0)
		emit feedsChanged();
}

void NetFinder::knock()
{
	if (queue.isEmpty())
		return;
	const auto [host, port] = queue.takeFirst();
	auto *tcp = new QTcpSocket(this);
	auto done = std::make_shared<bool>(false);
	auto finish = [this, tcp, done](bool open, const QString &address, quint16 apiPort) {
		if (*done)
			return;
		*done = true;
		tcp->abort();
		tcp->deleteLater();
		if (open)
			askInfo(address, apiPort);
		if (--scanLeft == 0)
			emit feedsChanged();
		knock();
	};
	const QString address = QHostAddress(host).toString();
	connect(tcp, &QTcpSocket::connected, this, [finish, address, port] { finish(true, address, port); });
	connect(tcp, &QTcpSocket::errorOccurred, this, [finish, address, port] { finish(false, address, port); });
	QTimer::singleShot(800, tcp, [finish, address, port] { finish(false, address, port); });
	tcp->connectToHost(QHostAddress(host), port);
}

void NetFinder::askInfo(const QString &host, quint16 port)
{
	QNetworkRequest request(QUrl(QStringLiteral("http://%1:%2/api/link/info").arg(host).arg(port)));
	request.setTransferTimeout(3000);
	QNetworkReply *reply = http->get(request);
	connect(reply, &QNetworkReply::finished, this, [this, reply, host] {
		reply->deleteLater();
		if (reply->error() != QNetworkReply::NoError)
			return;
		const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
		if (o[QStringLiteral("obsmix")].toString() != QLatin1String("link"))
			return;
		// Found by asking: keep asking it, it may never be heard by broadcast.
		const quint16 api = quint16(o[QStringLiteral("api")].toInt(8088));
		if (!asked.contains(host))
			asked.insert(host, api);
		if (accept(o, host))
			emit feedsChanged();
	});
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
