// --selftest: a List switching between videos on air (docs/07): the next video is open ahead in
// the player (next_file), so the picture never goes black, its sound comes back within ~120 ms
// (was 270-520 ms) and without clicks. Measured on the List's own picture and on the Master audio.

#include "SelfTest.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"

#include <QElapsedTimer>
#include <QTimer>

#include <cmath>

namespace {

// Mean brightness (0-255) of a picture: under 6 is a black frame.
double brightness(const QImage &image)
{
	if (image.isNull())
		return -1.0;
	double sum = 0.0;
	int n = 0;
	for (int y = 0; y < image.height(); y += 6)
		for (int x = 0; x < image.width(); x += 6) {
			const QRgb p = image.pixel(x, y);
			sum += (qRed(p) + qGreen(p) + qBlue(p)) / 3.0;
			n++;
		}
	return n ? sum / n : -1.0;
}

} // namespace

void SelfTest::addListSwitchChecks()
{
	if (files.size() < 2)
		return;
	add(0, [this] {
		switchList = engine->addListInput(QStringLiteral("selftest list switch"), {files[0], files[1], files[0]});
		if (switchList)
			engine->cutDirect(switchList);
	});
	add(1000, [this] {
		if (switchList && !engine->isPlaying(switchList))
			engine->togglePlay(switchList); // the switch is measured while it plays
	});
	// Play a while, then: capture the Master and sample the picture every frame while Next is
	// pressed twice (each time the item that was open ahead takes over).
	add(1500, [this] {
		if (!switchList)
			return;
		switchBlack = 0;
		switchFrames = 0;
		switchAt.clear();
		engine->audio()->startCapture(6);
		switchClock.start();
		switchSampler = new QTimer(this);
		switchSampler->setInterval(16);
		connect(switchSampler, &QTimer::timeout, this, [this] {
			if (!switchList)
				return;
			const double b = brightness(SelfTest::render(switchList->sceneSource(), 192, 108));
			switchFrames++;
			if (b >= 0.0 && b < 6.0) {
				if (!switchBlack)
					switchFirstBlack = switchClock.elapsed();
				switchLastBlack = switchClock.elapsed();
				switchBlack++;
			}
		});
		switchSampler->start();
	});
	add(1000, [this] {
		switchAt.push_back(switchClock.elapsed());
		engine->listNext(switchList);
	});
	add(2000, [this] {
		switchAt.push_back(switchClock.elapsed());
		engine->listNext(switchList);
	});
	add(2000, [this] {
		if (switchSampler) {
			switchSampler->stop();
			switchSampler->deleteLater();
			switchSampler = nullptr;
		}
		const std::vector<float> audio = engine->audio()->stopCapture();
		// The longest silence (2 ms blocks under 0.01 RMS) in the 600 ms after each switch.
		QStringList gaps;
		double worstGap = 0.0;
		for (qint64 at : switchAt) {
			const size_t from = size_t(at) * 48, to = std::min(audio.size(), from + 600 * 48);
			double longest = 0.0, run = 0.0;
			for (size_t i = from; i + 96 <= to; i += 96) {
				double sum = 0.0;
				for (size_t k = i; k < i + 96; k++)
					sum += double(audio[k]) * double(audio[k]);
				run = std::sqrt(sum / 96.0) < 0.01 ? run + 2.0 : 0.0;
				longest = std::max(longest, run);
			}
			worstGap = std::max(worstGap, longest);
			gaps << QStringLiteral("%1 ms").arg(longest, 0, 'f', 0);
		}
		QString where;
		const int clicks = SelfTest::clickCount(audio, &where);
		// The timing is checked when libobs's audio buffering is small (the timed switch); with a large
		// one obsMix falls back to the settling hold (slower, see Engine::timedStartsOk).
		const bool timed = engine->timedStartsOk();
		const bool ok = switchList && switchAt.size() == 2 && switchBlack == 0 && (!timed || worstGap <= 200.0) && clicks == 0;
		check(QStringLiteral("List troca de video sem tela preta, som na hora, sem estalos"), ok,
		      QStringLiteral("%1 black of %2 frames sampled (%6-%7 ms); longest silence after each switch %3; clicks %4%5; libobs audio buffering %8 ms")
			      .arg(switchBlack)
			      .arg(switchFrames)
			      .arg(gaps.join(QStringLiteral(", ")))
			      .arg(clicks)
			      .arg(where)
			      .arg(switchFirstBlack)
			      .arg(switchLastBlack)
			      .arg(engine->audio()->bufferingNs() / 1000000ULL));
		if (switchList)
			engine->removeInput(switchList);
		switchList = nullptr;
	});
}

// Cut to air a Video and a List paused on their first frame, and a Video played, paused and sent
// back to its start (Restart while paused): how long until their sound is heard on the Master (the
// files have sound from 21 ms). All start playing as they go on air. The third used to lose its
// first sound: the player dropped the audio it read while preparing the paused picture (up to
// 1.25 s with a file whose audio is stored ahead of its video; OBS patch 0009, docs/07).
void SelfTest::addCutToAirChecks()
{
	if (files.size() < 2)
		return;
	for (int kind = 0; kind < 3; kind++) {
		add(0, [this, kind] {
			OBSDataAutoRelease st = obs_data_create();
			obs_data_set_string(st, "local_file", files[1].toUtf8().constData());
			cutInput = kind != 1 ? engine->addInput(InputType::Video, QStringLiteral("selftest cut video"), st)
					     : engine->addListInput(QStringLiteral("selftest cut list"), {files[1], files[0]});
		});
		if (kind == 2) {
			add(1500, [this] {
				if (cutInput)
					engine->togglePlay(cutInput); // plays a while in Preview...
			});
			add(1500, [this] {
				if (cutInput)
					engine->togglePlay(cutInput); // ...pauses...
			});
			add(500, [this] {
				if (cutInput)
					engine->restart(cutInput); // ...and goes back to its start, paused
			});
		}
		add(2500, [this] {
			engine->audio()->startCapture(4);
			cutMixStart = engine->audio()->mixNow();
		});
		add(500, [this] {
			// On the mixer's clock: the capture is the mix, which runs behind the system clock by
			// libobs's audio buffering (up to ~1 s here, with the NDI checks before).
			cutAt = qint64((engine->audio()->mixNow() - cutMixStart) / 1000000ULL);
			if (cutInput)
				engine->cutDirect(cutInput);
		});
		add(1500, [this, kind] {
			const std::vector<float> audio = engine->audio()->stopCapture();
			double onset = -1.0;
			for (size_t i = size_t(cutAt) * 48; i + 96 <= audio.size(); i += 96) {
				double sum = 0.0;
				for (size_t k = i; k < i + 96; k++)
					sum += double(audio[k]) * double(audio[k]);
				if (std::sqrt(sum / 96.0) > 0.01) {
					onset = double(i) / 48.0 - double(cutAt);
					break;
				}
			}
			QString where;
			const int clicks = SelfTest::clickCount(audio, &where);
			const bool timed = engine->timedStartsOk();
			static const char *names[] = {"Video vai ao ar com o som na hora", "List vai ao ar com o som na hora",
						      "Video pausado e voltado ao inicio vai ao ar com o som na hora"};
			check(QString::fromUtf8(names[kind]),
			      onset >= 0.0 && (!timed || onset <= 120.0) && clicks == 0,
			      QStringLiteral("sound %1 ms after the cut; clicks %2%3; libobs audio buffering %4 ms")
				      .arg(onset, 0, 'f', 0)
				      .arg(clicks)
				      .arg(where)
				      .arg(engine->audio()->bufferingNs() / 1000000ULL));
			if (cutInput)
				engine->removeInput(cutInput);
			cutInput = nullptr;
		});
	}
}
