#include "PtzBridge.hpp"

#include "PtzBridgeRelay.hpp"
#include "PtzBridgeScan.hpp"

#include <util/base.h>

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QThread>
#include <QTimer>
#include <QUrl>

#include <algorithm>

namespace {
constexpr int MaxNumber = 99;
constexpr int SearchMs = 30000, SearchFoundMs = 120000; // no camera answering / some are

qint64 now()
{
	return QDateTime::currentMSecsSinceEpoch();
}
} // namespace

bool PtzBridge::Camera::online() const
{
	return !address.isEmpty() && now() - heardAt < 5 * 60 * 1000;
}

PtzBridge::PtzBridge(QObject *parent, const QString &bind) : QObject(parent), testBind(bind)
{
	scanTimer = new QTimer(this);
	scanTimer->setSingleShot(true);
	connect(scanTimer, &QTimer::timeout, this, &PtzBridge::search);
	if (!testBind.isEmpty()) {
		on = true;
		start();
		return;
	}
	current = this;
	QSettings s;
	const QJsonArray saved = QJsonDocument::fromJson(s.value(QStringLiteral("ptzBridge/cameras")).toByteArray()).array();
	for (const QJsonValue &v : saved) {
		Camera c;
		c.number = v["number"].toInt();
		c.name = v["name"].toString();
		c.mac = v["mac"].toString();
		c.srtPort = v["srtPort"].toInt(c.srtPort);
		c.videoPort = v["videoPort"].toInt(c.videoPort);
		c.webRtcPort = v["webRtcPort"].toInt(c.webRtcPort);
		c.srtPassword = v["srtPassword"].toString();
		// Only a typed address is kept: at another venue the last one found may be somebody else's machine.
		c.address = v["address"].toString();
		c.manual = !c.address.isEmpty();
		if (c.number >= 1 && c.number <= MaxNumber && !find(c.number))
			list.push_back(c);
	}
	on = s.value(QStringLiteral("ptzBridge/enabled"), false).toBool();
	if (on)
		start();
}

PtzBridge::~PtzBridge()
{
	if (current == this)
		current = nullptr;
	stop();
}

void PtzBridge::setEnabled(bool enabled)
{
	if (enabled == on)
		return;
	on = enabled;
	if (testBind.isEmpty())
		QSettings().setValue(QStringLiteral("ptzBridge/enabled"), on);
	if (on)
		start();
	else
		stop();
	emit changed();
}

void PtzBridge::start()
{
	thread = new QThread;
	thread->setObjectName(QStringLiteral("obsMix PTZ bridge"));
	relay = new PtzBridgeRelay(testBind);
	relay->moveToThread(thread);
	connect(relay, &PtzBridgeRelay::state, this,
		[this](const QStringList &addresses, const QSet<QString> &failed, const QHash<QString, qint64> &heard) {
			if (!relay)
				return; // turned off meanwhile
			if (addresses != zeroTier)
				blog(LOG_INFO, "[ptz bridge] ZeroTier: %s",
				     addresses.isEmpty() ? "not found" : qUtf8Printable(addresses.join(QStringLiteral(", "))));
			if (failed != failedPorts && !failed.isEmpty())
				blog(LOG_WARNING, "[ptz bridge] %d port(s) taken on this computer", int(failed.size()));
			zeroTier = addresses;
			failedPorts = failed;
			for (Camera &c : list)
				c.heardAt = qMax(c.heardAt, heard.value(c.address));
			emit changed();
		});
	thread->start();
	QMetaObject::invokeMethod(relay, &PtzBridgeRelay::start, Qt::QueuedConnection);
	configure();
	if (testBind.isEmpty())
		search();
	blog(LOG_INFO, "[ptz bridge] on");
}

void PtzBridge::stop()
{
	scanTimer->stop();
	if (scan) {
		*scanCancel = true;
		scan->disconnect(this);
		scan->wait();
		delete scan;
		scan = nullptr;
	}
	if (thread) {
		// The sockets close on their own thread before it ends.
		QMetaObject::invokeMethod(relay, &PtzBridgeRelay::stop, Qt::BlockingQueuedConnection);
		thread->quit();
		thread->wait();
		delete relay;
		delete thread;
		relay = nullptr;
		thread = nullptr;
		blog(LOG_INFO, "[ptz bridge] off");
	}
	zeroTier.clear();
	failedPorts.clear();
	otherCameras.clear();
}

void PtzBridge::configure()
{
	if (!relay)
		return;
	QVector<PtzBridgeRelay::Target> targets;
	for (const Camera &c : std::as_const(list))
		targets.push_back({c.number, c.address, c.srtPort, c.videoPort, c.webRtcPort});
	QMetaObject::invokeMethod(relay, [r = relay, targets] { r->configure(targets); }, Qt::QueuedConnection);
}

void PtzBridge::save()
{
	if (!testBind.isEmpty())
		return;
	QJsonArray out;
	for (const Camera &c : std::as_const(list)) {
		QJsonObject o{{"number", c.number},       {"name", c.name},           {"mac", c.mac},
			      {"srtPort", c.srtPort},     {"videoPort", c.videoPort}, {"webRtcPort", c.webRtcPort}};
		if (!c.srtPassword.isEmpty())
			o["srtPassword"] = c.srtPassword;
		if (c.manual)
			o["address"] = c.address;
		out.append(o);
	}
	QSettings().setValue(QStringLiteral("ptzBridge/cameras"), QJsonDocument(out).toJson(QJsonDocument::Compact));
}

PtzBridge::Camera *PtzBridge::find(int number)
{
	for (Camera &c : list)
		if (c.number == number)
			return &c;
	return nullptr;
}

PtzBridge::Camera *PtzBridge::append(const QString &address, const QString &mac)
{
	int number = 1;
	while (find(number))
		number++;
	if (number > MaxNumber)
		return nullptr;
	Camera c;
	c.number = number;
	c.name = tr("Camera %1").arg(number);
	c.address = address;
	c.mac = mac;
	list.push_back(c);
	return &list.last();
}

void PtzBridge::search()
{
	if (scan || !relay)
		return;
	QSet<QString> busy; // in use now: not asked anything in the middle of the operation
	for (const Camera &c : std::as_const(list))
		if (now() - c.heardAt < 15000)
			busy.insert(c.address);
	scanCancel = std::make_shared<std::atomic_bool>(false);
	auto found = std::make_shared<QVector<Found>>();
	scan = QThread::create([busy, found, cancel = scanCancel] {
		*found = PtzBridgeScan::run(PtzBridgeScan::localNetworks(), busy, *cancel);
	});
	connect(scan, &QThread::finished, this, [this, found, busy] {
		scan->deleteLater();
		scan = nullptr;
		merge(*found, busy);
		const bool any = std::any_of(list.begin(), list.end(), [](const Camera &c) { return now() - c.heardAt < 180000; });
		scanTimer->start(any ? SearchFoundMs : SearchMs);
	});
	scan->start(QThread::LowPriority);
	emit changed();
}

void PtzBridge::merge(QVector<Found> found, const QSet<QString> &busy)
{
	std::sort(found.begin(), found.end(), [](const Found &a, const Found &b) {
		return QHostAddress(a.address).toIPv4Address() < QHostAddress(b.address).toIPv4Address();
	});
	QSet<int> used;
	for (const Camera &c : std::as_const(list))
		if (busy.contains(c.address))
			used.insert(c.number);
	auto match = [&](const Found &f) -> Camera * {
		Camera *byMac = nullptr, *byAddress = nullptr;
		for (Camera &c : list) {
			if (used.contains(c.number))
				continue;
			const bool same = c.address == f.address;
			if (!c.mac.isEmpty() && c.mac == f.mac) {
				if (same)
					return &c;
				byMac = &c;
			} else if (same && (c.mac.isEmpty() || f.mac.isEmpty())) {
				byAddress = &c;
			}
		}
		return byMac ? byMac : byAddress;
	};
	otherCameras.clear();
	for (const Found &f : std::as_const(found)) {
		Camera *c = match(f);
		if (!c && !f.visca) { // may well be the venue's security camera: only suggested
			otherCameras.push_back(f);
			continue;
		}
		if (!c)
			c = append(f.address, f.mac);
		if (!c)
			break;
		used.insert(c->number);
		if (c->mac.isEmpty())
			c->mac = f.mac;
		c->address = f.address;
		c->heardAt = now();
	}
	save();
	configure();
	emit changed();
}

bool PtzBridge::add(const QString &text, QString *error)
{
	const QHostAddress typed(text.trimmed());
	if (!PtzBridgeScan::isPrivate(typed)) {
		*error = tr("Type an address of the local network, such as 192.168.1.50.");
		return false;
	}
	const QString address = typed.toString();
	for (const Camera &c : std::as_const(list)) {
		if (c.address == address) {
			*error = tr("This address is already %1.").arg(c.name);
			return false;
		}
	}
	Camera *c = append(address, {});
	if (!c) {
		*error = tr("The bridge holds up to 99 cameras.");
		return false;
	}
	c->manual = true;
	otherCameras.removeIf([&](const Found &f) { return f.address == address; });
	save();
	configure();
	emit changed();
	return true;
}

bool PtzBridge::update(int number, const Camera &changedCamera, QString *error)
{
	Camera *c = find(number);
	if (!c)
		return false;
	const QByteArray password = changedCamera.srtPassword.toUtf8();
	if (!password.isEmpty() && (password.size() < 10 || password.size() > 79)) {
		*error = tr("An SRT password has 10 to 79 characters.");
		return false;
	}
	if (changedCamera.number != number) {
		if (changedCamera.number < 1 || changedCamera.number > MaxNumber)
			return false;
		if (Camera *other = find(changedCamera.number))
			other->number = number;
		c->number = changedCamera.number;
	}
	if (!changedCamera.name.trimmed().isEmpty())
		c->name = changedCamera.name.trimmed();
	c->srtPort = changedCamera.srtPort;
	c->videoPort = changedCamera.videoPort;
	c->webRtcPort = changedCamera.webRtcPort;
	c->srtPassword = changedCamera.srtPassword;
	save();
	configure();
	emit changed();
	return true;
}

void PtzBridge::remove(int number)
{
	list.removeIf([number](const Camera &c) { return c.number == number; });
	save();
	configure();
	emit changed();
}

QVector<PtzBridge::Line> PtzBridge::lines(const Camera &camera) const
{
	const QHash<QString, QString> names{{"visca-ip", tr("PTZ: VISCA over IP")},
					    {"visca-udp", tr("PTZ: VISCA over UDP")},
					    {"visca-tcp", tr("PTZ: VISCA over TCP")},
					    {"rtsp", tr("RTSP video")},
					    {"srt", tr("SRT video")},
					    {"web", tr("Web page")}};
	QVector<Line> out;
	if (zeroTier.isEmpty())
		return out;
	for (const PtzBridgeRelay::Service &s : PtzBridgeRelay::services()) {
		const QString id = QLatin1String(s.id);
		if (!names.contains(id) || (id == QLatin1String("srt") && !camera.srtPort))
			continue;
		const QString where = QStringLiteral("%1:%2").arg(zeroTier.first()).arg(PtzBridgeRelay::port(camera.number, s));
		QString shown = where;
		if (id == QLatin1String("web"))
			shown = QStringLiteral("http://") + where;
		if (id == QLatin1String("srt")) {
			shown = QStringLiteral("srt://%1?mode=caller").arg(where);
			if (!camera.srtPassword.isEmpty())
				shown += QStringLiteral("&passphrase=") + QString::fromLatin1(QUrl::toPercentEncoding(camera.srtPassword));
		}
		out.push_back({names.value(id), shown, failedPorts.contains(where)});
	}
	// Nothing to type on the other side: shown only when it cannot work.
	const QString video = QStringLiteral("%1:%2").arg(zeroTier.first()).arg(camera.videoPort);
	if (failedPorts.contains(video))
		out.push_back({tr("Web page's video"), video, true});
	return out;
}
