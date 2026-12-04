// Title Designer canvas (docs/30): safe areas, rulers and guides, like Photoshop.
// - Safe areas: the same choices as the Preview / PGM monitors (SafeAreas::Flag); items snap to them.
// - Rulers on the top and left edges, in title pixels (Ctrl + R).
// - Guides: drag one out of a ruler; drag it to move it, back onto a ruler to remove it; items snap
//   to them (Ctrl + ; shows / hides them). Kept in the title (Document::guidesX / guidesY) and undoable.
#include "TitleCanvas.hpp"

#include "SafeAreas.hpp"
#include "TitleDesigner.hpp"

#include <QCursor>
#include <QGuiApplication>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace {
constexpr double Ruler = 20.0;     // ruler thickness, widget pixels
constexpr double GuideGrab = 4.0;  // how near the mouse must be to pick a guide up
const QColor GuideColour(0x00, 0xE5, 0xFF);

QRectF centred(const QSizeF &size, double fraction)
{
	const QSizeF s = size * fraction;
	return QRectF(QPointF((size.width() - s.width()) / 2, (size.height() - s.height()) / 2), s);
}

// A readable step for the ruler's numbers: 1, 2, 5, 10, 20, 50... title pixels, at least `minimum` widget pixels apart.
double rulerStep(double scale, double minimum)
{
	for (double base = 1.0;; base *= 10.0)
		for (double m : {1.0, 2.0, 5.0})
			if (base * m * scale >= minimum)
				return base * m;
}
} // namespace

void TitleCanvas::setSafeAreas(uint32_t flags)
{
	safeFlags = flags;
	update();
}

void TitleCanvas::setRulers(bool on)
{
	rulersOn = on;
	update();
}

void TitleCanvas::setGuidesShown(bool on)
{
	guidesOn = on;
	update();
}

void TitleCanvas::setGuidesLocked(bool on)
{
	guidesLocked = on;
}

void TitleCanvas::clearGuides()
{
	if (designer->document().guidesX.isEmpty() && designer->document().guidesY.isEmpty())
		return;
	designer->change([](Title::Document &d) {
		d.guidesX.clear();
		d.guidesY.clear();
	});
}

// --- Safe areas -----------------------------------------------------------------------------------

void TitleCanvas::paintSafeAreas(QPainter &p, const QTransform &t)
{
	if (!safeFlags)
		return;
	const QSizeF size = designer->document().size;
	const double W = size.width(), H = size.height();
	p.save();
	p.setBrush(Qt::NoBrush);
	auto vline = [&](double x, const QColor &c, Qt::PenStyle style = Qt::SolidLine) {
		p.setPen(QPen(c, 1, style));
		p.drawLine(t.map(QPointF(x, 0)), t.map(QPointF(x, H)));
	};
	auto hline = [&](double y, const QColor &c) {
		p.setPen(QPen(c, 1));
		p.drawLine(t.map(QPointF(0, y)), t.map(QPointF(W, y)));
	};
	QFont small = p.font();
	small.setPixelSize(11);
	p.setFont(small);
	// Names on a dark tag at a corner of what they name.
	auto tag = [&p](const QString &text, const QPointF &corner, bool top, const QColor &colour) {
		const QSizeF s(p.fontMetrics().horizontalAdvance(text) + 8, 15);
		const QRectF box(corner.x() - s.width() - 2, top ? corner.y() + 2 : corner.y() - s.height() - 2, s.width(), s.height());
		p.fillRect(box, QColor(0, 0, 0, 160));
		p.setPen(colour);
		p.drawText(box, Qt::AlignCenter, text);
	};
	if (safeFlags & SafeAreas::Vertical) {
		// Portrait streaming keeps only this middle strip: the sides are darkened.
		const double vw = H * 9.0 / 16.0, x0 = (W - vw) / 2.0, x1 = x0 + vw;
		p.fillRect(t.mapRect(QRectF(0, 0, x0, H)), QColor(0, 0, 0, 110));
		p.fillRect(t.mapRect(QRectF(x1, 0, W - x1, H)), QColor(0, 0, 0, 110));
		const QColor amber(0xFF, 0xB0, 0x20);
		vline(x0, amber);
		vline(x1, amber);
		tag(tr("Vertical 9:16"), t.map(QPointF(x1, H)), false, amber); // at the bottom: the ruler covers the top
	}
	if (safeFlags & SafeAreas::Square) {
		const double x0 = (W - H) / 2.0;
		const QColor cyan(0x5A, 0xD8, 0xFF);
		vline(x0, cyan, Qt::DashLine);
		vline(x0 + H, cyan, Qt::DashLine);
		tag(tr("Square 1:1"), t.map(QPointF(x0 + H, H)), false, cyan);
	}
	const QColor white(0xFF, 0xFF, 0xFF, 150);
	for (int n : {3, 4})
		if (safeFlags & (n == 3 ? SafeAreas::Grid3 : SafeAreas::Grid4))
			for (int i = 1; i < n; i++) {
				vline(W * i / n, white);
				hline(H * i / n, white);
			}
	if (safeFlags & SafeAreas::Percent) {
		p.setPen(QPen(white, 1, Qt::DashLine));
		p.drawRect(t.mapRect(centred(size, 0.8)));
		p.drawRect(t.mapRect(centred(size, 0.9)));
		tag(tr("80%"), t.map(centred(size, 0.8).topRight()), true, Qt::white);
	}
	if (safeFlags & SafeAreas::Broadcast) {
		p.setPen(QPen(QColor(0xFF, 0xD2, 0x00, 200), 1, Qt::DashLine));
		p.drawRect(t.mapRect(centred(size, 0.93)));
		p.setPen(QPen(QColor(0x00, 0xE0, 0xFF, 200), 1, Qt::DashLine));
		p.drawRect(t.mapRect(centred(size, 0.90)));
		const QPointF c = t.map(QPointF(W / 2, H / 2));
		p.setPen(QPen(QColor(0xFF, 0xFF, 0xFF, 160), 1));
		p.drawLine(c - QPointF(12, 0), c + QPointF(12, 0));
		p.drawLine(c - QPointF(0, 12), c + QPointF(0, 12));
		tag(tr("Action safe 93%"), t.map(centred(size, 0.93).topRight()), true, QColor(0xFF, 0xD2, 0x00));
		tag(tr("Title safe 90%"), t.map(centred(size, 0.90).bottomRight()), false, QColor(0x00, 0xE0, 0xFF));
	}
	p.restore();
}

void TitleCanvas::addSnapLines(QVector<double> *xs, QVector<double> *ys) const
{
	const QSizeF size = designer->document().size;
	const double W = size.width(), H = size.height();
	if (safeFlags & SafeAreas::Broadcast)
		for (double f : {0.93, 0.90}) {
			const QRectF s = centred(size, f);
			*xs << s.left() << s.right();
			*ys << s.top() << s.bottom();
		}
	if (safeFlags & SafeAreas::Percent)
		for (double f : {0.8, 0.9}) {
			const QRectF s = centred(size, f);
			*xs << s.left() << s.right();
			*ys << s.top() << s.bottom();
		}
	for (int n : {3, 4})
		if (safeFlags & (n == 3 ? SafeAreas::Grid3 : SafeAreas::Grid4))
			for (int i = 1; i < n; i++) {
				*xs << W * i / n;
				*ys << H * i / n;
			}
	if (safeFlags & SafeAreas::Vertical) {
		const double vw = H * 9.0 / 16.0;
		*xs << (W - vw) / 2.0 << (W + vw) / 2.0;
	}
	if (safeFlags & SafeAreas::Square)
		*xs << (W - H) / 2.0 << (W + H) / 2.0;
	if (guidesOn) {
		*xs << designer->document().guidesX;
		*ys << designer->document().guidesY;
	}
}

// --- Rulers ---------------------------------------------------------------------------------------

void TitleCanvas::paintRulers(QPainter &p)
{
	if (!rulersOn)
		return;
	p.save();
	p.setRenderHint(QPainter::Antialiasing, false);
	const QColor band(0x22, 0x27, 0x2D), tick(0x8A, 0x94, 0x9E), text(0xC8, 0xD0, 0xD8);
	p.fillRect(QRectF(0, 0, width(), Ruler), band);
	p.fillRect(QRectF(0, 0, Ruler, height()), band);
	p.setPen(QColor(0x4A, 0x51, 0x63));
	p.drawLine(QPointF(Ruler, Ruler - 0.5), QPointF(width(), Ruler - 0.5));
	p.drawLine(QPointF(Ruler - 0.5, Ruler), QPointF(Ruler - 0.5, height()));
	QFont small = p.font();
	small.setPixelSize(10);
	p.setFont(small);

	const double s = scale();
	const QRectF v = view();
	const double major = rulerStep(s, 60.0), minor = major / (major >= 10.0 ? 10.0 : 5.0);
	auto marks = [&](bool horizontal) {
		const double origin = horizontal ? v.left() : v.top();
		const double length = horizontal ? width() : height();
		const double first = std::floor((Ruler - origin) / s / minor) * minor;
		for (double u = first; origin + u * s < length; u += minor) {
			const double at = std::round(origin + u * s) + 0.5;
			if (at < Ruler)
				continue;
			const bool isMajor = std::abs(std::remainder(u, major)) < minor / 2.0;
			const bool isHalf = !isMajor && std::abs(std::remainder(u, major / 2.0)) < minor / 2.0;
			const double len = isMajor ? Ruler : isHalf ? Ruler * 0.45 : Ruler * 0.25;
			p.setPen(tick);
			if (horizontal)
				p.drawLine(QPointF(at, Ruler - len), QPointF(at, Ruler));
			else
				p.drawLine(QPointF(Ruler - len, at), QPointF(Ruler, at));
			if (!isMajor)
				continue;
			p.setPen(text);
			const QString label = QString::number(qRound(u));
			if (horizontal) {
				p.drawText(QPointF(at + 3, 10), label);
			} else {
				p.save();
				p.translate(10, at - 3);
				p.rotate(-90);
				p.drawText(QPointF(0, 0), label);
				p.restore();
			}
		}
	};
	marks(true);
	marks(false);
	// Where the mouse is, on both rulers.
	const QPointF m = mapFromGlobal(QCursor::pos()).toPointF();
	if (rect().contains(m.toPoint())) {
		p.setPen(GuideColour);
		p.drawLine(QPointF(std::round(m.x()) + 0.5, 0), QPointF(std::round(m.x()) + 0.5, Ruler));
		p.drawLine(QPointF(0, std::round(m.y()) + 0.5), QPointF(Ruler, std::round(m.y()) + 0.5));
	}
	p.fillRect(QRectF(0, 0, Ruler, Ruler), band.darker(115)); // the corner
	p.restore();
}

// --- Guides ---------------------------------------------------------------------------------------

void TitleCanvas::paintGuides(QPainter &p, const QTransform &t)
{
	if (!guidesOn && guideDrag < 0)
		return;
	p.save();
	p.setRenderHint(QPainter::Antialiasing, false);
	auto line = [&](bool vertical, double at, bool moving) {
		p.setPen(QPen(moving ? QColor(0xFF, 0xFF, 0xFF) : GuideColour, 1));
		if (vertical) {
			const double x = std::round(t.map(QPointF(at, 0)).x()) + 0.5;
			p.drawLine(QPointF(x, 0), QPointF(x, height()));
		} else {
			const double y = std::round(t.map(QPointF(0, at)).y()) + 0.5;
			p.drawLine(QPointF(0, y), QPointF(width(), y));
		}
	};
	if (guidesOn) {
		const Title::Document &d = designer->document();
		for (int i = 0; i < d.guidesX.size(); i++)
			if (!(guideDrag == 0 && guideIndex == i))
				line(true, d.guidesX[i], false);
		for (int i = 0; i < d.guidesY.size(); i++)
			if (!(guideDrag == 1 && guideIndex == i))
				line(false, d.guidesY[i], false);
	}
	if (guideDrag >= 0 && !guideOffRuler) {
		line(guideDrag == 0, guidePos, true);
		// Its position, beside the mouse.
		const QString label = QString::number(qRound(guidePos));
		const QPointF m = mapFromGlobal(QCursor::pos()).toPointF() + QPointF(12, 18);
		const QRectF box(m, QSizeF(p.fontMetrics().horizontalAdvance(label) + 8, 16));
		p.fillRect(box, QColor(0, 0, 0, 180));
		p.setPen(Qt::white);
		p.drawText(box, Qt::AlignCenter, label);
	}
	p.restore();
}

// The guide under the mouse (axis 0 = vertical line at an x, 1 = horizontal at a y), or -1.
int TitleCanvas::guideAt(const QPointF &w, int *axis) const
{
	if (!guidesOn || guidesLocked)
		return -1;
	const QTransform t = titleToWidget();
	const Title::Document &d = designer->document();
	for (int i = 0; i < d.guidesX.size(); i++)
		if (std::abs(t.map(QPointF(d.guidesX[i], 0)).x() - w.x()) <= GuideGrab) {
			*axis = 0;
			return i;
		}
	for (int i = 0; i < d.guidesY.size(); i++)
		if (std::abs(t.map(QPointF(0, d.guidesY[i])).y() - w.y()) <= GuideGrab) {
			*axis = 1;
			return i;
		}
	return -1;
}

bool TitleCanvas::onRuler(const QPointF &w) const
{
	return rulersOn && (w.x() < Ruler || w.y() < Ruler);
}

bool TitleCanvas::guidePress(const QPointF &w)
{
	// Out of a ruler: a new guide (top ruler: horizontal; left ruler: vertical).
	if (rulersOn && (w.y() < Ruler || w.x() < Ruler) && !(w.x() < Ruler && w.y() < Ruler)) {
		guideDrag = w.y() < Ruler ? 1 : 0;
		guideIndex = -1;
		guideOffRuler = true;
		guidesOn = true; // a new guide is meant to be seen
		emit guidesShownChanged(true);
		guideMove(w);
		return true;
	}
	int axis = 0;
	const int i = toolKind < 0 ? guideAt(w, &axis) : -1;
	if (i < 0)
		return false;
	guideDrag = axis;
	guideIndex = i;
	guideOffRuler = false;
	guideMove(w);
	return true;
}

bool TitleCanvas::guideMove(const QPointF &w)
{
	if (guideDrag < 0)
		return false;
	const QPointF title = toTitle(w);
	guidePos = guideDrag == 0 ? title.x() : title.y();
	if (!(QGuiApplication::keyboardModifiers() & Qt::ShiftModifier))
		guidePos = std::round(guidePos); // whole pixels (Shift: free)
	guideOffRuler = onRuler(w);
	setCursor(guideOffRuler ? Qt::ArrowCursor : guideDrag == 0 ? Qt::SplitHCursor : Qt::SplitVCursor);
	update();
	return true;
}

bool TitleCanvas::guideRelease(const QPointF &w)
{
	if (guideDrag < 0)
		return false;
	guideMove(w);
	const int axis = guideDrag, index = guideIndex;
	const double at = guidePos;
	const bool remove = guideOffRuler; // dropped back on a ruler
	guideDrag = -1;
	guideIndex = -1;
	setCursor(Qt::ArrowCursor);
	if (!(remove && index < 0)) // a new guide dropped back on its ruler: nothing to do
		designer->change([axis, index, at, remove](Title::Document &d) {
			QVector<double> &list = axis == 0 ? d.guidesX : d.guidesY;
			if (index >= 0 && index < list.size())
				list.removeAt(index);
			if (!remove)
				list.push_back(at);
		});
	update();
	return true;
}

bool TitleCanvas::guideHover(const QPointF &w)
{
	int axis = 0;
	if (toolKind < 0 && !space && guideAt(w, &axis) >= 0) {
		setCursor(axis == 0 ? Qt::SplitHCursor : Qt::SplitVCursor);
		return true;
	}
	if (rulersOn) { // the mouse marks on the rulers
		update(QRect(0, 0, width(), int(Ruler) + 1));
		update(QRect(0, 0, int(Ruler) + 1, height()));
	}
	return false;
}
