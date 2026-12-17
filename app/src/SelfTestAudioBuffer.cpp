// --selftest: the sound of everything stays on time while Lists play (docs/07). libobs delays all the
// sound when one source's comes late and never takes it back; seen on air: a file player that stalled for
// a moment, then every change of a List, put the guests' voices ~1 s behind their pictures.
// OBSMIX_SELFTEST_ONLY=audiobuffer runs only these. They leave libobs's buffering large: run last.

#include "SelfTest.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"

#include <obs.h>
#include <util/platform.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>

namespace {

std::atomic<bool> stallOnce{false};

// Called on the player's own thread: sleeping here is the player stalling (a slow disk, a busy PC).
void stallPlayer(void *, obs_source_t *, const struct audio_data *, bool)
{
	if (stallOnce.exchange(false))
		os_sleep_ms(250);
}

// Mix blocks come every ~21 ms: the smallest of a few readings is the buffering itself.
qint64 bufferingMs(Engine *engine)
{
	uint64_t least = UINT64_MAX;
	for (int i = 0; i < 12; i++) {
		least = std::min(least, engine->audio()->bufferingNs());
		os_sleep_ms(3);
	}
	return qint64(least / 1000000ULL);
}

// A live input (a guest, SRT, NDI, a microphone): 20 ms blocks stamped on the system clock, `lateMs` behind.
struct LiveSound {
	OBSSourceAutoRelease source;
	std::atomic<int> lateMs{0}, stallMs{0};
	std::atomic<bool> stop{false};
	std::thread thread;
	LiveSound()
	{
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_bool(s, "is_local_file", false);
		source = obs_source_create_private("ffmpeg_source", "selftest live sound", s);
		thread = std::thread([this] {
			const std::vector<float> block(960, 0.0f);
			uint64_t next = os_gettime_ns();
			while (!stop) {
				if (const int ms = stallMs.exchange(0))
					os_sleep_ms(uint32_t(ms)); // the blocks of that time then come at once, all late
				obs_source_audio audio = {};
				audio.data[0] = audio.data[1] = reinterpret_cast<const uint8_t *>(block.data());
				audio.frames = 960;
				audio.speakers = SPEAKERS_STEREO;
				audio.format = AUDIO_FORMAT_FLOAT_PLANAR;
				audio.samples_per_sec = 48000;
				audio.timestamp = next - uint64_t(lateMs.load()) * 1000000ULL;
				obs_source_output_audio(source, &audio);
				next += 20000000ULL;
				os_sleepto_ns(next);
			}
		});
	}
	~LiveSound()
	{
		stop = true;
		thread.join();
	}
	// How much of half a second its sound is in the mix, %.
	int heard() const
	{
		int in = 0;
		for (int i = 0; i < 50; i++) {
			in += obs_source_audio_pending(source) ? 0 : 1;
			os_sleep_ms(10);
		}
		return in * 2;
	}
};

} // namespace

void SelfTest::addAudioBufferChecks()
{
	if (files.size() < 2)
		return;
	struct State {
		Input *list = nullptr, *early = nullptr;
		qint64 before = 0, stalled = 0, base = 0;
		QStringList after;
		qint64 worst = 0;
		std::unique_ptr<LiveSound> live;
		int heard = 0;
	};
	auto st = std::make_shared<State>();
	auto next = [this, st] {
		if (st->list)
			engine->listNext(st->list);
	};
	auto measure = [this, st] {
		const qint64 ms = bufferingMs(engine);
		st->worst = std::max(st->worst, ms);
		st->after << QString::number(ms);
	};
	add(0, [this, st] {
		st->list = engine->addListInput(QStringLiteral("selftest audio buffer"), {files[0], files[1], files[0]});
		if (st->list)
			engine->cutDirect(st->list);
	});
	add(1000, [this, st] {
		if (st->list && !engine->isPlaying(st->list))
			engine->togglePlay(st->list);
	});
	add(1500, next); // the timed switch: its sound is stamped on the system clock
	add(2000, [this, st] {
		if (!st->list)
			return;
		st->before = bufferingMs(engine);
		obs_source_add_audio_capture_callback(st->list->source, stallPlayer, nullptr);
		stallOnce = true;
	});
	add(1500, [this, st] {
		if (!st->list)
			return;
		obs_source_remove_audio_capture_callback(st->list->source, stallPlayer, nullptr);
		st->stalled = bufferingMs(engine);
		check(QStringLiteral("audio: um video que engasga nao atrasa o som de tudo"), st->stalled <= std::max<qint64>(st->before, 64) + 22,
		      QStringLiteral("libobs audio buffering %1 ms, after the player stalled for 250 ms %2 ms").arg(st->before).arg(st->stalled));
	});
	for (int i = 0; i < 3; i++) {
		add(500, next);
		add(1500, measure);
	}
	// The same for a live input: stalled for a moment, and then with its times always late.
	add(0, [st] { st->live = std::make_unique<LiveSound>(); });
	add(1500, [this, st] {
		st->heard = st->live->heard();
		st->stalled = bufferingMs(engine);
		st->live->stallMs = 400;
	});
	add(2000, [this, st] {
		const qint64 ms = bufferingMs(engine);
		const int heard = st->live->heard();
		check(QStringLiteral("audio: uma entrada ao vivo que engasga nao atrasa o som de tudo, e volta"),
		      ms <= 108 && st->heard >= 80 && heard >= 80,
		      QStringLiteral("libobs audio buffering %1 ms, after a 400 ms stall %2 ms; heard %3 % before, %4 % after")
			      .arg(st->stalled).arg(ms).arg(st->heard).arg(heard));
		st->live->lateMs = 400;
	});
	add(4000, [this, st] {
		const qint64 ms = bufferingMs(engine);
		const int heard = st->live->heard();
		check(QStringLiteral("audio: uma entrada com o horario sempre atrasado nao atrasa o som de tudo, e nao fica muda"),
		      ms <= 108 && heard >= 80, QStringLiteral("libobs audio buffering %1 ms, heard %2 %").arg(ms).arg(heard));
		st->live.reset();
	});
	add(0, [this, st] {
		check(QStringLiteral("audio: trocas da List depois do engasgo nao atrasam o som"),
		      st->list && st->worst <= std::max<qint64>(st->before, 64) + 22,
		      QStringLiteral("libobs audio buffering after each change: %1 ms").arg(st->after.join(QStringLiteral(", "))));
		// An input the operator put ahead (a negative Delay) does need the buffering: the List then
		// changes without a timed start, on the player's own clock.
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_string(s, "local_file", files[1].toUtf8().constData());
		st->early = engine->addInput(InputType::Video, QStringLiteral("selftest early sound"), s);
		st->worst = 0;
		st->after.clear();
	});
	add(1000, [this, st] {
		if (!st->early)
			return;
		engine->audio()->setDelayMs(st->early->source, -300);
		if (!engine->isPlaying(st->early))
			engine->togglePlay(st->early);
	});
	add(2000, [this, st] { st->base = bufferingMs(engine); });
	for (int i = 0; i < 3; i++) {
		add(500, next);
		add(1500, measure);
	}
	add(0, [this, st] {
		check(QStringLiteral("audio: com um Delay negativo, as trocas da List nao levam o atraso ao maximo"),
		      st->list && st->early && st->base > 200 && st->base < 450 && st->worst <= st->base + 45,
		      QStringLiteral("libobs audio buffering %1 ms with a Delay of -300 ms; after each change: %2 ms")
			      .arg(st->base)
			      .arg(st->after.join(QStringLiteral(", "))));
		if (st->early)
			engine->removeInput(st->early);
		if (st->list)
			engine->removeInput(st->list);
	});
}
