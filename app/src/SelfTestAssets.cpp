// --selftest: Assets (docs/17): Reload reads an updated file, Change File takes another one, and the
// layer showing the asset follows both without being set up again.

#include "SelfTest.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"

#include <QColor>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>

#include <memory>

namespace {

bool writeColour(const QString &path, const QColor &colour)
{
	QImage img(320, 180, QImage::Format_RGB32);
	img.fill(colour);
	return img.save(path, "PNG");
}

} // namespace

void SelfTest::addAssetReloadChecks()
{
	struct State {
		QTemporaryDir dir;
		Input *input = nullptr;
		Asset *asset = nullptr;
		QColor first, reloaded, changed;
		int layerAsset = 0;
	};
	auto st = std::make_shared<State>();
	auto centre = [this](Input *in) {
		const QImage img = in ? render(in->sceneSource(), engine->baseWidth(), engine->baseHeight()) : QImage();
		return img.isNull() ? QColor() : img.pixelColor(img.width() / 2, img.height() / 2);
	};
	add(0, [this, st] {
		const QString red = st->dir.filePath(QStringLiteral("asset.png"));
		writeColour(red, Qt::red);
		st->input = engine->addColourInput(QColor(Qt::black), QStringLiteral("selftest asset reload"));
		st->asset = engine->addAsset(red, 0);
		if (st->input && st->asset)
			engine->setLayerAsset(st->input, 1, st->asset);
	});
	add(800, [this, st, centre] {
		st->first = centre(st->input);
		writeColour(st->dir.filePath(QStringLiteral("asset.png")), Qt::blue); // the same file, updated
		engine->reloadAsset(st->asset);
	});
	add(800, [this, st, centre] {
		st->reloaded = centre(st->input);
		const QString green = st->dir.filePath(QStringLiteral("other.png"));
		writeColour(green, Qt::green);
		engine->reloadAsset(st->asset, green);
	});
	add(800, [this, st, centre] {
		st->changed = centre(st->input);
		const Asset *onLayer = st->input ? engine->layerAsset(st->input, 1) : nullptr;
		check(QStringLiteral("assets: Reload le o arquivo atualizado, Change File troca, a layer segue"),
		      st->first.red() > 200 && st->first.blue() < 60 && st->reloaded.blue() > 200 && st->reloaded.red() < 60 &&
			      st->changed.green() > 200 && st->changed.red() < 60 && onLayer == st->asset,
		      QStringLiteral("layer centre %1 -> %2 (reload) -> %3 (change file); same asset on the layer %4")
			      .arg(st->first.name(), st->reloaded.name(), st->changed.name())
			      .arg(onLayer == st->asset));
		engine->removeInput(st->input);
		engine->removeAsset(st->asset);
	});
}

// A List may be emptied or have all its items off (the operator removes / unticks them): it stays,
// black, keeping its items, and shows a picture again once one is on / added.
void SelfTest::addListEmptyChecks()
{
	if (files.size() < 2)
		return;
	struct State {
		Input *list = nullptr;
		double allOff = -1, oneOn = -1, empty = -1, added = -1;
		size_t keptItems = 0;
	};
	auto st = std::make_shared<State>();
	auto light = [this](Input *in) {
		const QImage img = in ? render(in->sceneSource(), 320, 180) : QImage();
		if (img.isNull())
			return -1.0;
		double sum = 0;
		for (int y = 0; y < img.height(); y += 9)
			for (int x = 0; x < img.width(); x += 16)
				sum += qGray(img.pixel(x, y));
		return sum / ((img.height() / 9 + 1) * (img.width() / 16));
	};
	add(0, [this, st] { st->list = engine->addListInput(QStringLiteral("selftest list empty"), {files[0], files[1]}); });
	add(1200, [this, st] {
		std::vector<ListItem> items = st->list ? st->list->list : std::vector<ListItem>();
		for (ListItem &i : items)
			i.enabled = false;
		engine->setListItems(st->list, items);
	});
	add(800, [this, st, light] {
		st->allOff = light(st->list);
		st->keptItems = st->list ? st->list->list.size() : 0;
		std::vector<ListItem> items = st->list ? st->list->list : std::vector<ListItem>();
		if (!items.empty())
			items[1].enabled = true;
		engine->setListItems(st->list, items);
	});
	add(1200, [this, st, light] {
		st->oneOn = light(st->list);
		engine->setListItems(st->list, {}); // every item removed
	});
	add(800, [this, st, light] {
		st->empty = light(st->list);
		engine->addListFiles(st->list, {files[0]});
	});
	add(1200, [this, st, light] {
		st->added = light(st->list);
		check(QStringLiteral("List: sem itens ou todos desligados fica preta e continua; volta ao ligar / adicionar"),
		      st->list && st->keptItems == 2 && st->allOff >= 0 && st->allOff < 8 && st->oneOn > 15 && st->empty < 8 &&
			      st->added > 15,
		      QStringLiteral("brightness: all off %1 (items kept %2), one on %3, emptied %4, one added %5")
			      .arg(st->allOff, 0, 'f', 1)
			      .arg(st->keptItems)
			      .arg(st->oneOn, 0, 'f', 1)
			      .arg(st->empty, 0, 'f', 1)
			      .arg(st->added, 0, 'f', 1));
		engine->removeInput(st->list);
	});
}

// The Drops shown (status bar, Performance) stay sane when the video format changes: the new video
// output's counters start from 0, and the old base must not be subtracted from them.
void SelfTest::addDropsAfterFormatChecks()
{
	add(0, [this] {
		QString error;
		engine->shownFrameStats(); // the base as it is now
		engine->setVideoFormat(1920, 1080, 25, 1, &error, false);
	});
	add(1500, [this] {
		const Engine::FrameStats st = engine->shownFrameStats();
		check(QStringLiteral("drops: contadores normais depois de trocar o formato de video"),
		      st.encodeSkipped < 100000 && st.renderLagged < 100000 && st.encoded < 1000000,
		      QStringLiteral("shown after the change: render %1, encode %2 (of %3 encoded)")
			      .arg(st.renderLagged)
			      .arg(st.encodeSkipped)
			      .arg(st.encoded));
		QString error;
		engine->setVideoFormat(1920, 1080, 30000, 1001, &error, false); // back to the selftest's format
	});
	add(1500, [] {});
}

// Chroma key controls (docs/18): Show Matte gives the matte in black and white, Anti Aliasing Low
// pulls the edge in, a higher Threshold takes the rest of a half-keyed veil off the screen.
void SelfTest::addChromaControlChecks()
{
	struct State {
		QTemporaryDir dir;
		Input *in = nullptr;
		QColor matteCentre, matteCorner;
		int edge = -1, edgeAliased = -1, veil = -1, veilRaised = -1, veilX = -1;
	};
	auto st = std::make_shared<State>();
	// 1920x1080: green, a white square from (760,340) to (1160,740), and a green-to-grey patch (a veil).
	add(0, [this, st] {
		QImage img(1920, 1080, QImage::Format_RGB32);
		img.fill(QColor(0, 200, 0));
		for (int y = 340; y < 740; y++)
			for (int x = 760; x < 1160; x++)
				img.setPixelColor(x, y, Qt::white);
		for (int y = 100; y < 200; y++) // green to grey: somewhere in it, half keyed (a veil)
			for (int x = 100; x < 400; x++) {
				const int t = (x - 100) * 200 / 300;
				img.setPixelColor(x, y, QColor(t, 200, t));
			}
		const QString path = st->dir.filePath(QStringLiteral("key.png"));
		img.save(path, "PNG");
		st->in = engine->addFileInput(path);
		ColourKey k;
		k.mode = ColourKey::Mode::Chroma;
		k.keyType = QStringLiteral("custom");
		k.colour = QColor(0, 200, 0);
		k.viewMatte = true;
		if (st->in)
			engine->setColourKey(st->in, k);
	});
	auto frame = [this](Input *in) {
		return in ? engine->snapshot(in->sceneSource(), engine->baseWidth(), engine->baseHeight()) : QImage();
	};
	add(1000, [this, st, frame] {
		const QImage img = frame(st->in);
		st->matteCentre = img.isNull() ? QColor() : img.pixelColor(960, 540);
		st->matteCorner = img.isNull() ? QColor() : img.pixelColor(20, 1060);
		ColourKey k = st->in->colourKey;
		k.viewMatte = false;
		engine->setColourKey(st->in, k);
	});
	add(300, [this, st, frame] {
		const QImage img = frame(st->in);
		st->edge = img.isNull() ? -1 : img.pixelColor(760, 540).alpha(); // the square's first column
		for (int x = 100; x < 400 && !img.isNull(); x++) // a half-keyed point of the gradient
			if (img.pixelColor(x, 150).alpha() > 40 && img.pixelColor(x, 150).alpha() < 160) {
				st->veilX = x;
				st->veil = img.pixelColor(x, 150).alpha();
				break;
			}
		ColourKey k = st->in->colourKey;
		k.antiAlias = 1;
		k.threshold = 90;
		engine->setColourKey(st->in, k);
	});
	add(300, [this, st, frame] {
		const QImage img = frame(st->in);
		st->edgeAliased = img.isNull() ? -1 : img.pixelColor(760, 540).alpha();
		st->veilRaised = img.isNull() || st->veilX < 0 ? -1 : img.pixelColor(st->veilX, 150).alpha();
		check(QStringLiteral("chroma: Show Matte, Anti Aliasing e Threshold"),
		      st->matteCentre.red() > 230 && st->matteCorner.red() < 25 && st->matteCorner.alpha() == 255 && st->edge > 230 &&
			      st->edgeAliased > 30 && st->edgeAliased < 120 && st->veilX >= 0 && st->veilRaised >= 0 && st->veilRaised < 30,
		      QStringLiteral("matte centre %1 corner %2; edge alpha %3 -> %4 (anti aliasing low); veil alpha %5 -> %6 "
				     "(threshold 90)")
			      .arg(st->matteCentre.name(), st->matteCorner.name())
			      .arg(st->edge)
			      .arg(st->edgeAliased)
			      .arg(st->veil)
			      .arg(st->veilRaised));
		engine->removeInput(st->in);
	});
}

// A bus playing to a sound device that changes device (the operator picks another, a TV plugged in)
// must not push libobs' audio buffering up: the output feeds are fed from the mix itself and left out
// of the buffering (patch 0017; it went to 960 ms - picture and outputs held back).
void SelfTest::addOutputDeviceChangeChecks()
{
	struct State {
		QString savedDevice;
		AudioEngine::Bus savedBus;
		QStringList ids;
		uint64_t before = 0, after = 0;
	};
	auto st = std::make_shared<State>();
	const int bus = 1, output = AudioEngine::FirstBusOutput + 1; // Bus B
	add(0, [this, st, bus, output] {
		AudioEngine *a = engine->audio();
		st->savedBus = a->bus(bus);
		st->savedDevice = a->outputDevice(output);
		a->outputDevices(&st->ids);
		st->ids.removeAll(QString());
		if (st->ids.size() < 2)
			return;
		a->setBusEnabled(bus, true);
		a->setOutputDevice(output, st->ids[0]);
	});
	add(1500, [this, st, output] {
		if (st->ids.size() < 2)
			return;
		st->before = engine->audio()->bufferingNs() / 1000000ULL;
		engine->audio()->setOutputDevice(output, st->ids[1]); // another device
	});
	add(2500, [this, st, bus, output] {
		AudioEngine *a = engine->audio();
		if (st->ids.size() < 2) {
			report << QStringLiteral("SKIP  audio: troca de aparelho de saida  (fewer than 2 sound devices)");
			return;
		}
		st->after = a->bufferingNs() / 1000000ULL;
		check(QStringLiteral("audio: trocar o aparelho de um bus nao aumenta o buffer de audio"), st->after < st->before + 100,
		      QStringLiteral("libobs audio buffering %1 ms before, %2 ms after the device change").arg(st->before).arg(st->after));
		a->setOutputDevice(output, st->savedDevice);
		a->setBusEnabled(bus, st->savedBus.enabled);
	});
}

// A Video without Loop played to its end (the player has read the whole file), then Restart: the
// picture goes back to the start with the time, and the first Play plays. (The seek used to leave the
// last frame on screen, and only a second Play played.)
void SelfTest::addVideoEndRestartChecks()
{
	if (files.isEmpty())
		return;
	struct State {
		Input *in = nullptr;
		QImage start, end, restarted;
		qint64 duration = 0, endTime = 0, restartTime = 0, playTime = 0;
		bool endPaused = false, playing = false;
	};
	auto st = std::make_shared<State>();
	auto picture = [this](Input *in) { return in ? render(in->sceneSource(), 320, 180) : QImage(); };
	auto difference = [](const QImage &a, const QImage &b) {
		if (a.isNull() || b.isNull() || a.size() != b.size())
			return -1.0;
		double sum = 0;
		int n = 0;
		for (int y = 0; y < a.height(); y += 6)
			for (int x = 0; x < a.width(); x += 8, n++)
				sum += std::abs(qGray(a.pixel(x, y)) - qGray(b.pixel(x, y)));
		return sum / std::max(1, n);
	};
	add(0, [this, st] {
		st->in = engine->addFileInput(files[0]);
		if (st->in)
			engine->setLooping(st->in, false);
	});
	add(1500, [this, st] {
		if (st->in && engine->isPlaying(st->in))
			engine->togglePlay(st->in); // pause
	});
	add(500, [this, st] {
		if (st->in)
			engine->restart(st->in); // not at the end: an ordinary seek to the start
	});
	add(1000, [this, st, picture] {
		st->start = picture(st->in);
		st->duration = st->in ? obs_source_media_get_duration(st->in->source) : 0;
		if (st->in && st->duration > 3000) {
			engine->scrubSeek(st->in, st->duration - 1500);
			engine->togglePlay(st->in); // play
		}
	});
	add(3000, [this, st, picture] {
		if (!st->in)
			return;
		st->end = picture(st->in);
		st->endTime = obs_source_media_get_time(st->in->source);
		st->endPaused = obs_source_media_get_state(st->in->source) == OBS_MEDIA_STATE_PAUSED;
		engine->restart(st->in);
	});
	add(1000, [this, st, picture] {
		if (!st->in)
			return;
		st->restarted = picture(st->in);
		st->restartTime = obs_source_media_get_time(st->in->source);
		engine->togglePlay(st->in); // the first Play
	});
	add(1200, [this, st, difference] {
		if (st->in) {
			st->playing = obs_source_media_get_state(st->in->source) == OBS_MEDIA_STATE_PLAYING;
			st->playTime = obs_source_media_get_time(st->in->source);
		}
		const double toStart = difference(st->restarted, st->start), toEnd = difference(st->restarted, st->end);
		check(QStringLiteral("video sem Loop no fim: Restart volta a imagem ao inicio e o 1o Play ja toca"),
		      st->in && st->endPaused && st->endTime > st->duration - 1000 && st->restartTime < 300 && toStart >= 0 &&
			      toStart < 1 && toEnd > toStart + 2 && st->playing && st->playTime > 500,
		      QStringLiteral("paused at the end %1 (%2 of %3 ms); after Restart %4 ms, picture off the start %5 / off the end %6; "
				     "first Play: playing %7 at %8 ms")
			      .arg(st->endPaused)
			      .arg(st->endTime)
			      .arg(st->duration)
			      .arg(st->restartTime)
			      .arg(toStart, 0, 'f', 1)
			      .arg(toEnd, 0, 'f', 1)
			      .arg(st->playing)
			      .arg(st->playTime));
		if (st->in)
			engine->removeInput(st->in);
	});
}
