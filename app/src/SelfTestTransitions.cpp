// --selftest: the transition effects (docs/36). obsMix's own (Zoom, Cube...) compile, are changing the
// picture half way and end on the new input; a Stinger button reads its video's length and switches the Output.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "ShaderTransitions.hpp"
#include "Title.hpp"
#include "TransitionEffects.hpp"
#include "VideoFrames.hpp"

#include <QDir>
#include <QFile>
#include <QImage>

#include <memory>

namespace {

struct TransitionTest {
	QString clear; // the see-through stinger
	QString title; // the title stinger (Stinger 2)
	qint64 titleLength = -1;
	QColor titleMiddle;
	std::unique_ptr<VideoFrames> frames;
	QMap<qint64, QImage> seen;
	bool before = false, after = false;
	Input *red = nullptr, *blue = nullptr;
	QStringList mixed;  // effects that were changing half way
	QStringList failed; // effects that did not (with what they showed)
	QStringList ended;  // effects that did not end on the new input
};

// A green title over the whole picture: fades in in 0.3 s, holds, fades out from 0.4 s to 0.7 s of its
// TransitionOut. As a stinger it runs 1 s and covers everything from 0.3 s to 0.7 s.
QString writeStingerTitle()
{
	Title::Document doc;
	Title::Element bar;
	bar.kind = Title::Element::Rectangle;
	bar.name = QStringLiteral("Cover");
	bar.rect = QRectF(0, 0, 1920, 1080);
	bar.fill.kind = Title::Brush::Solid;
	bar.fill.color = QColor(0, 200, 0);
	Title::Motion in;
	in.effect = QStringLiteral("fade");
	in.duration = 0.3;
	Title::Motion out = in;
	out.delay = 0.4;
	bar.animations.in << in;
	bar.animations.out << out;
	doc.elements << bar;
	const QString path = QDir::temp().filePath(QStringLiteral("obsmix-selftest-stinger.obstitle"));
	QString error;
	return Title::save(doc, path, &error) ? path : QString();
}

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
		      TransitionEffects::stingerIndex(slot.typeId) == 3 && slot.stingerLengthMs > 1000 &&
			      engine->slotRunMs(3) == int(slot.stingerLengthMs) + 250 && switched,
		      QStringLiteral("type %1, video %2 ms, runs %3 ms, switched %4")
			      .arg(slot.typeId)
			      .arg(slot.stingerLengthMs)
			      .arg(engine->slotRunMs(3))
			      .arg(switched));
	});
	// The cut point: with a see-through stinger the picture underneath is the old one until that moment and the
	// new one from it. And the Stinger window's pictures are the frames of the moments asked for.
	add(0, [this, st] {
		st->clear = QDir::temp().filePath(QStringLiteral("obsmix-selftest-stinger.mov"));
		const bool written = writeTestVideo(st->clear, 50, [](int x, int y, int n) {
			return x == 0 && y == 0 ? 0xFF000000u + uint32_t(n * 4) : 0u; // 2 s, see-through but a quarter; its blue is n * 4
		});
		StingerSettings stinger;
		stinger.path = st->clear;
		stinger.pointMs = 1200;
		engine->setSlotStinger(3, stinger);
		st->frames = std::make_unique<VideoFrames>();
		QObject::connect(st->frames.get(), &VideoFrames::frameReady, this,
				 [st](const QString &, qint64 ms, const QImage &image) { st->seen[ms] = image; });
		st->frames->open(written ? st->clear : QString());
		engine->cutDirect(st->red);
	});
	add(700, [st] { st->frames->request(1200); });
	add(400, [st] { st->frames->request(219); });
	add(400, [this, st] {
		engine->setPreview(st->blue);
		engine->transition(3);
	});
	auto under = [](bool wantBlue) { // the right half: the stinger is clear there
		OBSSourceAutoRelease output = obs_get_output_source(0);
		const QImage image = render(output, 1920, 1080);
		const QColor c = image.isNull() ? QColor() : image.pixelColor(1600, 900);
		return wantBlue ? c.blue() > 200 && c.red() < 60 : c.red() > 200 && c.blue() < 60;
	};
	add(1050, [st, under] { st->before = under(false); });
	add(300, [this, st, under] {
		st->after = under(true);
		check(QStringLiteral("stinger: a imagem de baixo troca no ponto de corte escolhido (1200 ms)"), st->before && st->after,
		      QStringLiteral("old picture at ~1050 ms %1, new at ~1350 ms %2").arg(st->before).arg(st->after));
		// 1200 ms = frame 30 (blue 120); 219 ms = still frame 5 (blue 20).
		const QImage a = st->seen.value(1200), b = st->seen.value(219);
		const QColor ca = a.isNull() ? QColor() : a.pixelColor(40, 40), cb = b.isNull() ? QColor() : b.pixelColor(40, 40);
		const int clear = a.isNull() ? -1 : a.pixelColor(300, 170).alpha();
		check(QStringLiteral("stinger: a janela mostra o quadro do instante escolhido, com a transparencia"),
		      ca.blue() == 120 && cb.blue() == 20 && ca.alpha() == 255 && clear == 0,
		      QStringLiteral("frame at 1200 ms: blue %1 (120), at 219 ms: %2 (20), clear part alpha %3")
			      .arg(ca.blue())
			      .arg(cb.blue())
			      .arg(clear));
	});
	// A title as Stinger 2: it runs TransitionIn then TransitionOut (1 s, no quarter second added), covers the
	// screen in between and the picture underneath switches at its cut point.
	add(1500, [this, st] {
		st->title = writeStingerTitle();
		StingerSettings stinger;
		stinger.path = st->title;
		stinger.pointMs = 500;
		engine->setStingerBank(1, stinger);
		engine->setSlotType(3, QStringLiteral("Stinger2"));
		engine->cutDirect(st->red);
	});
	add(1500, [this, st] {
		st->titleLength = engine->slot(3).stingerLengthMs;
		engine->setPreview(st->blue);
		engine->transition(3);
	});
	add(500, [st] {
		OBSSourceAutoRelease top = obs_get_output_source(9); // the stinger channel, above everything
		const QImage image = render(top, 1920, 1080);
		st->titleMiddle = image.isNull() ? QColor() : image.pixelColor(960, 540);
	});
	add(1000, [this, st] {
		OBSSourceAutoRelease output = obs_get_output_source(0);
		const QImage image = render(output, 1920, 1080);
		const QColor end = image.isNull() ? QColor() : image.pixelColor(960, 540);
		const QColor &mid = st->titleMiddle;
		check(QStringLiteral("stinger de titulo: dura TransitionIn + Out, cobre a tela no meio e termina na imagem nova"),
		      !st->title.isEmpty() && st->titleLength == 1000 && engine->slotRunMs(3) == 1000 && mid.green() > 170 &&
			      mid.red() < 60 && mid.blue() < 60 && mid.alpha() > 230 && engine->program() == st->blue && end.blue() > 200 && end.green() < 60,
		      QStringLiteral("length %1 ms, runs %2 ms, middle %3, end %4")
			      .arg(st->titleLength)
			      .arg(engine->slotRunMs(3))
			      .arg(mid.name(), end.name()));
	});
	add(300, [this, st] {
		engine->removeSlotStinger(3);
		const TransitionSlot &slot = engine->slot(3);
		check(QStringLiteral("stinger: remover tira o video e o botao volta ao Fade"),
		      slot.typeId == QLatin1String("Fade") && slot.stinger.path.isEmpty() && slot.stingerLengthMs < 0,
		      QStringLiteral("type %1, file '%2'").arg(slot.typeId, slot.stinger.path));
		st->frames.reset();
		QFile::remove(st->clear);
		QFile::remove(st->title);
		// Back as it was: a plain button 4 and nothing of the test left on air.
		engine->setStingerBank(3, {}); // the see-through one (setSlotStinger(3, ...): Stinger 4)
		engine->cutDirect(st->red);
		engine->setSlotType(3, QStringLiteral("Swipe"));
		engine->removeInput(st->blue);
		engine->removeInput(st->red);
	});
}
