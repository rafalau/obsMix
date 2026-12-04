// --selftest: the transition effects (docs/36). obsMix's own (Zoom, Cube...) compile, are changing the
// picture half way and end on the new input; a Stinger button reads its video's length and switches the Output.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "ShaderTransitions.hpp"

#include <QImage>

#include <memory>

namespace {

struct TransitionTest {
	Input *red = nullptr, *blue = nullptr;
	QStringList mixed;  // effects that were changing half way
	QStringList failed; // effects that did not (with what they showed)
	QStringList ended;  // effects that did not end on the new input
};

// Mostly-red and mostly-blue pixels of a picture (every 16th; the Output is drawn at its full size).
std::pair<int, int> redBlue(const QImage &image)
{
	int red = 0, blue = 0;
	for (int y = 0; y < image.height(); y += 16)
		for (int x = 0; x < image.width(); x += 16) {
			const QRgb p = image.pixel(x, y);
			if (qRed(p) > 150 && qBlue(p) < 100)
				red++;
			else if (qBlue(p) > 150 && qRed(p) < 100)
				blue++;
		}
	return {red, blue};
}

const char *const OwnEffects[] = {"Zoom", "CrossZoom", "Fly", "FlyRotate", "Merge", "Cube", "CubeZoom"};

} // namespace

void SelfTest::addTransitionChecks()
{
	auto st = std::make_shared<TransitionTest>();
	add(0, [this, st] {
		st->red = engine->addColourInput(Qt::red, QStringLiteral("selftest red"));
		st->blue = engine->addColourInput(Qt::blue, QStringLiteral("selftest blue"));
		engine->cutDirect(st->red);
	});
	for (const char *effect : OwnEffects) {
		// From whichever is on air to the other one, 2 s; looked at after 1 s, then at the end.
		add(400, [this, st, effect] {
			Input *to = engine->program() == st->red ? st->blue : st->red;
			engine->setPreview(to);
			engine->transitionEffect(QString::fromLatin1(effect), 2000);
		});
		add(1000, [this, st, effect] {
			OBSSourceAutoRelease output = obs_get_output_source(0);
			const auto [red, blue] = redBlue(render(output, 1920, 1080));
			const int total = (1920 / 16) * (1080 / 16);
			// Half way it is neither the old picture alone nor the new one (both, blended or blurred).
			if (red < total * 9 / 10 && blue < total * 9 / 10)
				st->mixed << QString::fromLatin1(effect);
			else
				st->failed << QStringLiteral("%1 (red %2, blue %3)").arg(QLatin1String(effect)).arg(red).arg(blue);
		});
		add(1300, [this, st, effect] {
			OBSSourceAutoRelease output = obs_get_output_source(0);
			const auto [red, blue] = redBlue(render(output, 1920, 1080));
			const bool blueOn = engine->program() == st->blue;
			const int total = (1920 / 16) * (1080 / 16);
			if ((blueOn ? blue : red) < total * 9 / 10)
				st->ended << QString::fromLatin1(effect);
		});
	}
	add(0, [this, st] {
		check(QStringLiteral("transicoes proprias: compilam e no meio nao e so a imagem antiga nem so a nova"),
		      ShaderTransitions::failedCount() == 0 && st->failed.isEmpty(),
		      QStringLiteral("shaders %1 ok / %2 failed; mixed: %3; not: %4")
			      .arg(ShaderTransitions::compiledCount())
			      .arg(ShaderTransitions::failedCount())
			      .arg(st->mixed.join(QLatin1Char(' ')), st->failed.join(QStringLiteral(", "))));
		check(QStringLiteral("transicoes proprias: terminam na imagem nova inteira"), st->ended.isEmpty(),
		      QStringLiteral("not ending on the new picture: %1").arg(st->ended.join(QLatin1Char(' '))));
		// A Stinger on button 4 with the first test video, the switch half a second in.
		StingerSettings stinger;
		stinger.path = files.value(0);
		stinger.pointMs = 500;
		engine->setSlotStinger(3, stinger);
	});
	add(2500, [this, st] {
		const TransitionSlot &slot = engine->slot(3);
		Input *to = engine->program() == st->red ? st->blue : st->red;
		engine->setPreview(to);
		engine->transition(3);
		const bool switched = engine->program() == to;
		check(QStringLiteral("stinger: le a duracao do video e corta"),
		      slot.typeId == QLatin1String("Stinger") && slot.stingerLengthMs > 1000 &&
			      engine->slotRunMs(3) == int(slot.stingerLengthMs) + 250 && switched,
		      QStringLiteral("type %1, video %2 ms, runs %3 ms, switched %4")
			      .arg(slot.typeId)
			      .arg(slot.stingerLengthMs)
			      .arg(engine->slotRunMs(3))
			      .arg(switched));
	});
	add(1500, [this, st] {
		// Back as it was: a plain button 4 and nothing of the test left on air.
		engine->cutDirect(st->red);
		engine->setSlotType(3, QStringLiteral("Swipe"));
		engine->removeInput(st->blue);
		engine->removeInput(st->red);
	});
}
