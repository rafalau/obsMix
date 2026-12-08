// --selftest: Show Caption (docs/33): the input's name in a box at the bottom of its picture, a
// List's caption follows its current video (without the extension), it comes back with the project.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "LayerLayouts.hpp"

#include <QFileInfo>
#include <QImage>

#include <iterator>
#include <memory>
#include <vector>

namespace {

// Dark pixels in a box of the picture (fractions of its size).
int darkIn(const QImage &image, double x0, double y0, double x1, double y1)
{
	int dark = 0;
	for (int y = int(image.height() * y0); y < int(image.height() * y1); y++)
		for (int x = int(image.width() * x0); x < int(image.width() * x1); x++)
			if (qGray(image.pixel(x, y)) < 80)
				dark++;
	return dark;
}

bool isColour(QRgb a, const QColor &b)
{
	return qAbs(qRed(a) - b.red()) < 12 && qAbs(qGreen(a) - b.green()) < 12 && qAbs(qBlue(a) - b.blue()) < 12;
}

} // namespace

// Background (docs/16): a picture that does not fill the output (zoomed out), a colour under it, then under a key
// background and a layer too; gone when off; comes back with the project and with Change.
void SelfTest::addBackgroundChecks()
{
	struct State {
		Input *in = nullptr, *under = nullptr, *layer = nullptr;
		QRgb before = 0, corner = 0, middle = 0, withKey = 0, withLayer = 0, off = 0;
	};
	auto st = std::make_shared<State>();
	auto at = [this, st](double x, double y) {
		const QImage image = render(obs_scene_get_source(st->in->scene), 1920, 1080);
		return image.isNull() ? 0u : image.pixel(int(image.width() * x), int(image.height() * y));
	};
	add(0, [this, st] {
		st->in = engine->addColourInput(Qt::red, QStringLiteral("background test"));
		st->under = engine->addColourInput(Qt::yellow, QStringLiteral("background key"));
		st->layer = engine->addColourInput(Qt::cyan, QStringLiteral("background layer"));
		Placement half;
		half.zoom = 0.5;
		engine->setPlacement(st->in, 0, half);
	});
	add(300, [this, st, at] {
		st->before = at(0.05, 0.5);
		engine->setBackColour(st->in, Qt::blue);
	});
	add(300, [this, st, at] {
		st->corner = at(0.05, 0.5);
		st->middle = at(0.5, 0.5);
		// Added after the colour: each has to land above it.
		Placement strip;
		strip.zoom = 0.2;
		strip.panX = -0.8;
		engine->setKeyBackground(st->in, st->under, nullptr);
		engine->setPlacement(st->in, Input::KeyBackground, strip);
		engine->setLayerInput(st->in, 1, st->layer);
		Placement small;
		small.zoom = 0.2;
		engine->setPlacement(st->in, 1, small);
	});
	add(300, [this, st, at] {
		st->withKey = at(0.1, 0.5);
		st->withLayer = at(0.5, 0.5);
		Input *copy = engine->inputFromJson(engine->inputJson(st->in), nullptr);
		const bool back = copy && copy->backColour == QColor(Qt::blue) && copy->backItem;
		Input *changed = copy ? engine->replaceInput(copy, engine->addColourInput(Qt::green, QStringLiteral("background changed"))) : nullptr;
		const bool kept = changed && changed->backColour == QColor(Qt::blue) && changed->backItem;
		if (changed)
			engine->removeInput(changed);
		const bool order = isColour(st->withKey, Qt::yellow) && isColour(st->withLayer, Qt::cyan) &&
				   isColour(at(0.35, 0.5), Qt::red) && isColour(at(0.95, 0.5), Qt::blue);
		check(QStringLiteral("fundo: a cor preenche em volta da imagem, embaixo de tudo, volta com o projeto e com Change"),
		      qAlpha(st->before) == 0 && isColour(st->corner, Qt::blue) && isColour(st->middle, Qt::red) && order &&
			      back && kept,
		      QStringLiteral("alpha before %1, around %2, picture %3, key background %4, layer %5, read back %6, after Change %7")
			      .arg(qAlpha(st->before))
			      .arg(QColor(st->corner).name(), QColor(st->middle).name(), QColor(st->withKey).name(), QColor(st->withLayer).name())
			      .arg(back)
			      .arg(kept));
		engine->setBackColour(st->in, QColor());
	});
	add(300, [this, st, at] {
		st->off = at(0.95, 0.5);
		check(QStringLiteral("fundo: desligado, volta a ser transparente"), qAlpha(st->off) == 0,
		      QStringLiteral("alpha %1").arg(qAlpha(st->off)));
		for (Input *in : {st->in, st->under, st->layer})
			if (in)
				engine->removeInput(in);
	});
}

// Ready-made layouts of the Layers page: every window inside the output and none over another, and
// each one drawn where it should be (read on the pixels, all layouts in turn).
void SelfTest::addLayoutChecks()
{
	struct State {
		Input *blank = nullptr;
		std::vector<Input *> colours;
		QStringList wrong;
	};
	auto st = std::make_shared<State>();
	static const QColor palette[] = {Qt::red,    Qt::green,          Qt::blue,           Qt::yellow, Qt::cyan,
					 Qt::magenta, QColor(255, 128, 0), QColor(128, 0, 255), Qt::white};
	add(0, [this, st] {
		for (const LayerLayout &l : layerLayouts())
			for (size_t i = 0; i < l.layers.size(); i++) {
				const QRectF box = placementBox(l.layers[i]);
				if (!QRectF(-0.001, -0.001, 1.002, 1.002).contains(box))
					st->wrong << QStringLiteral("%1: %2 outside").arg(QLatin1String(l.name)).arg(i + 1);
				for (size_t k = 0; k < i; k++)
					if (box.adjusted(0.001, 0.001, -0.001, -0.001).intersects(placementBox(l.layers[k])))
						st->wrong << QStringLiteral("%1: %2 over %3").arg(QLatin1String(l.name)).arg(i + 1).arg(k + 1);
			}
		st->blank = engine->addBlankInput();
		for (const QColor &c : palette) {
			st->colours.push_back(engine->addColourInput(c, QStringLiteral("layout test")));
			engine->setLayerInput(st->blank, Input::layerSlot(int(st->colours.size())), st->colours.back());
		}
	});
	for (size_t n = 0; n < layerLayouts().size(); n++) {
		add(0, [this, st, n] {
			const LayerLayout &l = layerLayouts()[n];
			for (size_t i = 0; i < std::size(palette); i++) {
				engine->setLayerEnabled(st->blank, Input::layerSlot(int(i) + 1), i < l.layers.size());
				if (i < l.layers.size())
					engine->setPlacement(st->blank, Input::layerSlot(int(i) + 1), l.layers[i]);
			}
		});
		add(120, [this, st, n] {
			const LayerLayout &l = layerLayouts()[n];
			const QImage image = render(obs_scene_get_source(st->blank->scene), 1920, 1080);
			for (size_t i = 0; i < l.layers.size() && !image.isNull(); i++) {
				// Just inside the four corners (past a border and its round corners) and the middle.
				const QRectF box = placementBox(l.layers[i]);
				const QRectF px = QRectF(box.x() * image.width(), box.y() * image.height(), box.width() * image.width(),
							 box.height() * image.height())
							  .adjusted(14, 14, -14, -14);
				for (const QPointF &p : {px.topLeft(), px.topRight(), px.bottomLeft(), px.bottomRight(), px.center()})
					if (!isColour(image.pixel(p.toPoint()), palette[i])) {
						st->wrong << QStringLiteral("%1: %2 not drawn at %3,%4")
								     .arg(QLatin1String(l.name))
								     .arg(i + 1)
								     .arg(p.x(), 0, 'f', 0)
								     .arg(p.y(), 0, 'f', 0);
						break;
					}
			}
			if (image.isNull())
				st->wrong << QStringLiteral("no picture");
		});
	}
	add(0, [this, st] {
		check(QStringLiteral("camadas: layouts prontos, cada janela no seu lugar"), st->wrong.isEmpty(),
		      QStringLiteral("%1 layouts; %2").arg(layerLayouts().size()).arg(st->wrong.isEmpty() ? QStringLiteral("all right") : st->wrong.mid(0, 6).join(QStringLiteral("; "))));
		engine->removeInput(st->blank);
		for (Input *in : st->colours)
			engine->removeInput(in);
	});
}

void SelfTest::addCaptionChecks()
{
	add(0, [this] {
		captionIn = engine->addColourInput(Qt::white, QStringLiteral("Caption Test"));
		engine->setCaption(captionIn, true);
		if (files.size() >= 2)
			captionList = engine->addListInput(QStringLiteral("caption list"), {files[0], files[1]});
		engine->setCaption(captionList, true);
	});
	add(800, [this] {
		const QImage on = captionIn ? render(obs_scene_get_source(captionIn->scene), 1920, 1080) : QImage();
		captionOnDark = on.isNull() ? -1 : darkIn(on, 0.3, 0.8, 0.7, 0.97);
		captionTopDark = on.isNull() ? -1 : darkIn(on, 0.0, 0.0, 1.0, 0.7);
		engine->setCaption(captionIn, false);
		captionListFirst = captionList ? captionList->captionShown : QString();
		if (captionList)
			engine->listGoTo(captionList, 1, false);
	});
	add(800, [this] {
		const QImage off = captionIn ? render(obs_scene_get_source(captionIn->scene), 1920, 1080) : QImage();
		const int offDark = off.isNull() ? -1 : darkIn(off, 0.3, 0.8, 0.7, 0.97);
		check(QStringLiteral("legenda: caixa embaixo no centro, some quando desliga"),
		      captionOnDark > 8000 && captionTopDark == 0 && offDark == 0,
		      QStringLiteral("dark px in the box %1, above it %2, after turning it off %3").arg(captionOnDark).arg(captionTopDark).arg(offDark));
		const QString second = captionList ? captionList->captionShown : QString();
		const bool listOk = files.size() < 2 || (captionListFirst == QFileInfo(files[0]).completeBaseName() &&
							 second == QFileInfo(files[1]).completeBaseName());
		Input *copy = captionList ? engine->inputFromJson(engine->inputJson(captionList), nullptr) : nullptr;
		const bool back = files.size() < 2 || (copy && copy->caption && copy->captionItem);
		check(QStringLiteral("legenda: List mostra o video atual sem extensao, volta com o projeto"), listOk && back,
		      QStringLiteral("'%1' then '%2', copy has it: %3").arg(captionListFirst, second).arg(back));
		for (Input *in : {copy, captionList, captionIn})
			if (in)
				engine->removeInput(in);
		captionIn = captionList = nullptr;
	});
	// A blank layout with an input on layer 1 in the top left quarter, Show Caption on that layer only.
	add(0, [this] {
		captionIn = engine->addColourInput(Qt::white, QStringLiteral("caption layout"));
		captionList = engine->addColourInput(Qt::cyan, QStringLiteral("Camera A"));
		Placement quarter;
		quarter.zoom = 0.5;
		quarter.panX = -0.5;
		quarter.panY = 0.5;
		engine->setLayerInput(captionIn, 1, captionList);
		engine->setPlacement(captionIn, 1, quarter);
		engine->setLayerCaption(captionIn, 1, true);
	});
	add(800, [this] {
		const QImage layout = captionIn ? render(obs_scene_get_source(captionIn->scene), 1920, 1080) : QImage();
		const QImage own = captionList ? render(obs_scene_get_source(captionList->scene), 1920, 1080) : QImage();
		const int inQuarter = layout.isNull() ? -1 : darkIn(layout, 0.1, 0.4, 0.4, 0.5);
		const int elsewhere = layout.isNull() ? -1 : darkIn(layout, 0.0, 0.5, 1.0, 1.0) + darkIn(layout, 0.5, 0.0, 1.0, 0.5);
		const int onInput = own.isNull() ? -1 : darkIn(own, 0.0, 0.0, 1.0, 1.0);
		Input *copy = engine->cloneInput(captionIn); // through the project's JSON, layers included
		const bool back = copy && copy->layers[0].caption && copy->layers[0].captionItem;
		check(QStringLiteral("legenda na layer: embaixo da layer, so nela (nao no input), volta com o projeto"),
		      inQuarter > 2000 && elsewhere == 0 && onInput == 0 && back,
		      QStringLiteral("dark px under the layer %1, elsewhere %2, on the input itself %3, copy has it %4")
			      .arg(inQuarter)
			      .arg(elsewhere)
			      .arg(onInput)
			      .arg(back));
		for (Input *in : {copy, captionIn, captionList})
			if (in)
				engine->removeInput(in);
		captionIn = captionList = nullptr;
	});
}
