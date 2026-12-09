// --selftest: obsMix Link (docs/42). One machine plays both obsMix: this one finds itself on the network, asks its
// own API (on a test port, beside a running obsMix) for Output 1 with Bus G, receives it over SRT and hears Bus G.

#include "SelfTest.hpp"

#include "ApiServer.hpp"
#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "Link.hpp"
#include "SrtLink.hpp"
#include "SrtStatsWindow.hpp"

#include <QJsonDocument>
#include <QJsonObject>

#include <atomic>
#include <cmath>
#include <memory>

void SelfTest::addLinkChecks()
{
	struct State {
		std::unique_ptr<ApiServer> api;
		Input *music = nullptr, *received = nullptr;
		bool busWas = false, foundSelf = false;
		std::atomic<float> peak{0.0f};
		std::atomic<size_t> samples{0};
	};
	constexpr int BusG = AudioEngine::BusCount - 1;
	constexpr quint16 TestHttp = 18088, TestTcp = 18099;
	auto st = std::make_shared<State>();
	auto heard = [](void *param, obs_source_t *, const audio_data *audio, bool) {
		auto *s = static_cast<State *>(param);
		const float *p = reinterpret_cast<const float *>(audio->data[0]);
		float top = s->peak;
		for (uint32_t i = 0; p && i < audio->frames; i++)
			top = std::max(top, std::fabs(p[i]));
		s->peak = top;
		s->samples += audio->frames;
	};
	add(0, [this, st, BusG] {
		if (files.isEmpty())
			return;
		qputenv("OBSMIX_LINK_SELF", "1");
		st->api = std::make_unique<ApiServer>(engine, nullptr, TestHttp, TestTcp);
		AudioEngine *mixer = engine->audio();
		st->busWas = mixer->bus(BusG).enabled;
		mixer->setBusEnabled(BusG, true);
		st->music = engine->addFileInput(files[0]);
		if (st->music) {
			mixer->setFollow(st->music->source, false);
			mixer->setRouting(st->music->source, 1u << (BusG + 1)); // only on Bus G
			mixer->setOn(st->music->source, true);
			engine->setLooping(st->music, true);
			if (!engine->isPlaying(st->music))
				engine->togglePlay(st->music);
		}
	});
	add(3000, [this, st, heard, BusG] {
		// Found on the network: its own announcement came back (the broadcast of the local network).
		const QString ownId = QJsonDocument::fromJson(engine->linkInfo()).object()["id"].toString();
		if (LinkManager *m = LinkManager::instance())
			for (const LinkManager::Peer &p : m->peers())
				st->foundSelf = st->foundSelf || (p.id == ownId && p.buses.size() >= 1);
		Engine::LinkTarget t;
		t.id = ownId;
		t.name = QStringLiteral("selftest");
		t.host = QStringLiteral("127.0.0.1");
		t.api = TestHttp;
		t.output = 1;
		t.audio = BusG + 1;
		t.kbps = 2500;
		st->received = engine->addLinkInput(t);
		if (st->received) {
			engine->audio()->setFollow(st->received->source, false);
			engine->audio()->setOn(st->received->source, false); // only listened to here: in the mix it would go round
			obs_source_add_audio_capture_callback(st->received->source, heard, st.get());
		}
	});
	add(9000, [st] {
		st->peak = 0.0f;
		st->samples = 0;
	});
	add(3000, [this, st, heard, BusG] {
		auto db = [](float v) { return v > 0.0f ? 20.0 * std::log10(double(v)) : -100.0; };
		const bool picture = st->received && obs_source_get_width(st->received->source) == 1920;
		const SrtLink::Report *sent = nullptr, *got = nullptr;
		const std::vector<SrtLink::Report> links = SrtLink::reports();
		for (const SrtLink::Report &r : links) {
			if (QString::fromStdString(r.label) == QLatin1String("Link Output 1 Bus G"))
				sent = &r;
			if (st->received && QString::fromStdString(r.label) == st->received->name)
				got = &r;
		}
		check(QStringLiteral("obsMix Link: acha o outro obsMix na rede, recebe o Output 1 com o Bus G"),
		      st->foundSelf && picture && st->samples > 48000 && db(st->peak) > -50.0 && sent && got && got->latencyMs == 800 &&
			      got->history.size() >= 5 && Engine::streamReceiving(st->received),
		      QStringLiteral("found %1; input '%2' %3x%4, Bus G heard at %5 dB (%6 samples); feed %7, received %8 packets, "
				     "latency %9 ms, %10 s drawn; connections window level %11")
			      .arg(st->foundSelf)
			      .arg(st->received ? st->received->name : QString())
			      .arg(st->received ? obs_source_get_width(st->received->source) : 0)
			      .arg(st->received ? obs_source_get_height(st->received->source) : 0)
			      .arg(db(st->peak), 0, 'f', 1)
			      .arg(st->samples.load())
			      .arg(sent ? QStringLiteral("sending %1 Mbps").arg(sent->mbps, 0, 'f', 1) : QStringLiteral("missing"))
			      .arg(got ? got->packets : -1)
			      .arg(got ? got->latencyMs : -1)
			      .arg(got ? int(got->history.size()) : -1)
			      .arg(SrtStatsWindow::level()));
		if (st->received) {
			obs_source_remove_audio_capture_callback(st->received->source, heard, st.get());
			engine->removeInput(st->received);
		}
		if (st->music)
			engine->removeInput(st->music);
		engine->audio()->setBusEnabled(BusG, st->busWas);
		st->api.reset();
		qunsetenv("OBSMIX_LINK_SELF");
	});
}
