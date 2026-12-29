#include "Link.hpp"
#include "Engine.hpp"
#include "AudioEngine.hpp"

#include <QComboBox>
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
	p.ptz = o["ptz"].toObject();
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
	// And to each obsMix known: its firewall lets in what answers this.
	for (const QString &host : knownHosts())
		socket->writeDatagram(packet, QHostAddress(host), Port);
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
		const QString kind = o["obsmix"].toString(), id = o["id"].toString();
		if (id.isEmpty() || (id == ownId && !self))
			continue;
		bool ok = false;
		const QHostAddress v4(from.toIPv4Address(&ok));
		const QString host = ok ? v4.toString() : from.toString();
		if (kind == QLatin1String("linkwant")) {
			// Another obsMix asks for our Outputs (its input calls back by Rendezvous).
			if (o["to"].toString() != ownId)
				continue;
			askers.insert(host, QDateTime::currentMSecsSinceEpoch());
			for (const QJsonValue &v : o["wants"].toArray()) {
				const QJsonObject w = v.toObject();
				engine->linkFeed(id, host, w["output"].toInt(), w["audio"].toInt(), w["kbps"].toInt(4000));
			}
			continue;
		}
		if (kind != QLatin1String("link"))
			continue;
		const Peer p = peerFrom(o, host);
		const auto it = found.constFind(p.id);
		// The same obsMix heard by another network (local and ZeroTier): keep the address in use while it is heard.
		if (it != found.constEnd() && it->host != p.host && p.seenMs - it->seenMs < 6000)
			continue;
		changed = changed || it == found.constEnd() || it->host != p.host || it->name != p.name || it->outputs != p.outputs ||
			  it->buses != p.buses || it->ptz != p.ptz;
		found.insert(p.id, p);
		askFeeds(p.id, host); // at once: the answer to its announcement passes its firewall
	}
	if (changed)
		emit peersChanged();
}

QStringList LinkManager::knownHosts() const
{
	QStringList hosts;
	for (const Peer &p : found)
		hosts << p.host;
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	for (auto it = askers.constBegin(); it != askers.constEnd(); ++it)
		if (now - it.value() < 60000)
			hosts << it.key();
	for (const auto &owned : engine->inputs())
		if (isLink(owned.get())) {
			OBSDataAutoRelease s = obs_source_get_settings(owned->source);
			OBSDataAutoRelease link = obs_data_get_obj(s, "obsmix_link");
			hosts << QString::fromUtf8(obs_data_get_string(link, "host"));
		}
	hosts.removeDuplicates();
	hosts.removeAll(QString());
	return hosts;
}

// Only the inputs that call that obsMix at that address (its answers come from where the request went).
void LinkManager::askFeeds(const QString &peerId, const QString &host)
{
	QJsonArray wants;
	for (const auto &owned : engine->inputs()) {
		if (!isLink(owned.get()))
			continue;
		OBSDataAutoRelease s = obs_source_get_settings(owned->source);
		OBSDataAutoRelease link = obs_data_get_obj(s, "obsmix_link");
		if (QString::fromUtf8(obs_data_get_string(link, "id")) != peerId ||
		    QString::fromUtf8(obs_data_get_string(link, "host")) != host)
			continue;
		wants.append(QJsonObject{{"output", int(obs_data_get_int(link, "output"))},
					 {"audio", int(obs_data_get_int(link, "audio"))},
					 {"kbps", int(obs_data_get_int(link, "kbps"))}});
	}
	if (wants.isEmpty())
		return;
	const QJsonObject o{{"obsmix", "linkwant"}, {"v", 2}, {"id", ownId}, {"to", peerId}, {"wants", wants}};
	socket->writeDatagram(QJsonDocument(o).toJson(QJsonDocument::Compact), QHostAddress(host), Port);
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

void LinkManager::fillChoices(const Peer &peer, QComboBox *output, QComboBox *audio, QComboBox *quality)
{
	output->clear();
	audio->clear();
	quality->clear();
	for (int i = 0; i < NetOutputSettings::Count; i++) {
		const QString shows = peer.outputs.value(i);
		output->addItem(shows.isEmpty() ? tr("Output %1").arg(i + 1) : tr("Output %1 - %2").arg(i + 1).arg(shows), i + 1);
	}
	audio->addItem(tr("Master"), 0);
	for (int b = 1; b <= AudioEngine::BusCount; b++) {
		const bool on = peer.id.isEmpty() || std::find(peer.buses.begin(), peer.buses.end(), b) != peer.buses.end();
		audio->addItem(on ? tr("Bus %1").arg(QChar('A' + b - 1)) : tr("Bus %1 (off over there)").arg(QChar('A' + b - 1)), b);
	}
	for (int kbps : {2500, 4000, 6000, 8000})
		quality->addItem(tr("%1 Mbps").arg(kbps / 1000.0), kbps);
	quality->setCurrentIndex(1);
}

bool LinkManager::isLink(const Input *input)
{
	if (!input || input->type != InputType::Stream)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(input->source);
	OBSDataAutoRelease link = obs_data_get_obj(s, "obsmix_link");
	return link != nullptr;
}

// Each link input asks its feed again (starting it, or keeping it alive), at the address its obsMix has now; its
// SRT is set as the Link wants it (inputs made by an older obsMix were Callers).
void LinkManager::keepFeeds()
{
	QHash<QString, QString> peers; // id -> host to ask
	for (const auto &owned : engine->inputs()) {
		Input *in = owned.get();
		if (!isLink(in))
			continue;
		OBSDataAutoRelease s = obs_source_get_settings(in->source);
		OBSDataAutoRelease link = obs_data_get_obj(s, "obsmix_link");
		const QString id = QString::fromUtf8(obs_data_get_string(link, "id"));
		QString host = QString::fromUtf8(obs_data_get_string(link, "host"));
		const int output = int(obs_data_get_int(link, "output")), audio = int(obs_data_get_int(link, "audio"));
		const auto peer = found.constFind(id);
		if (peer != found.constEnd() && peer->host != host) {
			blog(LOG_INFO, "[obsMix Link] '%s' is now at %s", in->name.toUtf8().constData(), peer->host.toUtf8().constData());
			host = peer->host;
			obs_data_set_string(link, "host", host.toUtf8().constData());
			obs_data_set_int(link, "api", peer->api);
		}
		OBSDataAutoRelease json = obs_data_get_obj(s, "obsmix_srt");
		const QJsonObject now = QJsonDocument::fromJson(QByteArray(obs_data_get_json(json))).object();
		SrtSettings srt = SrtSettings::fromJson(now);
		const SrtSettings want = Engine::linkInputSrt(host, output, audio);
		if (srt.mode != want.mode || srt.host != want.host || srt.port != want.port || srt.localPort != want.localPort ||
		    srt.latencyMs != want.latencyMs) {
			srt.mode = want.mode;
			srt.host = want.host;
			srt.port = want.port;
			srt.localPort = want.localPort;
			srt.latencyMs = want.latencyMs;
			OBSDataAutoRelease newJson = obs_data_create_from_json(QJsonDocument(srt.toJson()).toJson(QJsonDocument::Compact).constData());
			OBSDataAutoRelease update = obs_data_create();
			obs_data_set_obj(update, "obsmix_link", link);
			obs_data_set_obj(update, "obsmix_srt", newJson);
			obs_source_update(in->source, update); // the SRT input calls the new address / the new way
		}
		peers.insert(id, host);
	}
	for (auto it = peers.constBegin(); it != peers.constEnd(); ++it)
		askFeeds(it.key(), it.value());
}
