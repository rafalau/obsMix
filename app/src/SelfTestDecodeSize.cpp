// --selftest: videos shown small are decoded small (EngineDecodeSize.cpp, OBS patches 0032/0033, docs/07). A Wipe Deck
// of 8 videos on air: each player is told the size of its window, and the pictures keep coming. Also prints the render
// time, the frames missed and obsMix's CPU over 20 s, to compare with OBSMIX_DECODE_ALL=1 (patch 0032 off).
// OBSMIX_SELFTEST_ONLY=decodesize runs only this.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "WipeDeckWindow.hpp"

#include <obs.h>
#include <util/platform.h>

#include <QDir>
#include <QFile>

#include <memory>

void SelfTest::addDecodeSizeChecks()
{
	if (files.isEmpty())
		return;
	struct State {
		QStringList paths;
		Input *list = nullptr, *wipe = nullptr;
		uint32_t lagged = 0, total = 0;
		os_cpu_usage_info_t *cpu = nullptr;
	};
	auto st = std::make_shared<State>();
	add(0, [this, st] {
		for (int i = 0; i < Engine::WipeMax; i++) {
			const QString to = QDir::temp().filePath(QStringLiteral("obsmix-decodesize-%1.mp4").arg(i + 1));
			QFile::remove(to);
			QFile::copy(files[0], to);
			st->paths << to;
		}
		st->list = engine->addListInput(QStringLiteral("obsmix-decodesize-source"), st->paths, false);
		auto *window = new WipeDeckWindow(engine);
		window->setOptions({});
		window->showList(st->list);
		window->reset();
		for (const QString &p : st->paths)
			window->toggle(p);
		st->wipe = window->create();
		if (st->wipe)
			engine->cutDirect(st->wipe);
	});
	add(5000, [this, st] { // a smaller size is told once it has held for 2 s
		st->lagged = obs_get_lagged_frames();
		st->total = obs_get_total_frames();
		st->cpu = os_cpu_usage_info_start();
	});
	add(20000, [this, st] {
		const double cpu = st->cpu ? os_cpu_usage_info_query(st->cpu) : -1;
		os_cpu_usage_info_destroy(st->cpu);
		const uint32_t missed = obs_get_lagged_frames() - st->lagged, frames = obs_get_total_frames() - st->total;
		int small = 0, playing = 0;
		QSize seen;
		if (st->wipe)
			for (const Layer &l : st->wipe->layers) {
				const Asset *a = l.assetId ? engine->findAsset(l.assetId) : nullptr;
				if (!a || !a->source)
					continue;
				const QSize s = engine->decodeSize(a->source);
				small += !s.isEmpty() && s.width() <= int(engine->baseWidth()) / 2 && s.height() <= int(engine->baseHeight()) / 2 ? 1 : 0;
				playing += obs_source_media_get_state(a->source) == OBS_MEDIA_STATE_PLAYING ? 1 : 0;
				seen = s;
			}
		check(QStringLiteral("videos vistos pequenos: cada um decodificado no tamanho da janela"), small == 8 && playing == 8,
		      QStringLiteral("%1 of 8 told a small size (%2x%3), %4 playing; over 20 s: render %5 ms, %6 of %7 frames "
				     "missed, CPU %8 %%")
			      .arg(small)
			      .arg(seen.width())
			      .arg(seen.height())
			      .arg(playing)
			      .arg(double(obs_get_average_frame_time_ns()) / 1e6, 0, 'f', 1)
			      .arg(missed)
			      .arg(frames)
			      .arg(cpu, 0, 'f', 0));
		if (st->wipe)
			engine->removeInput(st->wipe);
		engine->removeInput(st->list);
	});
	add(1500, [st] {
		for (const QString &p : st->paths)
			QFile::remove(p);
	});
}
