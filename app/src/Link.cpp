#include "Link.hpp"
#include "Engine.hpp"

#include <QDateTime>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>
#include <QUrlQuery>

#include <obs.hpp>

#include <algorithm>

namespace {

constexpr qint64 PeerTimeoutMs = 10000; // not heard for this long: off the list

LinkManager::Peer peerFrom(const QJsonObject &o, const QString &host)
{
	LinkManager::Peer p;
	p.id = o["id"].toString();
	p.name = o["name"].toString();
	p.host = host;
	p.api = o["api"].toInt(8088);
	for (const QJsonValue &v : o["outputs"].toArray())
		p.outputs << v.toString();
	for (const QJsonValue &v : o["buses"].toArray())
		p.buses.push_back(v.toInt());
	p.seenMs = QDateTime::currentMSecsSinceEpoch();
	return p;
}

} // namespace

LinkManager::LinkManager(Engine *engine_, QObject *parent) : QObject(parent), engine(engine_)
{
	current = this;
	ownId = QJsonDocument::fromJson(engine->linkInfo()).object()["id"].toString();
	http = new QNetworkAccessManager(this);
	socket = new QUdpSocket(this);
	if (!socket->bind(QHostAddress::AnyIPv4, Port, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
		blog(LOG_WARNING, "[obsMix Link] port %d busy: other obsMix will not be found here (%s)", Port,
		     socket->errorString().toUtf8().constData());
	connect(socket, &QUdpSocket::readyRead, this, &LinkManager::read);
	announceTimer = new QTimer(this);
	connect(announceTimer, &QTimer::timeout, this, &LinkManager::announce);
	announceTimer->start(2000);
	feedTimer = new QTimer(this);
	connect(feedTimer, &QTimer::timeout, this, &LinkManager::keepFeeds);
	feedTimer->start(4000);
	// A link input just added asks at once.
	connect(engine, &Engine::inputsChanged, this, [this] { QTimer::singleShot(100, this, &LinkManager::keepFeeds); });
	announce();
}

LinkManager::~LinkManager()
{
	if (current == this)
		current = nullptr;
}

void LinkManager::announce()
{
	const QByteArray packet = engine->linkInfo();
	for (const QNetworkInterface &nic : QNetworkInterface::allInterfaces()) {
		if (!(nic.flags() & QNetworkInterface::IsUp) || !(nic.flags() & QNetworkInterface::CanBroadcast))
			continue;
		for (const QNetworkAddressEntry &e : nic.addressEntries())
			if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.broadcast().isNull())
				socket->writeDatagram(packet, e.broadcast(), Port);
	}
	// Forget the ones gone quiet.
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	bool changed = false;
	for (auto it = found.begin(); it != found.end();) {
		if (now - it->seenMs > PeerTimeoutMs) {
			it = found.erase(it);
			changed = true;
		} else {
			++it;
		}
	}
	if (changed)
		emit peersChanged();
}

void LinkManager::read()
{
	// The selftest receives itself (one machine plays both sides).
	const bool self = qEnvironmentVariableIsSet("OBSMIX_LINK_SELF");
	bool changed = false;
	while (socket->hasPendingDatagrams()) {
		QByteArray data(int(socket->pendingDatagramSize()), Qt::Uninitialized);
		QHostAddress from;
		socket->readDatagram(data.data(), data.size(), &from);
		const QJsonObject o = QJsonDocument::fromJson(data).object();
		if (o["obsmix"].toString() != QLatin1String("link") || o["id"].toString().isEmpty())
			continue;
		if (o["id"].toString() == ownId && !self)
			continue;
		bool ok = false;
		const QHostAddress v4(from.toIPv4Address(&ok));
		const Peer p = peerFrom(o, ok ? v4.toString() : from.toString());
		const auto it = found.constFind(p.id);
		changed = changed || it == found.constEnd() || it->host != p.host || it->name != p.name || it->outputs != p.outputs ||
			  it->buses != p.buses;
		found.insert(p.id, p);
	}
	if (changed)
		emit peersChanged();
}

std::vector<LinkManager::Peer> LinkManager::peers() const
{
	std::vector<Peer> list(found.begin(), found.end());
	std::sort(list.begin(), list.end(), [](const Peer &a, const Peer &b) { return a.name.compare(b.name, Qt::CaseInsensitive) < 0; });
	return list;
}

void LinkManager::ask(const QString &host, int api)
{
	QNetworkRequest request(QUrl(QStringLiteral("http://%1:%2/api/link/info").arg(host).arg(api)));
	request.setTransferTimeout(4000);
	QNetworkReply *reply = http->get(request);
	QPointer<LinkManager> self(this);
	connect(reply, &QNetworkReply::finished, this, [self, reply, host] {
		reply->deleteLater();
		if (!self || reply->error() != QNetworkReply::NoError)
			return;
		const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
		if (o["obsmix"].toString() != QLatin1String("link"))
			return;
		const Peer p = peerFrom(o, host);
		self->found.insert(p.id, p);
		emit self->peersChanged();
	});
}

bool LinkManager::isLink(const Input *input)
{
	if (!input || input->type != InputType::Stream)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(input->source);
	OBSDataAutoRelease link = obs_data_get_obj(s, "obsmix_link");
	return link != nullptr;
}

// Each link input asks its feed again (starting it, or keeping it alive), at the address its obsMix has now.
void LinkManager::keepFeeds()
{
	for (const auto &owned : engine->inputs()) {
		Input *in = owned.get();
		if (!isLink(in))
			continue;
		OBSDataAutoRelease s = obs_source_get_settings(in->source);
		OBSDataAutoRelease link = obs_data_get_obj(s, "obsmix_link");
		const QString id = QString::fromUtf8(obs_data_get_string(link, "id"));
		QString host = QString::fromUtf8(obs_data_get_string(link, "host"));
		int api = int(obs_data_get_int(link, "api"));
		const auto peer = found.constFind(id);
		if (peer != found.constEnd() && (peer->host != host || peer->api != api)) {
			blog(LOG_INFO, "[obsMix Link] '%s' is now at %s", in->name.toUtf8().constData(), peer->host.toUtf8().constData());
			host = peer->host;
			api = peer->api;
			obs_data_set_string(link, "host", host.toUtf8().constData());
			obs_data_set_int(link, "api", api);
			OBSDataAutoRelease json = obs_data_get_obj(s, "obsmix_srt");
			SrtSettings srt = SrtSettings::fromJson(QJsonDocument::fromJson(QByteArray(obs_data_get_json(json))).object());
			srt.host = host;
			OBSDataAutoRelease newJson = obs_data_create_from_json(QJsonDocument(srt.toJson()).toJson(QJsonDocument::Compact).constData());
			OBSDataAutoRelease update = obs_data_create();
			obs_data_set_obj(update, "obsmix_link", link);
			obs_data_set_obj(update, "obsmix_srt", newJson);
			obs_source_update(in->source, update); // the SRT input calls the new address
		}
		QUrl url(QStringLiteral("http://%1:%2/api/link").arg(host).arg(api));
		QUrlQuery q;
		q.addQueryItem(QStringLiteral("output"), QString::number(obs_data_get_int(link, "output")));
		q.addQueryItem(QStringLiteral("audio"), QString::number(obs_data_get_int(link, "audio")));
		q.addQueryItem(QStringLiteral("kbps"), QString::number(obs_data_get_int(link, "kbps")));
		url.setQuery(q);
		QNetworkRequest request(url);
		request.setTransferTimeout(3500);
		QNetworkReply *reply = http->get(request);
		connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
	}
}
