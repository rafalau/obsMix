// --selftest: Raffle (docs/32): no repeats until the range runs out, the screen draws (background,
// the value), the shuffle lands on the winner, the set-up comes back with the project.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "Raffle.hpp"
#include "RaffleSource.hpp"
#include "RaffleWheel.hpp"

#include <QRandomGenerator>

#include <QImage>
#include <QSet>

namespace {

// Pixels much darker than the light background: the value's dark text.
int darkPixels(const QImage &image)
{
	int dark = 0;
	for (int y = 0; y < image.height(); y += 2) {
		const QRgb *line = reinterpret_cast<const QRgb *>(image.constScanLine(y));
		for (int x = 0; x < image.width(); x += 2)
			if (qGray(line[x]) < 60)
				dark++;
	}
	return dark;
}

} // namespace

void SelfTest::addRaffleChecks()
{
	// The draw itself: 1..10 without repeats gives each number once, then refuses.
	add(0, [this] {
		RaffleSettings s;
		s.min = 1;
		s.max = 10;
		QSet<QString> seen;
		bool ok = true;
		for (int i = 0; i < 10; i++) {
			Raffle::Draw d;
			QString problem;
			ok = ok && Raffle::draw(&s, &d, &problem) && !seen.contains(d.winner) && !d.shuffle.isEmpty();
			seen.insert(d.winner);
		}
		Raffle::Draw d;
		QString problem;
		const bool refused = !Raffle::draw(&s, &d, &problem) && !problem.isEmpty();
		RaffleSettings names;
		names.mode = RaffleSettings::Mode::Names;
		names.names = Raffle::namesFromText(QStringLiteral(" ana \n\nbruno\n"));
		const bool name = Raffle::draw(&names, &d, &problem) && (d.winner == QLatin1String("ANA") || d.winner == QLatin1String("BRUNO")) &&
				  names.names.size() == 1;
		check(QStringLiteral("sorteio: sem repetir ate acabar, nomes saem da lista"), ok && seen.size() == 10 && refused && name,
		      QStringLiteral("%1 distinct of 10, 11th refused: %2, names: %3").arg(seen.size()).arg(refused).arg(name));
	});
	// The screen: the input draws its background and a value; a draw lands on the winner.
	add(0, [this] {
		raffleIn = engine->addRaffleInput(RaffleSettings::Mode::Numbers);
		RaffleSettings s = engine->raffle(raffleIn);
		s.min = 7;
		s.max = 7; // one number: the winner is known
		engine->setRaffle(raffleIn, s);
		lagBefore = obs_get_lagged_frames();
	});
	add(600, [this] {
		const QImage idle = raffleIn ? render(raffleIn->source, 960, 540) : QImage();
		raffleIdleDark = darkPixels(idle);
		const QRgb corner = idle.isNull() ? 0 : idle.pixel(4, idle.height() - 4);
		raffleCreateLag = obs_get_lagged_frames() - lagBefore; // making the screen (logged only: startup)
		lagBefore = obs_get_lagged_frames();
		raffleBackground = !idle.isNull() && qBlue(corner) > 200 && qGreen(corner) > 200;
		QString problem;
		raffleDrew = raffleIn && engine->raffleDraw(raffleIn, &problem) && engine->raffleDrawing(raffleIn);
		QString again;
		raffleBusy = raffleIn && !engine->raffleDraw(raffleIn, &again); // still shuffling
	});
	add(RaffleSource::DrawMs + 600, [this] {
		const bool landed = raffleIn && !engine->raffleDrawing(raffleIn);
		const QImage shown = raffleIn ? render(raffleIn->source, 960, 540) : QImage();
		const RaffleSettings s = engine->raffle(raffleIn);
		const uint32_t lagged = obs_get_lagged_frames() - lagBefore;
		check(QStringLiteral("sorteio: tela desenha, embaralha e para no vencedor"),
		      raffleBackground && raffleIdleDark > 50 && darkPixels(shown) > 50 && raffleDrew && raffleBusy && landed &&
			      s.result == QLatin1String("07") && s.history == QList<int>{7} && lagged == 0,
		      QStringLiteral("background %1, text px %2/%3, drew %4, busy %5, landed %6, result '%7', lagged while drawing %8 "
				     "(making it %9)")
			      .arg(raffleBackground)
			      .arg(raffleIdleDark)
			      .arg(darkPixels(shown))
			      .arg(raffleDrew)
			      .arg(raffleBusy)
			      .arg(landed)
			      .arg(s.result)
			      .arg(lagged)
			      .arg(raffleCreateLag));
		// The project brings it back as it was; Reset clears it.
		Input *copy = raffleIn ? engine->inputFromJson(engine->inputJson(raffleIn), nullptr) : nullptr;
		const RaffleSettings back = engine->raffle(copy);
		engine->raffleReset(raffleIn);
		const RaffleSettings reset = engine->raffle(raffleIn);
		check(QStringLiteral("sorteio: volta com o projeto, Reset limpa"),
		      copy && copy->type == InputType::Raffle && back.min == 7 && back.history == QList<int>{7} &&
			      back.result == QLatin1String("07") && reset.history.isEmpty() && reset.result.isEmpty(),
		      QStringLiteral("copy %1, history %2, after reset %3").arg(copy != nullptr).arg(back.history.size()).arg(reset.history.size()));
		if (copy)
			engine->removeInput(copy);
		if (raffleIn)
			engine->removeInput(raffleIn);
		raffleIn = nullptr;
	});
}

void SelfTest::addRaffleWheelChecks()
{
	// The landing angle brings the winner's slice under the pointer, from anywhere, for any size.
	add(0, [this] {
		QRandomGenerator random(42);
		int wrong = 0;
		for (int i = 0; i < 2000; i++) {
			const int slices = 1 + int(random.bounded(360));
			const int slice = int(random.bounded(slices));
			const double from = random.bounded(3600.0) - 1800.0;
			const double offset = random.bounded(0.7) - 0.35;
			const double angle = RaffleWheel::landingAngle(from, slice, slices, offset, 5);
			if (RaffleWheel::sliceAt(angle, slices) != slice || angle - from < 5 * 360.0 || angle - from >= 6 * 360.0)
				wrong++;
		}
		check(QStringLiteral("roleta: ponteiro para na fatia sorteada"), wrong == 0, QStringLiteral("%1 of 2000 wrong").arg(wrong));
	});
	// A wheel of names spins for its time, lands on the winner, the name leaves the list, no frame lost.
	add(0, [this] {
		wheelIn = engine->addRaffleInput(RaffleSettings::Mode::Names);
		RaffleSettings s = engine->raffle(wheelIn);
		s.style = RaffleSettings::Style::Wheel;
		s.spinSeconds = 5;
		s.names = Raffle::namesFromText(QStringLiteral("ana\nbruno\ncarla\ndavi\neva\nfabio\ngabi\nhugo"));
		engine->setRaffle(wheelIn, s);
	});
	add(600, [this] {
		lagBefore = obs_get_lagged_frames();
		QString problem;
		raffleDrew = wheelIn && engine->raffleDraw(wheelIn, &problem);
		raffleBusy = wheelIn && engine->raffleDrawing(wheelIn);
	});
	add(2500, [this] { raffleBusy = raffleBusy && wheelIn && engine->raffleDrawing(wheelIn); }); // still spinning at 2.5 s
	add(3200, [this] {
		const RaffleSettings s = engine->raffle(wheelIn);
		const bool landed = wheelIn && !engine->raffleDrawing(wheelIn);
		const QImage shown = wheelIn ? render(wheelIn->source, 960, 540) : QImage();
		const uint32_t lagged = obs_get_lagged_frames() - lagBefore;
		const bool known = QStringList{"ANA", "BRUNO", "CARLA", "DAVI", "EVA", "FABIO", "GABI", "HUGO"}.contains(s.result);
		check(QStringLiteral("roleta: gira, para no vencedor, nome sai da lista"),
		      raffleDrew && raffleBusy && landed && known && s.names.size() == 7 && !s.names.contains(s.result) &&
			      !shown.isNull() && lagged == 0,
		      QStringLiteral("drew %1, spinning %2, landed %3, winner '%4', names left %5, lagged %6")
			      .arg(raffleDrew)
			      .arg(raffleBusy)
			      .arg(landed)
			      .arg(s.result)
			      .arg(s.names.size())
			      .arg(lagged));
		if (wheelIn)
			engine->removeInput(wheelIn);
		wheelIn = nullptr;
	});
}
