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
