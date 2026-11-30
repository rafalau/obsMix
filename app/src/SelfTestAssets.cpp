// --selftest: Assets (docs/17): Reload reads an updated file, Change File takes another one, and the
// layer showing the asset follows both without being set up again.

#include "SelfTest.hpp"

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
