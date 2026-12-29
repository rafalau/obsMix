// obsMix Link (docs/42): another obsMix receives one of our Outputs, with the Master or a bus, over SRT.
// The receiver asks by UDP every few seconds (Link.cpp); each receiver + Output + sound is an SRT Rendezvous
// to it, rendered and encoded while it keeps asking. Rendezvous: both sides start the connection, so each
// Windows firewall lets the other side's answer in (a Caller / Listener pair needs one side open to the network).
#include "Engine.hpp"
#include "ApiServer.hpp"
#include "AudioEngine.hpp"
#include "NetOutputs.hpp"
#include "PtzBridge.hpp"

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

QString soundName(int audio)
{
	return audio ? QStringLiteral("Bus %1").arg(QChar('A' + audio - 1)) : QStringLiteral("Master");
}

} // namespace

// 29700-29731 on the sender, 29740-29771 on the receiver: far from the 9000s used by hand for SRT.
int Engine::linkSenderPort(int output, int audio)
{
	return 29700 + (std::clamp(output, 1, NetOutputSettings::Count) - 1) * AudioEngine::MixCount +
	       std::clamp(audio, 0, AudioEngine::MixCount - 1);
}

int Engine::linkUsers(int index) const
{
	int n = 0;
	for (const auto &[key, want] : linkWants)
		n += want.output == index + 1 ? 1 : 0;
	return n;
}

void Engine::linkFeed(const QString &receiver, const QString &host, int output, int audio, int kbps)
{
	if (receiver.isEmpty() || host.isEmpty() || output < 1 || output > NetOutputSettings::Count || audio < 0 ||
	    audio >= AudioEngine::MixCount)
		return;
	kbps = std::clamp(kbps, 1000, 20000);
	const QString key = QStringLiteral("%1|%2|%3").arg(receiver).arg(output).arg(audio);
	// The same obsMix by another network (local and ZeroTier): stay on the address in use while it still asks.
	const auto old = linkWants.find(key);
	if (old != linkWants.end() && old->second.host != host && QDateTime::currentMSecsSinceEpoch() - old->second.lastMs < 10000)
		return;
	LinkWant &want = linkWants[key];
	const bool changed = want.lastMs == 0 || want.kbps != kbps || want.host != host;
	want.lastMs = QDateTime::currentMSecsSinceEpoch();
	want.host = host;
	want.output = output;
	want.audio = audio;
	want.kbps = kbps;
	if (changed) {
		blog(LOG_INFO, "[obsMix Link] Output %d with the %s asked for by %s (%d kbps): SRT rendezvous %d -> %d", output,
		     soundName(audio).toUtf8().constData(), host.toUtf8().constData(), kbps, linkSenderPort(output, audio),
		     linkReceiverPort(output, audio));
		applyNetOutputs();
	}
	if (!linkTimer) {
		linkTimer = new QTimer(this);
		connect(linkTimer, &QTimer::timeout, this, &Engine::expireLinkWants);
		linkTimer->start(5000);
	}
}

void Engine::expireLinkWants()
{
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	bool changed = false;
	for (auto it = linkWants.begin(); it != linkWants.end();) {
		if (now - it->second.lastMs > ForgetMs) {
			blog(LOG_INFO, "[obsMix Link] Output %d (%s) no longer asked for by %s: stopped", it->second.output,
			     soundName(it->second.audio).toUtf8().constData(), it->second.host.toUtf8().constData());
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
		it = linkWants.count(it->first) ? std::next(it) : rt.links.erase(it);
	if (!rt.video)
		return;
	for (const auto &[key, want] : linkWants) {
		if (want.output != index + 1)
			continue;
		OutputRuntime::LinkFeed &feed = rt.links[key];
		if (feed.srt && feed.kbps == want.kbps && feed.host == want.host)
			continue;
		SrtSettings s;
		s.mode = SrtSettings::Mode::Rendezvous;
		s.host = want.host;
		s.port = linkReceiverPort(want.output, want.audio);
		s.localPort = linkSenderPort(want.output, want.audio);
		s.latencyMs = LinkLatencyMs;
		s.videoKbps = want.kbps;
		s.audioMix = want.audio;
		feed.srt.reset();
		feed.srt = std::make_unique<SrtOutput>(QStringLiteral("Link Output %1 %2").arg(want.output).arg(soundName(want.audio)));
		feed.srt->configure(true, s, rt.video);
		feed.kbps = want.kbps;
		feed.host = want.host;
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
	// The Outputs served over RTSP now (docs/34): the obsMix Controller lists them as returns (docs/44).
	QJsonArray rtspOutputs;
	for (int i = 0; i < NetOutputSettings::Count; i++)
		if (netConfig.outputs[size_t(i)].rtsp)
			rtspOutputs.append(i + 1);
	o["rtsp"] = netConfig.rtspPort;
	o["rtspOutputs"] = rtspOutputs;
	QJsonArray buses;
	for (int b = 0; b < AudioEngine::BusCount; b++)
		if (audioEngine && audioEngine->bus(b).enabled)
			buses.append(b + 1);
	o["buses"] = buses;
	// The PTZ bridge's cameras (docs/49), for Add Input > SRT PTZ Camera on the other side. Never the SRT password:
	// the announcement also goes to the venue's own network.
	if (const PtzBridge *bridge = PtzBridge::instance(); bridge && bridge->enabled() && !bridge->addresses().isEmpty()) {
		QJsonArray cameras;
		for (const PtzBridge::Camera &c : bridge->cameras())
			cameras.append(QJsonObject{{"n", c.number},
						   {"name", c.name},
						   {"srt", c.srtPort > 0},
						   {"pass", !c.srtPassword.isEmpty()},
						   {"on", c.online()}});
		o["ptz"] = QJsonObject{{"at", bridge->addresses().first()}, {"cameras", cameras}};
	}
	return QJsonDocument(o).toJson(QJsonDocument::Compact);
}

Input *Engine::addLinkInput(const LinkTarget &t)
{
	SrtSettings s = linkInputSrt(t.host, t.output, t.audio);
	Input *in = addSrtInput(s, linkInputName(t.name, t.output, t.audio));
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

QString Engine::linkInputName(const QString &from, int output, int audio)
{
	const QString sound = audio ? tr(" - Bus %1").arg(QChar('A' + audio - 1)) : QString();
	return tr("%1 - Output %2%3").arg(from).arg(output).arg(sound);
}

SrtSettings Engine::linkInputSrt(const QString &host, int output, int audio)
{
	SrtSettings s;
	s.mode = SrtSettings::Mode::Rendezvous;
	s.host = host;
	s.port = linkSenderPort(output, audio);
	s.localPort = linkReceiverPort(output, audio);
	s.latencyMs = LinkLatencyMs;
	return s;
}
