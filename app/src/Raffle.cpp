#include "Raffle.hpp"

#include <QCoreApplication>
#include <QJsonArray>
#include <QRandomGenerator>

#include <algorithm>
#include <vector>

QJsonObject RaffleSettings::toJson() const
{
	QJsonObject o;
	o["mode"] = mode == Mode::Names ? QStringLiteral("names") : QStringLiteral("numbers");
	o["style"] = style == Style::Wheel ? QStringLiteral("wheel") : QStringLiteral("shuffle");
	o["spin"] = spinSeconds;
	o["min"] = min;
	o["max"] = max;
	o["pad"] = pad;
	o["noRepeat"] = noRepeat;
	QJsonArray h;
	for (int n : history)
		h.append(n);
	o["history"] = h;
	o["names"] = QJsonArray::fromStringList(names);
	o["result"] = result;
	return o;
}

RaffleSettings RaffleSettings::fromJson(const QJsonObject &o)
{
	RaffleSettings s;
	s.mode = o["mode"].toString() == QLatin1String("names") ? Mode::Names : Mode::Numbers;
	s.style = o["style"].toString() == QLatin1String("wheel") ? Style::Wheel : Style::Shuffle;
	s.spinSeconds = std::clamp(o["spin"].toInt(s.spinSeconds), 3, 30);
	s.min = std::clamp(o["min"].toInt(s.min), 0, MaxNumber);
	s.max = std::clamp(o["max"].toInt(s.max), 0, MaxNumber);
	s.pad = o["pad"].toBool(s.pad);
	s.noRepeat = o["noRepeat"].toBool(s.noRepeat);
	for (const QJsonValue &v : o["history"].toArray())
		s.history.append(v.toInt());
	for (const QJsonValue &v : o["names"].toArray())
		if (v.isString() && !v.toString().isEmpty())
			s.names.append(v.toString());
	s.result = o["result"].toString();
	return s;
}

QString RaffleSettings::format(int number) const
{
	return pad ? QStringLiteral("%1").arg(number, 2, 10, QLatin1Char('0')) : QString::number(number);
}

int RaffleSettings::available() const
{
	if (mode == Mode::Names)
		return int(names.size());
	if (!rangeValid())
		return -1;
	int count = max - min + 1;
	if (noRepeat) {
		QList<int> drawn = history;
		std::sort(drawn.begin(), drawn.end());
		drawn.erase(std::unique(drawn.begin(), drawn.end()), drawn.end());
		for (int n : drawn)
			if (n >= min && n <= max)
				count--;
	}
	return count;
}

void RaffleSettings::reset()
{
	history.clear();
	result.clear();
}

QStringList RaffleSettings::pool() const
{
	if (mode == Mode::Names)
		return names.size() <= MaxWheel ? names : QStringList();
	const int left = available();
	if (left < 0 || left > MaxWheel)
		return {};
	QList<int> drawn = history;
	std::sort(drawn.begin(), drawn.end());
	QStringList out;
	for (int n = min; n <= max; n++)
		if (!noRepeat || !std::binary_search(drawn.begin(), drawn.end(), n))
			out << format(n);
	return out;
}

namespace Raffle {

bool draw(RaffleSettings *s, Draw *out, QString *problem, int sampleSize)
{
	QRandomGenerator *random = QRandomGenerator::global();
	if (s->style == RaffleSettings::Style::Wheel) {
		const int left = s->available();
		if (left > RaffleSettings::MaxWheel) {
			*problem = QCoreApplication::translate("Raffle", "The wheel takes up to %1 entries: use Shuffle or a smaller range.")
					   .arg(RaffleSettings::MaxWheel);
			return false;
		}
		out->pool = s->pool();
	}
	QStringList pool;
	if (s->mode == RaffleSettings::Mode::Names) {
		if (s->names.isEmpty()) {
			*problem = QCoreApplication::translate("Raffle", "Add at least one name before drawing.");
			return false;
		}
		const int at = int(random->bounded(qint64(s->names.size())));
		out->winner = s->names[at];
		out->winnerIndex = at;
		pool = s->names;
		if (s->noRepeat)
			s->names.removeAt(at);
	} else {
		if (!s->rangeValid()) {
			*problem = QCoreApplication::translate("Raffle", "Check the range before drawing.");
			return false;
		}
		std::vector<int> numbers;
		numbers.reserve(size_t(s->max - s->min + 1));
		QList<int> drawn = s->history;
		std::sort(drawn.begin(), drawn.end());
		for (int n = s->min; n <= s->max; n++)
			if (!s->noRepeat || !std::binary_search(drawn.begin(), drawn.end(), n))
				numbers.push_back(n);
		if (numbers.empty()) {
			*problem = QCoreApplication::translate("Raffle", "Every number in this range has been drawn.");
			return false;
		}
		const size_t winnerAt = size_t(random->bounded(qint64(numbers.size())));
		const int winner = numbers[winnerAt];
		out->winner = s->format(winner);
		out->winnerIndex = int(winnerAt); // `numbers` is the wheel's order (from the lowest, the drawn left out)
		s->history.append(winner);
		// The shuffle shows a sample: a few dozen swaps happen in 5 s, whatever the range.
		for (int i = 0; i < sampleSize && !numbers.empty(); i++) {
			const size_t at = size_t(random->bounded(qint64(numbers.size())));
			pool << s->format(numbers[at]);
			numbers[at] = numbers.back();
			numbers.pop_back();
		}
	}
	// A shuffled sample of the pool (names: all of them up to sampleSize).
	for (qsizetype i = pool.size() - 1; i > 0; i--)
		pool.swapItemsAt(i, qsizetype(random->bounded(qint64(i + 1))));
	if (pool.size() > sampleSize)
		pool = pool.mid(0, sampleSize);
	out->shuffle = pool;
	s->result = out->winner;
	return true;
}

QStringList namesFromText(const QString &text)
{
	QStringList names;
	for (const QString &line : text.split(QLatin1Char('\n'))) {
		const QString name = line.trimmed().toUpper();
		if (!name.isEmpty())
			names << name;
	}
	return names;
}

} // namespace Raffle
