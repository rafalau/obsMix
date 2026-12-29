// --selftest: NDI cameras on air (docs/10), received through NDI's frame-sync and pulled once per Output frame.
//  1. Uneven arrival (frames up to 20 ms late, audio timecodes off by up to 60 ms): every frame reaches the
//     Output once, and the sound adds no buffering.
//  2. A long while with a camera whose clock runs fast and a network that holds everything now and then and
//     delivers it at once (a TCP retransmit, a busy switch): the picture stays as late as it started (the
//     delay never grows) and a hold lasts no longer than the network held it.
// OBSMIX_SELFTEST_ONLY=ndi runs only these.

#include "SelfTest.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "Ndi.hpp"

#include <obs.h>

#include <QElapsedTimer>

#include <functional>
#include <memory>

namespace {

constexpr int ClockPpm = 2000;     // 0.2 % fast: 2 ms more picture every second
constexpr int StallEveryMs = 8000; // the network holds everything every 8 s...
constexpr int StallMs = 300;       // ...for 300 ms (~9 frames), then delivers it at once

struct NdiPhase {
	Input *input = nullptr;
	QElapsedTimer clock;
	uint32_t lagged0 = 0;
};

} // namespace

// One sender on air for measureMs; `judge` gets what left the Output and the render frames lost.
void SelfTest::addNdiPhase(const QString &senderName, const Ndi::TestSenderOptions &options, int measureMs,
			   std::function<void(const Ndi::OutputSmoothness &, uint32_t lagged)> judge)
{
	auto state = std::make_shared<NdiPhase>();
	add(0, [this, senderName, options] {
		QString error;
		if (!Ndi::available(&error)) {
			report << QStringLiteral("SKIP  NDI  (%1)").arg(error);
			return;
		}
		Ndi::startDiscovery();
		Ndi::startTestSender(senderName, options);
	});
	add(6000, [this, state, senderName] {
		if (!Ndi::available())
			return;
		QString found;
		for (const QString &s : Ndi::sources())
			if (s.endsWith(QStringLiteral("(%1)").arg(senderName)))
				found = s;
		check(QStringLiteral("NDI: fonte encontrada na rede (%1)").arg(senderName), !found.isEmpty(),
		      QStringLiteral("%1 source(s)").arg(Ndi::sources().size()));
		if (found.isEmpty()) {
			Ndi::stopTestSender();
			return;
		}
		OBSDataAutoRelease st = obs_data_create();
		obs_data_set_string(st, "ndi_name", found.toUtf8().constData());
		state->input = engine->addInput(InputType::NDI, senderName, st);
		engine->cutDirect(state->input);
		state->clock.start();
	});
	// Connected (first frame, up to 10 s), then settle a moment and watch every Output frame.
	add(500, [this, state] {
		if (state->input && Ndi::videoFrames(state->input->source) == 0 && state->clock.elapsed() < 10000)
			current--; // again in 500 ms
	});
	add(2000, [this, state] {
		if (!state->input)
			return;
		state->lagged0 = engine->frameStats().renderLagged;
		Ndi::startOutputWatch();
	});
	add(measureMs, [this, state, judge] {
		if (!state->input)
			return;
		const Ndi::OutputSmoothness out = Ndi::stopOutputWatch();
		judge(out, engine->frameStats().renderLagged - state->lagged0);
		Ndi::stopTestSender();
		engine->removeInput(state->input);
		state->input = nullptr;
	});
}

void SelfTest::addNdiLongChecks()
{
	Ndi::TestSenderOptions uneven;
	uneven.jitterMs = 20;
	uneven.audioTimecodeJitterMs = 60;
	addNdiPhase(QStringLiteral("obsMix selftest uneven"), uneven, 10000, [this](const Ndi::OutputSmoothness &out, uint32_t lagged) {
		const QString numbers = QStringLiteral("frames sent up to 20 ms late; Output: %1 frames, %2 shown twice, %3 skipped, "
						       "latency %4 ms (max %5), %6 render lost")
						.arg(out.frames)
						.arg(out.repeats)
						.arg(out.skips)
						.arg(out.latencyMs, 0, 'f', 0)
						.arg(out.maxLatencyMs, 0, 'f', 0)
						.arg(lagged);
		blog(LOG_INFO, "[selftest] NDI uneven: %s", numbers.toUtf8().constData());
		check(QStringLiteral("NDI: fluido com rede irregular"),
		      out.frames >= 280 && out.unreadable == 0 && out.repeats == 0 && out.skips == 0, numbers);
		const uint64_t buffering = engine->audio()->bufferingNs() / 1000000ULL;
		check(QStringLiteral("NDI: timecode de áudio irregular não aumenta o buffer de áudio"), buffering < 150,
		      QStringLiteral("audio timecodes off by up to 60 ms; libobs audio buffering %1 ms").arg(buffering));
	});

	Ndi::TestSenderOptions bad;
	bad.jitterMs = 10;
	bad.clockPpm = ClockPpm;
	bad.stallEveryMs = StallEveryMs;
	bad.stallMs = StallMs;
	// OBSMIX_SELFTEST_NDI_SECONDS: a longer run (minutes on air).
	const int MeasureMs = qEnvironmentVariableIntValue("OBSMIX_SELFTEST_NDI_SECONDS") > 0
				      ? qEnvironmentVariableIntValue("OBSMIX_SELFTEST_NDI_SECONDS") * 1000
				      : 40000;
	addNdiPhase(QStringLiteral("obsMix selftest long"), bad, MeasureMs, [this, MeasureMs](const Ndi::OutputSmoothness &out, uint32_t lagged) {
		const double growth = out.lastLatencyMs - out.firstLatencyMs;
		const QString numbers =
			QStringLiteral("sender clock +%1 ppm, held %2 ms every %3 s; %4 s on air: latency %5 ms first 3 s, %6 ms last "
				       "3 s (max %7), longest hold %8 frames, %9 shown twice, %10 skipped, %11 unreadable, %12 render lost")
				.arg(ClockPpm)
				.arg(StallMs)
				.arg(StallEveryMs / 1000)
				.arg(MeasureMs / 1000)
				.arg(out.firstLatencyMs, 0, 'f', 0)
				.arg(out.lastLatencyMs, 0, 'f', 0)
				.arg(out.maxLatencyMs, 0, 'f', 0)
				.arg(out.longestHold)
				.arg(out.repeats)
				.arg(out.skips)
				.arg(out.unreadable)
				.arg(lagged);
		blog(LOG_INFO, "[selftest] NDI long: %s", numbers.toUtf8().constData());
		check(QStringLiteral("NDI longo: o atraso não cresce com o relógio da câmera adiantado e a rede engasgando"),
		      out.frames > 1000 && out.firstLatencyMs >= 0 && growth < 40.0 && out.lastLatencyMs < 200.0, numbers);
		// The network held the picture StallMs (~9 frames): the Output may hold that long, never longer.
		check(QStringLiteral("NDI longo: depois de um engasgo da rede a imagem volta logo"),
		      out.longestHold <= StallMs * 30 / 1000 + 4 && out.unreadable == 0, numbers);
		const uint64_t buffering = engine->audio()->bufferingNs() / 1000000ULL;
		check(QStringLiteral("NDI longo: o som não aumenta o buffer de áudio"), buffering < 150,
		      QStringLiteral("libobs audio buffering %1 ms").arg(buffering));
	});
}
