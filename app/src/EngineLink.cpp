// obsMix Link (docs/42): another obsMix receives one of our Outputs, with the Master or a bus, over SRT.
// The receiver asks /api/link every few seconds (Link.cpp); each Output + sound asked for is an SRT listener
// on its own port, rendered and encoded while someone keeps asking for it.
#include "Engine.hpp"
#include "ApiServer.hpp"
#include "AudioEngine.hpp"
#include "NetOutputs.hpp"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QSysInfo>
#include <QTimer>
#include <QUuid>

#include <obs.hpp>

#include <algorithm>

namespace {

constexpr qint64 ForgetMs = 30000; // not asked for this long: the feed stops (the receiver asks every 4 s)

} // namespace

int Engine::linkPort(int output, int audio)
{
	return 29700 + (std::clamp(output, 1, NetOutputSettings::Count) - 1) * AudioEngine::MixCount +
	       std::clamp(audio, 0, AudioEngine::MixCount - 1);
}

int Engine::linkUsers(int index) const
{
	int n = 0;
	for (const auto &[key, want] : linkWants)
		n += key.first == index + 1 ? 1 : 0;
	return n;
}

QByteArray Engine::linkFeed(int output, int audio, int kbps)
{
	QJsonObject answer;
	if (output < 1 || output > NetOutputSettings::Count || audio < 0 || audio >= AudioEngine::MixCount) {
		answer["error"] = QStringLiteral("no such output or sound");
		return QJsonDocument(answer).toJson(QJsonDocument::Compact);
	}
	kbps = std::clamp(kbps, 1000, 20000);
	LinkWant &want = linkWants[{output, audio}];
	const bool changed = want.lastMs == 0 || want.kbps != kbps;
	want.lastMs = QDateTime::currentMSecsSinceEpoch();
	want.kbps = kbps;
	if (changed) {
		blog(LOG_INFO, "[obsMix Link] Output %d with %s asked for (%d kbps): SRT listener on port %d", output,
		     audio ? QStringLiteral("Bus %1").arg(QChar('A' + audio - 1)).toUtf8().constData() : "the Master", kbps,
		     linkPort(output, audio));
		applyNetOutputs();
	}
	if (!linkTimer) {
		linkTimer = new QTimer(this);
		connect(linkTimer, &QTimer::timeout, this, &Engine::expireLinkWants);
		linkTimer->start(5000);
	}
	answer["port"] = linkPort(output, audio);
	answer["latency"] = LinkLatencyMs;
	return QJsonDocument(answer).toJson(QJsonDocument::Compact);
}

void Engine::expireLinkWants()
{
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	bool changed = false;
	for (auto it = linkWants.begin(); it != linkWants.end();) {
		if (now - it->second.lastMs > ForgetMs) {
			blog(LOG_INFO, "[obsMix Link] Output %d (sound %d) no longer asked for: stopped", it->first.first, it->first.second);
			it = linkWants.erase(it);
			changed = true;
		} else {
			++it;
		}
	}
	if (changed)
		applyNetOutputs();
}

// From applyNetOutputs, for each output once its video is there.
void Engine::syncLinkFeeds(int index, OutputRuntime &rt, bool rebuilt)
{
	if (rebuilt)
		rt.links.clear(); // they encoded the video that went
	for (auto it = rt.links.begin(); it != rt.links.end();)
		it = linkWants.count({index + 1, it->first}) ? std::next(it) : rt.links.erase(it);
	if (!rt.video)
		return;
	for (const auto &[key, want] : linkWants) {
		if (key.first != index + 1)
			continue;
		OutputRuntime::LinkFeed &feed = rt.links[key.second];
		if (feed.srt && feed.kbps == want.kbps)
			continue;
		SrtSettings s;
		s.mode = SrtSettings::Mode::Listener;
		s.port = linkPort(key.first, key.second);
		s.latencyMs = LinkLatencyMs;
		s.videoKbps = want.kbps;
		s.audioMix = key.second;
		const QString sound = key.second ? QStringLiteral("Bus %1").arg(QChar('A' + key.second - 1)) : QStringLiteral("Master");
		feed.srt.reset();
		feed.srt = std::make_unique<SrtOutput>(QStringLiteral("Link Output %1 %2").arg(key.first).arg(sound));
		feed.srt->configure(true, s, rt.video);
		feed.kbps = want.kbps;
	}
}

QByteArray Engine::linkInfo() const
{
	QSettings settings;
	QString id = settings.value(QStringLiteral("link/id")).toString();
	if (id.isEmpty()) {
		id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		settings.setValue(QStringLiteral("link/id"), id);
	}
	QJsonObject o;
	o["obsmix"] = QStringLiteral("link");
	o["v"] = 1;
	o["id"] = id;
	o["name"] = settings.value(QStringLiteral("link/name"), QSysInfo::machineHostName()).toString();
	// The port the API listens on now (the selftest runs one of its own).
	const ApiServer *api = ApiServer::instance();
	o["api"] = api && api->httpPort() ? int(api->httpPort()) : settings.value(QStringLiteral("api/httpPort"), 8088).toInt();
	QJsonArray outputs;
	for (int i = 0; i < NetOutputSettings::Count; i++) {
		const OutputSettings &out = netConfig.outputs[size_t(i)];
		QString shows;
		switch (out.source) {
		case OutputSettings::Source::Program:
			shows = tr("Program");
			break;
		case OutputSettings::Source::Preview:
			shows = tr("Preview");
			break;
		case OutputSettings::Source::MultiView:
			shows = tr("MultiView");
			break;
		case OutputSettings::Source::Input: {
			const int n = out.inputNumber;
			shows = n >= 1 && n <= int(inputList.size()) ? inputList[size_t(n - 1)]->name : tr("Input %1").arg(n);
			break;
		}
		}
		outputs.append(shows);
	}
	o["outputs"] = outputs;
	QJsonArray buses;
	for (int b = 0; b < AudioEngine::BusCount; b++)
		if (audioEngine && audioEngine->bus(b).enabled)
			buses.append(b + 1);
	o["buses"] = buses;
	return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

Input *Engine::addLinkInput(const LinkTarget &t)
{
	SrtSettings s;
	s.mode = SrtSettings::Mode::Caller;
	s.host = t.host;
	s.port = linkPort(t.output, t.audio);
	s.latencyMs = LinkLatencyMs;
	const QString sound = t.audio ? tr(" - Bus %1").arg(QChar('A' + t.audio - 1)) : QString();
	Input *in = addSrtInput(s, tr("%1 - Output %2%3").arg(t.name).arg(t.output).arg(sound));
	if (!in)
		return nullptr;
	// What Link.cpp keeps asking for (and where the other obsMix is now).
	OBSDataAutoRelease link = obs_data_create();
	obs_data_set_string(link, "id", t.id.toUtf8().constData());
	obs_data_set_string(link, "name", t.name.toUtf8().constData());
	obs_data_set_string(link, "host", t.host.toUtf8().constData());
	obs_data_set_int(link, "api", t.api);
	obs_data_set_int(link, "output", t.output);
	obs_data_set_int(link, "audio", t.audio);
	obs_data_set_int(link, "kbps", t.kbps);
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_obj(settings, "obsmix_link", link);
	obs_source_update(in->source, settings);
	emit inputsChanged();
	return in;
}
