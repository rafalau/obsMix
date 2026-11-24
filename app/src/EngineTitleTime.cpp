// Title fields that show the date / time now or a countdown (docs/14): their text is worked out 4
// times a second and sent to the title only when it changed (setTitleValues), so a clock showing
// seconds redraws the title once a second.
#include "Engine.hpp"

#include <QDateTime>
#include <QLocale>
#include <QTime>

#include <algorithm>

namespace {

QString key(const Input *input, const QString &field)
{
	return QStringLiteral("%1/%2").arg(input->id).arg(field);
}

// "HH:mm:ss" / "mm:ss" / "ss" for a length of time; the biggest unit shown is not wrapped (90
// minutes as "mm:ss" is 90:00), so a long countdown still reads right.
QString formatLength(qint64 ms, const QString &format)
{
	const qint64 seconds = std::max<qint64>(0, (ms + 999) / 1000); // 4.2 s left shows 5, 0 only at the end
	const bool hours = format.contains(QLatin1String("HH")), minutes = format.contains(QLatin1String("mm"));
	const qint64 h = hours ? seconds / 3600 : 0;
	const qint64 m = minutes ? (hours ? (seconds / 60) % 60 : seconds / 60) : 0;
	const qint64 s = (hours || minutes) ? seconds % 60 : seconds;
	QString out = format;
	out.replace(QLatin1String("HH"), QStringLiteral("%1").arg(h, 2, 10, QLatin1Char('0')));
	out.replace(QLatin1String("mm"), QStringLiteral("%1").arg(m, 2, 10, QLatin1Char('0')));
	out.replace(QLatin1String("ss"), QStringLiteral("%1").arg(s, 2, 10, QLatin1Char('0')));
	return out;
}

} // namespace

QString Engine::timeValue(const Input *input, const QString &field, const TitleBinding &b) const
{
	const QDateTime now = QDateTime::currentDateTime();
	if (b.kind == TitleBinding::Kind::Clock)
		return (b.language.isEmpty() ? QLocale::system() : QLocale(b.language))
			.toString(now, b.timeFormat.isEmpty() ? QStringLiteral("HH:mm:ss") : b.timeFormat);

	// Countdown to a time of day: always live (like a clock), to the next time it is that time.
	if (!b.stopTime.isEmpty()) {
		const QTime stop = QTime::fromString(b.stopTime, QStringLiteral("HH:mm:ss"));
		if (stop.isValid()) {
			QDateTime target(now.date(), stop);
			qint64 left = now.msecsTo(target);
			if (left < 0)
				left = 0; // that time has passed today: it stays at zero
			return formatLength(left, b.timeFormat);
		}
	}
	// Countdown of a duration: started / paused / reset by the operator.
	qint64 counted = 0;
	const auto it = countdowns.find(key(input, field));
	if (it != countdowns.end()) {
		counted = it->second.before;
		if (it->second.running)
			counted += QDateTime::currentMSecsSinceEpoch() - it->second.startedAt;
	}
	counted = std::min(counted, b.durationMs);
	return formatLength(b.countUp ? counted : b.durationMs - counted, b.timeFormat);
}

void Engine::tickTitleTimes()
{
	for (const auto &owned : inputList) {
		Input *input = owned.get();
		if (input->type != InputType::Title)
			continue;
		const QHash<QString, TitleBinding> bindings = titleBindings(input);
		QHash<QString, QString> values;
		for (auto it = bindings.begin(); it != bindings.end(); ++it) {
			if (it->kind == TitleBinding::Kind::Data)
				continue;
			values.insert(it.key(), timeValue(input, it.key(), it.value()));
			// A countdown that reached its end stops there.
			if (it->kind == TitleBinding::Kind::Countdown && it->stopTime.isEmpty()) {
				auto c = countdowns.find(key(input, it.key()));
				if (c != countdowns.end() && c->second.running &&
				    c->second.before + QDateTime::currentMSecsSinceEpoch() - c->second.startedAt >= it->durationMs) {
					c->second.running = false;
					c->second.before = it->durationMs;
					emit stateChanged();
				}
			}
		}
		if (!values.isEmpty())
			setTitleValues(input, values); // sends only what changed
	}
}

void Engine::countdownStart(Input *input, const QString &field)
{
	if (!input)
		return;
	CountdownState &c = countdowns[key(input, field)];
	const TitleBinding b = titleBindings(input).value(field);
	if (c.before >= b.durationMs)
		c.before = 0; // finished: Start runs it again from the beginning
	if (!c.running) {
		c.running = true;
		c.startedAt = QDateTime::currentMSecsSinceEpoch();
	}
	tickTitleTimes();
	emit stateChanged();
}

void Engine::countdownPause(Input *input, const QString &field)
{
	if (!input)
		return;
	CountdownState &c = countdowns[key(input, field)];
	if (c.running) {
		c.before += QDateTime::currentMSecsSinceEpoch() - c.startedAt;
		c.running = false;
	}
	tickTitleTimes();
	emit stateChanged();
}

void Engine::countdownReset(Input *input, const QString &field)
{
	if (!input)
		return;
	countdowns.erase(key(input, field));
	tickTitleTimes();
	emit stateChanged();
}

bool Engine::countdownRunning(const Input *input, const QString &field) const
{
	if (!input)
		return false;
	const auto it = countdowns.find(key(input, field));
	return it != countdowns.end() && it->second.running;
}
