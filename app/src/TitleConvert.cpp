// GT storyboards -> obsMix's own animations (docs/14). GT keeps every animation in storyboards that
// point at elements by name; obsMix keeps them on the element they move. Read once, when a .gtzip
// (or an .obstitle version 1, which copied GT's storyboards) is opened. The numbers are the ones
// measured (see TitleAnim.cpp).
#include "Title.hpp"

namespace Title {
namespace {

Element *findElement(QVector<Element> &elements, const QString &name)
{
	for (Element &e : elements) {
		if (e.name == name)
			return &e;
		if (Element *child = findElement(e.children, name))
			return child;
	}
	return nullptr;
}

// GT "CubicEasingIn" -> "cubicIn"; anything else is linear (GT's default).
QString easing(const QString &gt)
{
	const int at = gt.indexOf(QLatin1String("Easing"));
	if (at < 0)
		return QString();
	static const QHash<QString, QString> kinds{{QStringLiteral("Quadratic"), QStringLiteral("quad")},
						   {QStringLiteral("Cubic"), QStringLiteral("cubic")},
						   {QStringLiteral("Quartic"), QStringLiteral("quart")},
						   {QStringLiteral("Quintic"), QStringLiteral("quint")},
						   {QStringLiteral("Sine"), QStringLiteral("sine")},
						   {QStringLiteral("Exponential"), QStringLiteral("expo")},
						   {QStringLiteral("Circle"), QStringLiteral("circ")}};
	const QString kind = kinds.value(gt.left(at)), mode = gt.mid(at + 6);
	if (kind.isEmpty() || (mode != QLatin1String("In") && mode != QLatin1String("Out") && mode != QLatin1String("InOut")))
		return QString();
	return kind + mode;
}

// One GT animation as obsMix motions (ZoomFade is two: a fade and a zoom from 110 %).
QVector<Motion> motions(const GtAnimation &a)
{
	Motion m;
	m.delay = a.delay;
	m.duration = a.duration;
	m.easing = easing(a.interpolation);
	const QString &dir = a.direction;
	if (a.type == QLatin1String("Fade")) {
		m.effect = QStringLiteral("fade");
	} else if (a.type == QLatin1String("Fly")) {
		// From / to just outside the picture on that side (no direction: the left).
		m.effect = QStringLiteral("slide");
		m.direction = dir == QLatin1String("Right")	? QStringLiteral("right")
			      : dir == QLatin1String("Top")	? QStringLiteral("up")
			      : dir == QLatin1String("Bottom") ? QStringLiteral("down")
							       : QStringLiteral("left");
	} else if (a.type == QLatin1String("ZoomFade")) {
		Motion zoom = m;
		zoom.effect = QStringLiteral("zoom");
		zoom.amount = 1.1; // measured: starts about 10 % larger
		m.effect = QStringLiteral("fade");
		return {m, zoom};
	} else if (a.type == QLatin1String("Zoom")) {
		m.effect = QStringLiteral("zoom");
	} else if (a.type == QLatin1String("Expand")) {
		// Grows from the opposite side towards the direction (default: to the right).
		m.effect = QStringLiteral("grow");
		m.direction = dir == QLatin1String("Bottom") ? QStringLiteral("down")
			      : dir == QLatin1String("Top")  ? QStringLiteral("up")
			      : dir == QLatin1String("Left") ? QStringLiteral("left")
							     : QStringLiteral("right");
	} else if (a.type == QLatin1String("Reveal")) {
		// Measured: Direction="Right" uncovers from the right edge towards the left.
		m.effect = QStringLiteral("wipe");
		m.direction = dir == QLatin1String("Right")	? QStringLiteral("left")
			      : dir == QLatin1String("Top")	? QStringLiteral("down")
			      : dir == QLatin1String("Bottom") ? QStringLiteral("up")
							       : QStringLiteral("right");
	} else if (a.type == QLatin1String("RotateContinuous")) {
		m.effect = QStringLiteral("spin");
		m.speed = a.speed > 0.0 ? a.speed : 0.2;
	} else if (a.type == QLatin1String("FillOffset")) {
		m.effect = QStringLiteral("scroll");
		m.speed = a.speed > 0.0 ? a.speed : 1.0;
	} else if (a.type == QLatin1String("Blink")) {
		m.effect = QStringLiteral("blink");
		m.speed = a.speed > 0.0 ? a.speed : 1.0;
	} else {
		return {}; // "None" does nothing (measured); other GT types are not drawn
	}
	return {m};
}

} // namespace

void applyGtStoryboards(Document *doc, const QVector<GtStoryboard> &boards)
{
	for (const GtStoryboard &sb : boards) {
		const bool changeOut = sb.type == QLatin1String("DataChangeOut");
		const bool changeIn = sb.type == QLatin1String("DataChangeIn");
		// A change board plays when its field changes; obsMix plays it on the element of that field
		// ("LANCE.Text" -> LANCE). GT points it at an element too: that one moves.
		if ((changeOut || changeIn) && sb.dataName.isEmpty())
			continue;
		for (const GtAnimation &a : sb.animations) {
			Element *e = a.object.isEmpty() ? nullptr : findElement(doc->elements, a.object);
			if (!e)
				continue;
			QVector<Motion> *list = sb.type == QLatin1String("TransitionIn")    ? &e->animations.in
						: sb.type == QLatin1String("TransitionOut") ? &e->animations.out
						: sb.type == QLatin1String("Continuous")    ? &e->animations.loop
						: changeOut				    ? &e->animations.changeOut
						: changeIn				    ? &e->animations.changeIn
											    : nullptr;
			if (list) {
				QVector<Motion> converted = motions(a);
				if (changeOut || changeIn) {
					for (Motion &m : converted) {
						m.field = sb.dataName;
					}
				}
				*list += converted;
			}
		}
	}
}

} // namespace Title
