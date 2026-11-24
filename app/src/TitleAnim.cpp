#include "TitleAnim.hpp"

#include <algorithm>
#include <cmath>

namespace TitleAnim {

namespace {

constexpr double Pi = 3.14159265358979323846;

// Progress of one animation `t` seconds into its phase: 0 before its delay, 1 at the end.
double progress(const Title::Motion &m, double t)
{
	if (m.duration <= 0.0)
		return t >= m.delay ? 1.0 : 0.0;
	return ease(m.easing, std::clamp((t - m.delay) / m.duration, 0.0, 1.0));
}

double bounceOut(double x)
{
	const double n = 7.5625, d = 2.75;
	if (x < 1.0 / d)
		return n * x * x;
	if (x < 2.0 / d) {
		x -= 1.5 / d;
		return n * x * x + 0.75;
	}
	if (x < 2.5 / d) {
		x -= 2.25 / d;
		return n * x * x + 0.9375;
	}
	x -= 2.625 / d;
	return n * x * x + 0.984375;
}

// The "In" form of each curve (Out and InOut are made from it).
double curveIn(QLatin1String kind, double x)
{
	if (kind == QLatin1String("quad"))
		return x * x;
	if (kind == QLatin1String("cubic"))
		return x * x * x;
	if (kind == QLatin1String("quart"))
		return x * x * x * x;
	if (kind == QLatin1String("quint"))
		return x * x * x * x * x;
	if (kind == QLatin1String("sine"))
		return 1.0 - std::cos(x * Pi / 2.0);
	if (kind == QLatin1String("expo"))
		return x <= 0.0 ? 0.0 : std::pow(2.0, 10.0 * (x - 1.0));
	if (kind == QLatin1String("circ"))
		return 1.0 - std::sqrt(std::max(0.0, 1.0 - x * x));
	if (kind == QLatin1String("back")) {
		const double c = 1.70158; // goes a little back before it starts (in) / past the end (out)
		return (c + 1.0) * x * x * x - c * x * x;
	}
	if (kind == QLatin1String("bounce"))
		return 1.0 - bounceOut(1.0 - x);
	if (kind == QLatin1String("elastic"))
		return x <= 0.0 ? 0.0 : -std::pow(2.0, 10.0 * x - 10.0) * std::sin((10.0 * x - 10.75) * 2.0 * Pi / 3.0);
	return x;
}

const char *const Kinds[] = {"sine", "quad", "cubic", "quart", "quint", "expo", "circ", "back", "bounce", "elastic"};

} // namespace

double ease(const QString &name, double t)
{
	if (name.isEmpty() || t <= 0.0 || t >= 1.0)
		return std::clamp(t, 0.0, 1.0);
	for (const char *kind : Kinds) {
		const QLatin1String k(kind);
		if (!name.startsWith(k))
			continue;
		const QStringView mode = QStringView(name).mid(k.size());
		if (mode == QLatin1String("In"))
			return curveIn(k, t);
		if (mode == QLatin1String("Out"))
			return 1.0 - curveIn(k, 1.0 - t);
		if (mode == QLatin1String("InOut"))
			return t < 0.5 ? curveIn(k, 2.0 * t) / 2.0 : 1.0 - curveIn(k, 2.0 - 2.0 * t) / 2.0;
		return t;
	}
	return t;
}

QStringList easings()
{
	QStringList list{QStringLiteral("linear")};
	for (const char *kind : Kinds)
		for (const char *mode : {"In", "Out", "InOut"})
			list << QLatin1String(kind) + QLatin1String(mode);
	return list;
}

Plan::Plan(const Title::Document &doc) : canvas(doc.size)
{
	collect(doc.elements, {});
}

void Plan::collect(const QVector<Title::Element> &elements, const QStringList &parents)
{
	for (const Title::Element &e : elements) {
		QStringList chain{e.name};
		chain += parents;
		holders.insert(e.name, chain);
		if (e.cube)
			cubes.insert(e.name);
		if (e.ticker.on && e.kind == Title::Element::Text && !e.name.isEmpty())
			objects.insert(e.name); // its own piece: the strip runs across the box
		const Title::Animations &a = e.animations;
		if (!a.isEmpty() && !e.name.isEmpty()) {
			objects.insert(e.name);
			if (!a.in.isEmpty())
				in.insert(e.name, a.in);
			if (!a.out.isEmpty())
				out.insert(e.name, a.out);
			if (!a.loop.isEmpty())
				continuous.insert(e.name, a.loop);
			if (!a.changeOut.isEmpty())
				changeOut[e.name].insert(e.name, a.changeOut);
			if (!a.changeIn.isEmpty())
				changeIn[e.name].insert(e.name, a.changeIn);
		}
		collect(e.children, chain);
	}
}

double Plan::length(const Board &board)
{
	double end = 0.0;
	for (const Track &track : board)
		for (const Title::Motion &m : track)
			end = std::max(end, m.delay + std::max(0.0, m.duration));
	return end;
}

// A field ("NAME.Text", "LOGO.Source") changes the element NAME: its own change animations and
// those of the groups holding it play.
Plan::Board Plan::changeBoard(const QHash<QString, Board> &boards, const QString &field) const
{
	const int dot = field.lastIndexOf(QLatin1Char('.'));
	const QString element = dot > 0 ? field.left(dot) : field;
	Board board;
	for (const QString &name : holders.value(element, {element})) {
		const auto it = boards.find(name);
		if (it != boards.end())
			board.insert(*it);
	}
	return board;
}

double Plan::changeOutLength(const QString &field) const
{
	return length(changeBoard(changeOut, field));
}

double Plan::changeInLength(const QString &field) const
{
	return length(changeBoard(changeIn, field));
}

bool Plan::hasChange(const QString &field) const
{
	return !changeBoard(changeOut, field).isEmpty() || !changeBoard(changeIn, field).isEmpty();
}

QSet<QString> Plan::changeObjects(const QString &field) const
{
	QSet<QString> set;
	for (const Board &board : {changeBoard(changeOut, field), changeBoard(changeIn, field)})
		for (auto it = board.begin(); it != board.end(); ++it)
			set.insert(it.key());
	return set;
}

bool Plan::fillMoves(const QString &object) const
{
	for (const Title::Motion &m : continuous.value(object))
		if (m.effect == QLatin1String("scroll"))
			return true;
	return false;
}

// `shown`: 1 = as designed, 0 = fully away (before an in, after an out).
void Plan::apply(Pose *pose, const Title::Motion &m, const QRectF &box, double shown) const
{
	const double away = 1.0 - shown;
	const QString &effect = m.effect;
	const QString &dir = m.direction;
	if (effect == QLatin1String("fade")) {
		pose->opacity *= shown;
	} else if (effect == QLatin1String("slide")) {
		// From / to `amount` pixels away on that side; 0: from just outside the picture (measured
		// for GT's Fly: the box's right edge starts at the left edge of the picture).
		const double d = m.amount;
		if (dir == QLatin1String("right"))
			pose->dx += away * (d > 0.0 ? d : canvas.width() - box.left());
		else if (dir == QLatin1String("up"))
			pose->dy -= away * (d > 0.0 ? d : box.bottom());
		else if (dir == QLatin1String("down"))
			pose->dy += away * (d > 0.0 ? d : canvas.height() - box.top());
		else
			pose->dx -= away * (d > 0.0 ? d : box.right());
	} else if (effect == QLatin1String("zoom")) {
		// From `amount` times its size (0: from nothing; 1.1: from 10 % larger) to its size.
		const double s = m.amount + (1.0 - m.amount) * shown;
		pose->sx *= s;
		pose->sy *= s;
	} else if (effect == QLatin1String("grow")) {
		// Grows from one edge the way of `direction` (default: to the right).
		if (dir == QLatin1String("down") || dir == QLatin1String("up")) {
			pose->sy *= shown;
			pose->ay = dir == QLatin1String("down") ? 0.0 : 1.0;
		} else {
			pose->sx *= shown;
			pose->ax = dir == QLatin1String("left") ? 1.0 : 0.0;
		}
	} else if (effect == QLatin1String("wipe")) {
		// Uncovers the way of `direction` (default: to the right).
		if (dir == QLatin1String("left"))
			pose->left = std::max(pose->left, away);
		else if (dir == QLatin1String("down"))
			pose->bottom = std::min(pose->bottom, shown);
		else if (dir == QLatin1String("up"))
			pose->top = std::max(pose->top, away);
		else
			pose->right = std::min(pose->right, shown);
	} else if (effect == QLatin1String("rotate")) {
		pose->rotate += away * (m.amount != 0.0 ? m.amount : 90.0);
	}
}

void Plan::applyContinuous(Pose *pose, const QString &object, double clock) const
{
	for (const Title::Motion &m : continuous.value(object)) {
		if (m.effect == QLatin1String("spin")) {
			// Measured (GT RotateContinuous): a turn around the vertical axis, like a coin.
			const double speed = m.speed > 0.0 ? m.speed : 0.2;
			const double angle = 2.0 * Pi * speed * clock;
			if (cubes.contains(object)) {
				pose->turn = angle; // a cube turns as a box (TitleSource draws its faces)
				pose->turning = true;
			} else {
				pose->sx *= std::cos(angle);
			}
		} else if (m.effect == QLatin1String("scroll")) {
			// Measured (GT FillOffset): the fill runs to the right about one box width per second.
			pose->fillShift = (m.speed > 0.0 ? m.speed : 1.0) * clock;
			pose->fillMoves = true;
		} else if (m.effect == QLatin1String("blink")) {
			const double speed = m.speed > 0.0 ? m.speed : 1.0;
			if (std::fmod(clock * speed, 1.0) >= 0.5)
				pose->opacity = 0.0;
		} else if (m.effect == QLatin1String("pulse")) {
			// Grows by `amount` and back, `speed` times per second.
			const double amount = m.amount > 0.0 ? m.amount : 0.05;
			const double speed = m.speed > 0.0 ? m.speed : 1.0;
			const double s = 1.0 + amount * (1.0 - std::cos(2.0 * Pi * speed * clock)) / 2.0;
			pose->sx *= s;
			pose->sy *= s;
		}
	}
}

Pose Plan::play(const QString &object, const QRectF &box, const Board &board, bool entering, double t,
		double clock) const
{
	Pose pose;
	for (const Title::Motion &m : board.value(object)) {
		const double p = progress(m, t);
		apply(&pose, m, box, entering ? p : 1.0 - p);
	}
	applyContinuous(&pose, object, clock);
	return pose;
}

Pose Plan::pose(const QString &object, const QRectF &box, Phase phase, double t, double clock) const
{
	if (phase == Phase::In)
		return play(object, box, in, true, t, clock);
	if (phase == Phase::Out)
		return play(object, box, out, false, t, clock);
	return play(object, box, {}, true, t, clock);
}

Pose Plan::changePose(const QString &object, const QRectF &box, const QString &field, double t, double clock,
		      bool *old) const
{
	const double outLen = changeOutLength(field);
	*old = t < outLen;
	if (*old)
		return play(object, box, changeBoard(changeOut, field), false, t, clock);
	return play(object, box, changeBoard(changeIn, field), true, t - outLen, clock);
}

} // namespace TitleAnim
