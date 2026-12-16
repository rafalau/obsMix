// --selftest: how long a List's picture stands still at a change (seen on air 2026-12-03: up to
// ~1 s, not every time). The test videos move every frame, so a picture that does not change for
// longer than a few frames is a freeze. Two cases:
// - Loop: the same video plays again from its start when it ends;
// - an item picked out of order while the List is in Preview (opened then, not ahead), taken to
//   Output right away.
// Here (no load) 32-60 ms and 51-167 ms (also with a transition, the user's 1080p files): the
// 1 s seen on air did not happen. Limit 250 ms: a real freeze, not a busy moment.

#include "SelfTest.hpp"

#include "Engine.hpp"

#include <QCryptographicHash>
#include <QTimer>

namespace {

QByteArray pictureHash(const QImage &image)
{
	if (image.isNull())
		return QByteArray();
	return QCryptographicHash::hash(QByteArrayView(reinterpret_cast<const char *>(image.constBits()), image.sizeInBytes()),
					QCryptographicHash::Md5);
}

} // namespace

void SelfTest::startFreezeSampler(Input *input)
{
	freezeLongest = 0;
	freezeRunStart = -1;
	freezeLast.clear();
	freezeClock.start();
	freezeSampler = new QTimer(this);
	freezeSampler->setInterval(10);
	connect(freezeSampler, &QTimer::timeout, this, [this, input] {
		const QByteArray h = pictureHash(SelfTest::render(input->sceneSource(), 192, 108));
		const qint64 t = freezeClock.elapsed();
		if (h == freezeLast) {
			if (freezeRunStart >= 0)
				freezeLongest = std::max(freezeLongest, t - freezeRunStart);
		} else {
			freezeRunStart = t;
			freezeLast = h;
		}
	});
	freezeSampler->start();
}

qint64 SelfTest::stopFreezeSampler()
{
	if (freezeSampler) {
		freezeSampler->stop();
		freezeSampler->deleteLater();
		freezeSampler = nullptr;
	}
	return freezeLongest;
}

void SelfTest::addListFreezeChecks()
{
	if (files.size() < 2)
		return;
	// Loop: one video played again and again (taken near its end, so it ends during the test).
	add(0, [this] {
		freezeList = engine->addListInput(QStringLiteral("selftest list loop"), {files[0]});
		if (!freezeList)
			return;
		engine->setLooping(freezeList, true);
		engine->cutDirect(freezeList);
	});
	add(1500, [this] {
		if (!freezeList)
			return;
		if (!engine->isPlaying(freezeList))
			engine->togglePlay(freezeList);
	});
	add(500, [this] {
		if (!freezeList)
			return;
		const int64_t duration = obs_source_media_get_duration(freezeList->source);
		if (duration > 4000)
			obs_source_media_set_time(freezeList->source, duration - 2000); // (a test: no fade needed)
	});
	add(500, [this] {
		if (freezeList)
			startFreezeSampler(freezeList);
	});
	add(4000, [this] { // the end and the start again in that time
		const qint64 longest = stopFreezeSampler();
		check(QStringLiteral("List: video recomeca (Loop) sem imagem parada"), freezeList && longest <= 250,
		      QStringLiteral("longest still picture %1 ms (a frame is 33 ms)").arg(longest));
		if (freezeList)
			engine->removeInput(freezeList);
		freezeList = nullptr;
	});
	// Play soon after it was opened, and again after a short pause: the picture moves at once (it was held up to
	// ~1 s, until libobs's clock got to the new frames' times).
	add(0, [this] {
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_string(s, "local_file", files[0].toUtf8().constData());
		freezeList = engine->addInput(InputType::Video, QStringLiteral("selftest play at once"), s);
	});
	for (int kind = 0; kind < 2; kind++) {
		add(kind ? 400 : 1000, [this] {
			if (!freezeList)
				return;
			if (!engine->isPlaying(freezeList))
				engine->togglePlay(freezeList);
			startFreezeSampler(freezeList);
		});
		add(1500, [this, kind] {
			const qint64 longest = stopFreezeSampler();
			check(kind ? QStringLiteral("Video: Play depois de uma pausa curta anda na hora")
				   : QStringLiteral("Video: Play logo depois de abrir anda na hora"),
			      freezeList && longest <= 250, QStringLiteral("longest still picture %1 ms after Play").arg(longest));
			if (freezeList && !kind)
				engine->togglePlay(freezeList); // paused
			else if (freezeList)
				engine->removeInput(freezeList);
			if (kind)
				freezeList = nullptr;
		});
	}
	// Out of order, from Preview to Output at once.
	add(0, [this] {
		freezeList = engine->addListInput(QStringLiteral("selftest list pick"), {files[0], files[1]});
		if (freezeList)
			engine->setPreview(freezeList);
	});
	add(1500, [this] {
		if (!freezeList)
			return;
		engine->listGoTo(freezeList, 1, false); // picked in Preview: opened now, paused
	});
	add(100, [this] {
		if (!freezeList)
			return;
		engine->cutDirect(freezeList);
		startFreezeSampler(freezeList);
	});
	add(2500, [this] {
		const qint64 longest = stopFreezeSampler();
		check(QStringLiteral("List: item fora da ordem direto ao ar sem imagem parada"), freezeList && longest <= 250,
		      QStringLiteral("longest still picture %1 ms after the cut").arg(longest));
		if (freezeList)
			engine->removeInput(freezeList);
		freezeList = nullptr;
	});
	// Restart: the current item again, not the first of the List (Loop on, Auto Next off), playing and paused.
	add(0, [this] {
		freezeList = engine->addListInput(QStringLiteral("selftest list restart"), {files[0], files[1]});
		if (!freezeList)
			return;
		engine->setLooping(freezeList, true);
		engine->setListAutoNext(freezeList, false);
		engine->cutDirect(freezeList);
		engine->listGoTo(freezeList, 1, true);
	});
	for (int paused = 0; paused < 2; paused++) {
		add(3000, [this, paused] {
			if (!freezeList)
				return;
			if (paused)
				engine->togglePlay(freezeList);
		});
		add(500, [this] {
			if (!freezeList)
				return;
			restartFrom = obs_source_media_get_time(freezeList->source);
			engine->restart(freezeList);
		});
		add(1000, [this, paused] {
			const qint64 t = freezeList ? obs_source_media_get_time(freezeList->source) : -1;
			const int item = freezeList ? freezeList->listIndex : -1;
			const bool playing = freezeList && engine->isPlaying(freezeList);
			check(paused ? QStringLiteral("List: Restart pausado recomeca o video atual, pausado")
				     : QStringLiteral("List: Restart recomeca so o video atual"),
			      item == 1 && playing == !paused && restartFrom > 1500 && t >= 0 && t < (paused ? 200 : 1500),
			      QStringLiteral("item %1 (was 2), from %2 ms to %3 ms a second later, playing %4")
				      .arg(item + 1).arg(restartFrom).arg(t).arg(playing));
			if (paused && freezeList) {
				engine->removeInput(freezeList);
				freezeList = nullptr;
			}
		});
	}
}
