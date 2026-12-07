// --selftest: the Output input (docs/39): it shows the Program, as a layer too; on air (itself, or a layer of the
// input on air) it holds its last picture - no runaway picture - and no frame is lost; it comes back with the project.

#include "SelfTest.hpp"

#include "Engine.hpp"

#include <QImage>

#include <cstdlib>

namespace {

// The Program's colour: a mid tone (pure red would not show a picture washed out by sRGB read twice).
const QColor Tone(180, 90, 40);

bool redAt(const QImage &image, double x, double y)
{
	if (image.isNull())
		return false;
	const QRgb p = image.pixel(int(image.width() * x), int(image.height() * y));
	return std::abs(qRed(p) - Tone.red()) <= 6 && std::abs(qGreen(p) - Tone.green()) <= 6 && std::abs(qBlue(p) - Tone.blue()) <= 6;
}

QString pixelText(const QImage &image, double x, double y)
{
	if (image.isNull())
		return QStringLiteral("none");
	const QRgb p = image.pixel(int(image.width() * x), int(image.height() * y));
	return QStringLiteral("%1,%2,%3").arg(qRed(p)).arg(qGreen(p)).arg(qBlue(p));
}

} // namespace

void SelfTest::addOutputInputChecks()
{
	struct State {
		Input *red = nullptr, *output = nullptr, *layout = nullptr;
		uint32_t lag = 0;
		bool shows = false, layer = false;
		QString detail;
	};
	auto st = std::make_shared<State>();
	add(0, [this, st] {
		st->red = engine->addColourInput(Tone, QStringLiteral("output test red"));
		engine->cutDirect(st->red);
		st->output = engine->addOutputInput();
		st->layout = engine->addColourInput(Qt::blue, QStringLiteral("output test layout"));
		Placement quarter;
		quarter.zoom = 0.5;
		quarter.panX = -0.5;
		quarter.panY = 0.5;
		engine->setLayerInput(st->layout, 1, st->output);
		engine->setPlacement(st->layout, 1, quarter);
	});
	add(1000, [this, st] {
		const QImage own = st->output ? render(st->output->source, 1920, 1080) : QImage();
		const QImage layout = st->layout ? render(obs_scene_get_source(st->layout->scene), 1920, 1080) : QImage();
		st->shows = redAt(own, 0.5, 0.5);
		st->layer = redAt(layout, 0.25, 0.25) && !redAt(layout, 0.75, 0.75);
		check(QStringLiteral("Output input: mostra o Programa, tambem como layer"), st->shows && st->layer,
		      QStringLiteral("own %1, layer quarter %2, outside %3")
			      .arg(pixelText(own, 0.5, 0.5), pixelText(layout, 0.25, 0.25), pixelText(layout, 0.75, 0.75)));
		st->lag = engine->frameStats().renderLagged;
		engine->cutDirect(st->output); // on air: it would show itself
	});
	add(1500, [this, st] {
		const QImage own = st->output ? render(st->output->source, 1920, 1080) : QImage();
		st->detail = QStringLiteral("itself on air %1").arg(pixelText(own, 0.5, 0.5));
		st->shows = redAt(own, 0.5, 0.5);
		engine->cutDirect(st->red);
	});
	add(1000, [this, st] {
		engine->cutDirect(st->layout); // on air with itself in a layer
	});
	add(1500, [this, st] {
		const QImage layout = st->layout ? render(obs_scene_get_source(st->layout->scene), 1920, 1080) : QImage();
		const uint32_t lagged = engine->frameStats().renderLagged - st->lag;
		check(QStringLiteral("Output input: no ar segura a ultima imagem (sem disparar), sem perder quadros"),
		      st->shows && redAt(layout, 0.25, 0.25) && lagged == 0,
		      st->detail + QStringLiteral(", as a layer on air %1, lagged %2").arg(pixelText(layout, 0.25, 0.25)).arg(lagged));
		engine->cutDirect(st->red);
		Input *copy = st->output ? engine->inputFromJson(engine->inputJson(st->output), nullptr) : nullptr;
		check(QStringLiteral("Output input: volta com o projeto"), copy && copy->type == InputType::Output,
		      QStringLiteral("type %1").arg(copy ? int(copy->type) : -1));
		for (Input *in : {copy, st->layout, st->output, st->red})
			if (in)
				engine->removeInput(in);
	});
}
