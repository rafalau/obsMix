#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>
#include <QStringList>

// A Raffle input (docs/32): draws a number from a range or a name from a list, shown with a
// shuffle animation and confetti by the "obsmix_raffle" source (RaffleSource). This is only the
// set-up and the drawing itself, with no video: the engine keeps it in the source's settings
// ("raffle", JSON), so it is saved with the project and cloned like any other setting.
struct RaffleSettings {
	enum class Mode { Numbers, Names };
	// How it is drawn on screen: the value shuffling (5 s), or a wheel of every entry still in the draw.
	enum class Style { Shuffle, Wheel };
	Mode mode = Mode::Numbers;
	Style style = Style::Shuffle;
	int spinSeconds = 8; // Wheel: 5, 8 or 12
	int min = 1;
	int max = 50;
	bool pad = true;      // numbers shown with at least two digits (07)
	bool noRepeat = true; // a number / name already drawn is not drawn again
	QList<int> history;   // numbers drawn, in order (shown on screen under the result)
	QStringList names;    // one per line, upper case; with noRepeat a drawn name leaves the list
	QString result;       // what the screen shows when not drawing (empty: "--")

	static constexpr int MaxNumber = 999999;
	static constexpr int MaxPool = 1000000; // numbers in a range
	static constexpr int MaxWheel = 360;    // entries a wheel can show

	QJsonObject toJson() const;
	static RaffleSettings fromJson(const QJsonObject &o);

	QString format(int number) const;
	bool rangeValid() const { return min >= 0 && max <= MaxNumber && min <= max && max - min + 1 <= MaxPool; }
	// Numbers / names still to be drawn (-1: the range is wrong).
	int available() const;
	// History cleared, screen back to "--" (Reset, a new mode or range).
	void reset();
	// The entries still in the draw, in order (names as listed, numbers from the lowest): what a wheel
	// shows. Empty when there are more than MaxWheel.
	QStringList pool() const;
};

namespace Raffle {

// One draw: the winner and up to `sampleSize` other entries shown while it shuffles.
struct Draw {
	QString winner;
	QStringList shuffle;
	QStringList pool;     // Wheel: the entries on the wheel as it spins (before the winner leaves it)
	int winnerIndex = -1; // Wheel: the winner's slice
};

// Picks the winner (QRandomGenerator::global) and records it in `settings` (history, names,
// result). False with `problem` (operator text) when there is nothing to draw.
bool draw(RaffleSettings *settings, Draw *out, QString *problem, int sampleSize = 64);

// Names typed in the window: one per line, trimmed, empty lines out, upper case.
QStringList namesFromText(const QString &text);

} // namespace Raffle
