#include "PtzManager.hpp"

#include "Engine.hpp"
#include "Ndi.hpp"
#include "NdiRuntime.hpp"
#include "PtzBridgeRelay.hpp"
#include "PtzView.hpp"

#include <QBuffer>
#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QThread>
#include <QTimer>
#include <QUuid>

#include <iterator>
#include <thread>

namespace {

constexpr const char *PositionsKey = "obsmix_ptz_positions"; // {"moveOnAir": bool, "list": [...]}

QJsonObject objectSetting(obs_source_t *source, const char *name)
{
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	OBSDataAutoRelease obj = obs_data_get_obj(settings, name);
	const char *json = obj ? obs_data_get_json(obj) : nullptr;
	return json ? QJsonDocument::fromJson(QByteArray(json)).object() : QJsonObject();
}

// Kept in the source's own settings (saved with the project), without calling its update.
void setObjectSetting(obs_source_t *source, const char *name, const QJsonObject &value)
{
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	OBSDataAutoRelease obj = obs_data_create_from_json(QJsonDocument(value).toJson(QJsonDocument::Compact).constData());
	obs_data_set_obj(settings, name, obj);
}

QString stringSetting(obs_source_t *source, const char *name)
{
	OBSDataAutoRelease settings = obs_source_get_settings(source);
	return QString::fromUtf8(obs_data_get_string(settings, name));
}

QJsonObject positionToJson(const PtzManager::SavedPosition &p)
{
	QJsonObject o;
	o["id"] = p.id;
	o["name"] = p.name;
	o["position"] = p.position.toJson();
	o["picture"] = QString::fromLatin1(p.picture.toBase64());
	return o;
}

PtzManager::SavedPosition positionFromJson(const QJsonObject &o)
{
	PtzManager::SavedPosition p;
	p.id = o["id"].toString();
	p.name = o["name"].toString();
	p.position = Ptz::Position::fromJson(o["position"].toObject());
	p.picture = QByteArray::fromBase64(o["picture"].toString().toLatin1());
	return p;
}

} // namespace

std::unique_ptr<Ptz::Camera> PtzManager::makeCamera(const Ptz::Settings &settings)
{
	return std::make_unique<Ptz::Camera>(thread, settings, nullptr);
}

PtzManager::PtzManager(Engine *engine_) : QObject(engine_), engine(engine_)
{
	thread = new QThread(this);
	thread->setObjectName(QStringLiteral("obsmix-ptz"));
	thread->start();
	connect(engine, &Engine::inputsChanged, this, &PtzManager::sync);
	connect(engine, &Engine::stateChanged, this, &PtzManager::followSwitcher);
	connect(engine, &Engine::inputAboutToBeRemoved, this, [this](Input *removed) {
		if (snapper)
			PtzView::setCamera(snapper, nullptr); // never holds on to a source that goes
		cameras.erase(removed->key);
		atPosition.remove(removed->key);
		emit changed();
	});
}

PtzManager::~PtzManager()
{
	for (auto &[key, camera] : cameras)
		camera->stop();
	cameras.clear();
	thread->quit();
	thread->wait(); // shutdown only: the PTZ thread never blocks
	obs_source_release(snapper);
}

Ptz::Settings PtzManager::settings(const Input *input) const
{
	if (!input || input->type == InputType::Ptz)
		return {};
	return Ptz::Settings::fromJson(objectSetting(input->source, "obsmix_ptz"));
}

void PtzManager::setSettings(Input *input, const Ptz::Settings &s)
{
	if (!input || input->type == InputType::Ptz)
		return;
	setObjectSetting(input->source, "obsmix_ptz", s.toJson());
	auto it = cameras.find(input->key);
	if (s.protocol == Ptz::Protocol::None) {
		if (it != cameras.end())
			cameras.erase(it);
	} else if (it != cameras.end()) {
		it->second->setSettings(s, input->source);
	} else {
		auto camera = std::make_unique<Ptz::Camera>(thread, s, input->source);
		connect(camera.get(), &Ptz::Camera::stateChanged, this, &PtzManager::changed);
		cameras[input->key] = std::move(camera);
		followSwitcher(); // tally
	}
	emit changed();
}

Ptz::Camera *PtzManager::camera(const Input *input) const
{
	if (!input)
		return nullptr;
	auto it = cameras.find(input->key);
	return it != cameras.end() ? it->second.get() : nullptr;
}

QString PtzManager::suggestedHost(const Input *input) const
{
	if (!input || input->type != InputType::NDI)
		return {};
	return Ndi::hostOf(stringSetting(input->source, "ndi_name"));
}

Input *PtzManager::inputByKey(const QString &key) const
{
	for (const auto &in : engine->inputs())
		if (in->key == key)
			return in.get();
	return nullptr;
}

void PtzManager::autoConnect(Input *input)
{
	if (!input || settings(input).protocol != Ptz::Protocol::None)
		return;
	if (input->type == InputType::NDI)
		ndiThenVisca(input->key, 16); // VISCA first, as for RTSP: NDI's PTZ moves less precisely
	else if (input->type == InputType::Rtsp) {
		OBSDataAutoRelease s = obs_source_get_settings(input->source);
		probeVisca(input->key, stringSetting(input->source, "rtsp_host"), 0,
			   PtzBridgeRelay::cameraOfPort(int(obs_data_get_int(s, "rtsp_port")), "rtsp"));
	} else if (input->type == InputType::Stream) {
		// An SRT camera called directly (Listener on the camera) or through a PTZ bridge.
		OBSDataAutoRelease s = obs_source_get_settings(input->source);
		OBSDataAutoRelease json = obs_data_get_obj(s, "obsmix_srt");
		const SrtSettings srt =
			SrtSettings::fromJson(QJsonDocument::fromJson(QByteArray(json ? obs_data_get_json(json) : "{}")).object());
		if (srt.mode == SrtSettings::Mode::Caller && !srt.host.isEmpty())
			probeVisca(input->key, srt.host, 0, PtzBridgeRelay::cameraOfPort(srt.port, "srt"));
	}
}

QUrl PtzManager::webPage(const QString &host, int bridgeCamera)
{
	if (host.isEmpty())
		return {};
	QUrl url;
	url.setScheme(QStringLiteral("http"));
	url.setHost(host);
	if (bridgeCamera)
		url.setPort(PtzBridgeRelay::portOf(bridgeCamera, "web"));
	return url;
}

QUrl PtzManager::webPage(const Input *input) const
{
	if (!input)
		return {};
	const Ptz::Settings s = settings(input);
	if (s.protocol == Ptz::Protocol::None)
		return {};
	if (s.protocol == Ptz::Protocol::Ndi)
		return webPage(suggestedHost(input), 0);
	int bridgeCamera = 0;
	for (const char *service : {"visca-ip", "visca-tcp", "visca-udp"})
		if (!bridgeCamera)
			bridgeCamera = PtzBridgeRelay::cameraOfPort(s.port, service);
	return webPage(s.host, bridgeCamera);
}

void PtzManager::waitForNdiPtz(const QString &key, int triesLeft)
{
	Input *input = inputByKey(key);
	if (!input || settings(input).protocol != Ptz::Protocol::None)
		return; // removed, or the operator set PTZ meanwhile
	if (Ndi::ptzSupported(input->source)) {
		Ptz::Settings s;
		s.protocol = Ptz::Protocol::Ndi;
		setSettings(input, s);
		blog(LOG_INFO, "[obsMix PTZ] '%s': NDI PTZ connected by itself", input->name.toUtf8().constData());
		return;
	}
	if (triesLeft > 0)
		QTimer::singleShot(500, this, [this, key, triesLeft] { waitForNdiPtz(key, triesLeft - 1); });
}

void PtzManager::ndiThenVisca(const QString &key, int triesLeft)
{
	Input *input = inputByKey(key);
	if (!input || settings(input).protocol != Ptz::Protocol::None)
		return;
	// The sender's address comes from NDI's discovery, which may need a moment.
	const QString host = suggestedHost(input);
	if (!host.isEmpty())
		probeVisca(key, host, 0, 0, true);
	else if (triesLeft > 0)
		QTimer::singleShot(500, this, [this, key, triesLeft] { ndiThenVisca(key, triesLeft - 1); });
	else
		waitForNdiPtz(key, 16); // address unknown: NDI's own PTZ
}

void PtzManager::probeVisca(const QString &key, const QString &host, int step, int bridgeCamera, bool ndiAfter)
{
	static constexpr Ptz::Protocol order[] = {Ptz::Protocol::ViscaSony, Ptz::Protocol::ViscaTcp, Ptz::Protocol::ViscaUdp};
	static constexpr const char *bridgeService[] = {"visca-ip", "visca-tcp", "visca-udp"}; // the same order
	probes.erase(key);
	Input *input = inputByKey(key);
	if (!input || settings(input).protocol != Ptz::Protocol::None)
		return;
	if (host.isEmpty() || step >= int(std::size(order))) {
		if (ndiAfter)
			waitForNdiPtz(key, 16); // no VISCA answer: the NDI input's own PTZ, if it has one
		return;
	}
	Ptz::Settings s;
	s.protocol = order[step];
	s.host = host;
	s.port = bridgeCamera ? PtzBridgeRelay::portOf(bridgeCamera, bridgeService[step]) : Ptz::defaultPort(s.protocol);
	auto probe = makeCamera(s);
	Ptz::Camera *camera = probe.get();
	// One answer settles it; no answer (or still connecting after 3 s) tries the next protocol.
	auto settled = std::make_shared<bool>(false);
	auto settle = [this, key, host, step, bridgeCamera, ndiAfter, s, settled](bool found) {
		if (*settled)
			return;
		*settled = true;
		QTimer::singleShot(0, this, [this, key, host, step, bridgeCamera, ndiAfter, s, found] {
			probes.erase(key);
			Input *in = inputByKey(key);
			if (!in || settings(in).protocol != Ptz::Protocol::None)
				return;
			if (found) {
				setSettings(in, s);
				blog(LOG_INFO, "[obsMix PTZ] '%s': %s at %s connected by itself", in->name.toUtf8().constData(),
				     Ptz::protocolName(s.protocol).toUtf8().constData(), host.toUtf8().constData());
			} else {
				probeVisca(key, host, step + 1, bridgeCamera, ndiAfter);
			}
		});
	};
	connect(camera, &Ptz::Camera::stateChanged, this, [camera, settle] {
		if (camera->state() == Ptz::Camera::State::Connected)
			settle(true);
		else if (camera->state() == Ptz::Camera::State::NoAnswer)
			settle(false);
	});
	QTimer::singleShot(3000, camera, [settle] { settle(false); });
	probes[key] = std::move(probe);
}

void PtzManager::sync()
{
	QHash<QString, Input *> byKey;
	for (const auto &in : engine->inputs())
		byKey.insert(in->key, in.get());
	// Inputs with PTZ switched on get their camera (a project that was just opened, a clone...).
	for (const auto &in : engine->inputs()) {
		if (in->type == InputType::Ptz || cameras.count(in->key))
			continue;
		const Ptz::Settings s = settings(in.get());
		if (s.protocol == Ptz::Protocol::None)
			continue;
		auto camera = std::make_unique<Ptz::Camera>(thread, s, in->source);
		connect(camera.get(), &Ptz::Camera::stateChanged, this, &PtzManager::changed);
		cameras[in->key] = std::move(camera);
	}
	for (auto it = cameras.begin(); it != cameras.end();)
		it = byKey.contains(it->first) ? std::next(it) : cameras.erase(it);
	// Positions as inputs (older projects): into their camera's list, once the inputs settled.
	for (const auto &in : engine->inputs())
		if (in->type == InputType::Ptz && !migrating) {
			migrating = true;
			QTimer::singleShot(0, this, &PtzManager::migrateOldPositions);
			break;
		}
	followSwitcher();
	emit changed();
}

void PtzManager::migrateOldPositions()
{
	migrating = false;
	QHash<QString, Input *> byKey;
	for (const auto &in : engine->inputs())
		byKey.insert(in->key, in.get());
	QList<Input *> done;
	for (const auto &in : engine->inputs()) {
		if (in->type != InputType::Ptz)
			continue;
		Input *cam = byKey.value(stringSetting(in->source, "ptz_camera"));
		if (!cam)
			continue; // its camera is not in the project: left as it is
		SavedPosition p;
		p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		p.name = in->name;
		if (p.name.startsWith(cam->name + QStringLiteral(" - ")))
			p.name = p.name.mid(cam->name.size() + 3); // "Camera - PTZ 1" -> "PTZ 1"
		p.position = Ptz::Position::fromJson(objectSetting(in->source, "ptz_position"));
		p.picture = QByteArray::fromBase64(stringSetting(in->source, "ptz_snapshot").toLatin1());
		QJsonObject json = positionsJson(cam);
		QJsonArray list = json["list"].toArray();
		list.append(positionToJson(p));
		json["list"] = list;
		setPositionsJson(cam, json);
		done << in.get();
		blog(LOG_INFO, "[obsMix PTZ] position input '%s' is now a saved position of '%s'", in->name.toUtf8().constData(),
		     cam->name.toUtf8().constData());
	}
	for (Input *in : done)
		engine->removeInput(in);
}

bool PtzManager::cameraOnAir(const Input *cameraInput) const
{
	return cameraInput && engine->isOnAir(cameraInput);
}

void PtzManager::followSwitcher()
{
	for (const auto &in : engine->inputs())
		if (Ptz::Camera *camera = this->camera(in.get()))
			camera->setTally(camera->settings().tally && cameraOnAir(in.get()));
}

void PtzManager::movedByHand(const Input *input)
{
	if (input && atPosition.remove(input->key))
		emit positionsChanged(input->key);
}

// --- Saved positions ------------------------------------------------------------------------------

QJsonObject PtzManager::positionsJson(const Input *cam) const
{
	return cam ? objectSetting(cam->source, PositionsKey) : QJsonObject();
}

void PtzManager::setPositionsJson(Input *cam, const QJsonObject &json)
{
	setObjectSetting(cam->source, PositionsKey, json); // the autosave sees it with the project
	emit positionsChanged(cam->key);
}

QList<PtzManager::SavedPosition> PtzManager::positions(const Input *cam) const
{
	QList<SavedPosition> list;
	for (const QJsonValue &v : positionsJson(cam)["list"].toArray())
		list << positionFromJson(v.toObject());
	return list;
}

int PtzManager::freeNdiPreset(const Input *cam) const
{
	QList<int> used;
	for (const SavedPosition &p : positions(cam))
		used << p.position.preset;
	for (int i = 10; i < 100; i++) // 0..9 left for the camera's own remote / web page
		if (!used.contains(i))
			return i;
	return -1;
}

void PtzManager::readCamera(Input *cam, int ndiPreset, std::function<void(const Ptz::Position &, const QByteArray &)> done)
{
	Ptz::Camera *camera = this->camera(cam);
	if (!camera) {
		done({}, {});
		return;
	}
	const int camId = cam->id;
	QPointer<PtzManager> self(this);
	camera->readPosition(ndiPreset, [self, camId, done](const Ptz::Position &pos) {
		if (!self)
			return;
		Input *cam = self->engine->findInput(camId);
		// Made the first time (libobs is running by now; it is not yet when this manager is built).
		if (!self->snapper)
			self->snapper = obs_source_create_private(PtzView::SourceId, "obsMix PTZ picture", nullptr);
		if (!cam || !pos.valid || !self->snapper) {
			done(pos, {});
			return;
		}
		// The picture: taken on the graphics thread, made JPEG on a thread of its own.
		PtzView::setCamera(self->snapper, cam->source);
		PtzView::capture(self->snapper, [self, pos, done](const QImage &picture) {
			std::thread([self, pos, done, picture] {
				QByteArray jpeg;
				if (!picture.isNull()) {
					QBuffer buffer(&jpeg);
					buffer.open(QIODevice::WriteOnly);
					picture.save(&buffer, "JPG", 85);
				}
				QMetaObject::invokeMethod(
					qApp,
					[self, pos, done, jpeg] {
						if (self)
							done(pos, jpeg);
					},
					Qt::QueuedConnection);
			}).detach();
		});
	});
}

void PtzManager::savePosition(Input *cam, std::function<void(const QString &, const QString &)> done)
{
	if (!cam || !camera(cam)) {
		done({}, tr("Connect the camera first."));
		return;
	}
	const int camId = cam->id;
	QPointer<PtzManager> self(this);
	readCamera(cam, freeNdiPreset(cam), [self, camId, done](const Ptz::Position &pos, const QByteArray &jpeg) {
		Input *cam = self->engine->findInput(camId);
		if (!cam) {
			done({}, {});
			return;
		}
		if (!pos.valid) {
			done({}, tr("The camera did not say where it is."));
			return;
		}
		QJsonObject json = self->positionsJson(cam);
		QJsonArray list = json["list"].toArray();
		QStringList names;
		for (const QJsonValue &v : list)
			names << v.toObject()["name"].toString();
		int n = 1;
		while (names.contains(tr("Position %1").arg(n)))
			n++;
		SavedPosition p;
		p.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		p.name = tr("Position %1").arg(n);
		p.position = pos;
		p.picture = jpeg;
		list.append(positionToJson(p));
		json["list"] = list;
		self->atPosition.insert(cam->key, p.id); // the camera is there now
		self->setPositionsJson(cam, json);
		blog(LOG_INFO, "[obsMix PTZ] '%s': position '%s' saved", cam->name.toUtf8().constData(), p.name.toUtf8().constData());
		done(p.id, {});
	});
}

void PtzManager::updatePosition(Input *cam, const QString &id, std::function<void(bool)> done)
{
	int preset = -1;
	for (const SavedPosition &p : positions(cam))
		if (p.id == id)
			preset = p.position.preset;
	if (!cam || !camera(cam)) {
		done(false);
		return;
	}
	const int camId = cam->id;
	QPointer<PtzManager> self(this);
	readCamera(cam, preset >= 0 ? preset : freeNdiPreset(cam), [self, camId, id, done](const Ptz::Position &pos, const QByteArray &jpeg) {
		Input *cam = self->engine->findInput(camId);
		if (!cam || !pos.valid) {
			done(false);
			return;
		}
		QJsonObject json = self->positionsJson(cam);
		QJsonArray list = json["list"].toArray();
		bool found = false;
		for (qsizetype i = 0; i < list.size(); i++) {
			QJsonObject o = list[i].toObject();
			if (o["id"].toString() != id)
				continue;
			SavedPosition p = positionFromJson(o);
			p.position = pos;
			if (!jpeg.isEmpty())
				p.picture = jpeg;
			list[i] = positionToJson(p);
			found = true;
		}
		if (!found) {
			done(false);
			return;
		}
		json["list"] = list;
		self->atPosition.insert(cam->key, id);
		self->setPositionsJson(cam, json);
		done(true);
	});
}

void PtzManager::renamePosition(Input *cam, const QString &id, const QString &name)
{
	if (!cam || name.trimmed().isEmpty())
		return;
	QJsonObject json = positionsJson(cam);
	QJsonArray list = json["list"].toArray();
	for (qsizetype i = 0; i < list.size(); i++) {
		QJsonObject o = list[i].toObject();
		if (o["id"].toString() == id) {
			o["name"] = name.trimmed();
			list[i] = o;
		}
	}
	json["list"] = list;
	setPositionsJson(cam, json);
}

void PtzManager::removePosition(Input *cam, const QString &id)
{
	if (!cam)
		return;
	QJsonObject json = positionsJson(cam);
	QJsonArray list = json["list"].toArray();
	for (qsizetype i = list.size() - 1; i >= 0; i--)
		if (list[i].toObject()["id"].toString() == id)
			list.removeAt(i);
	json["list"] = list;
	if (atPosition.value(cam->key) == id)
		atPosition.remove(cam->key);
	setPositionsJson(cam, json);
}

bool PtzManager::goToPosition(Input *cam, const QString &id, QString *why)
{
	Ptz::Camera *camera = this->camera(cam);
	if (!camera) {
		if (why)
			*why = tr("Connect the camera first.");
		return false;
	}
	if (cameraOnAir(cam) && !moveOnAir(cam)) {
		if (why)
			*why = tr("The camera is on air: it does not move (tick \"Move the camera even when it is on air\" to allow it).");
		return false;
	}
	for (const SavedPosition &p : positions(cam))
		if (p.id == id) {
			camera->goTo(p.position);
			atPosition.insert(cam->key, id);
			blog(LOG_INFO, "[obsMix PTZ] '%s' to position '%s'", cam->name.toUtf8().constData(), p.name.toUtf8().constData());
			emit positionsChanged(cam->key);
			return true;
		}
	if (why)
		*why = tr("That position is gone.");
	return false;
}

QString PtzManager::currentPosition(const Input *cam) const
{
	return cam ? atPosition.value(cam->key) : QString();
}

QString PtzManager::findPosition(const Input *cam, const QString &nameOrNumber) const
{
	const QList<SavedPosition> list = positions(cam);
	for (const SavedPosition &p : list) {
		if (p.id == nameOrNumber.trimmed()) {
			return p.id;
		}
	}
	bool number = false;
	const int n = nameOrNumber.trimmed().toInt(&number);
	if (number && n >= 1 && n <= list.size())
		return list[n - 1].id;
	for (const SavedPosition &p : list)
		if (p.name.compare(nameOrNumber.trimmed(), Qt::CaseInsensitive) == 0)
			return p.id;
	return {};
}

bool PtzManager::moveOnAir(const Input *cam) const
{
	return positionsJson(cam)["moveOnAir"].toBool(false);
}

void PtzManager::setMoveOnAir(Input *cam, bool on)
{
	if (!cam)
		return;
	QJsonObject json = positionsJson(cam);
	json["moveOnAir"] = on;
	setPositionsJson(cam, json);
}
