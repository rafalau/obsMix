// --selftest: Show Caption (docs/33): the input's name in a box at the bottom of its picture, a
// List's caption follows its current video (without the extension), it comes back with the project.

#include "SelfTest.hpp"

#include "Engine.hpp"

#include <QFileInfo>
#include <QImage>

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

} // namespace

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
