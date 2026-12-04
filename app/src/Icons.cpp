#include "Icons.hpp"

#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include <cmath>

namespace {

constexpr qreal Pi = 3.14159265358979;

// All glyphs are drawn in a 24x24 design box and scaled to the requested size.
void drawGlyph(QPainter &p, Icons::Glyph glyph, const QColor &c)
{
	if (glyph >= Icons::Glyph::Pointer) {
		Icons::drawDesignerGlyph(p, glyph, c);
		return;
	}
	using G = Icons::Glyph;
	p.setRenderHint(QPainter::Antialiasing);
	p.setPen(Qt::NoPen);
	p.setBrush(c);
	QPen stroke(c, 2.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);

	switch (glyph) {
	default: // the Title Designer glyphs are drawn by drawDesignerGlyph
		break;
	case G::Play: {
		QPainterPath path;
		path.moveTo(7, 4);
		path.lineTo(19, 12);
		path.lineTo(7, 20);
		path.closeSubpath();
		p.drawPath(path);
		break;
	}
	case G::Pause:
		p.drawRect(QRectF(6, 4, 4.5, 16));
		p.drawRect(QRectF(13.5, 4, 4.5, 16));
		break;
	case G::Previous: {
		p.drawRect(QRectF(4, 5, 2.5, 14));
		QPainterPath path;
		path.moveTo(13, 5);
		path.lineTo(6.5, 12);
		path.lineTo(13, 19);
		path.closeSubpath();
		path.moveTo(20, 5);
		path.lineTo(13.5, 12);
		path.lineTo(20, 19);
		path.closeSubpath();
		p.drawPath(path);
		break;
	}
	case G::Next: {
		p.drawRect(QRectF(17.5, 5, 2.5, 14));
		QPainterPath path;
		path.moveTo(4, 5);
		path.lineTo(10.5, 12);
		path.lineTo(4, 19);
		path.closeSubpath();
		path.moveTo(11, 5);
		path.lineTo(17.5, 12);
		path.lineTo(11, 19);
		path.closeSubpath();
		p.drawPath(path);
		break;
	}
	case G::Loop: {
		// Two arcs chasing each other, each with an arrow head (loop).
		p.setBrush(Qt::NoBrush);
		QPen pen(c, 3.0, Qt::SolidLine, Qt::FlatCap);
		p.setPen(pen);
		const QRectF ring(5, 6, 14, 12);
		p.drawArc(ring, 30 * 16, 140 * 16);
		p.drawArc(ring, 210 * 16, 140 * 16);
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		QPainterPath heads;
		heads.moveTo(1.5, 10);
		heads.lineTo(8, 10);
		heads.lineTo(4.8, 14.5);
		heads.closeSubpath();
		heads.moveTo(22.5, 14);
		heads.lineTo(16, 14);
		heads.lineTo(19.2, 9.5);
		heads.closeSubpath();
		p.drawPath(heads);
		break;
	}
	case G::Gear: {
		QPainterPath gear;
		const int teeth = 8;
		for (int i = 0; i < teeth * 2; i++) {
			const qreal a0 = (i * Pi) / teeth - Pi / (teeth * 2.2);
			const qreal a1 = (i * Pi) / teeth + Pi / (teeth * 2.2);
			const qreal r = (i % 2 == 0) ? 10.5 : 7.6;
			const QPointF p0(12 + r * std::cos(a0), 12 + r * std::sin(a0));
			const QPointF p1(12 + r * std::cos(a1), 12 + r * std::sin(a1));
			if (i == 0)
				gear.moveTo(p0);
			else
				gear.lineTo(p0);
			gear.lineTo(p1);
		}
		gear.closeSubpath();
		QPainterPath hole;
		hole.addEllipse(QPointF(12, 12), 3.4, 3.4);
		p.drawPath(gear.subtracted(hole));
		break;
	}
	case G::Monitor:
		p.drawRect(QRectF(2.5, 4, 19, 12.5));
		p.setBrush(QColor(0, 0, 0));
		p.drawRect(QRectF(4.5, 6, 15, 8.5));
		p.setBrush(c);
		p.drawRect(QRectF(10.5, 16.5, 3, 2.5));
		p.drawRect(QRectF(7, 19, 10, 2));
		break;
	case G::Search:
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 2.6));
		p.drawEllipse(QPointF(10, 10), 6.2, 6.2);
		p.setPen(QPen(c, 3.4, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(QPointF(14.8, 14.8), QPointF(20.5, 20.5));
		break;
	case G::Speaker:
	case G::SpeakerMuted: {
		QPainterPath body;
		body.moveTo(3, 9);
		body.lineTo(7, 9);
		body.lineTo(12, 4.5);
		body.lineTo(12, 19.5);
		body.lineTo(7, 15);
		body.lineTo(3, 15);
		body.closeSubpath();
		p.drawPath(body);
		p.setBrush(Qt::NoBrush);
		if (glyph == G::Speaker) {
			p.setPen(QPen(c, 2.0, Qt::SolidLine, Qt::RoundCap));
			p.drawArc(QRectF(9, 8, 6, 8), -50 * 16, 100 * 16);
			p.drawArc(QRectF(8, 5, 11, 14), -50 * 16, 100 * 16);
			p.drawArc(QRectF(7, 2, 16, 20), -50 * 16, 100 * 16);
		} else {
			p.setPen(QPen(c, 2.4, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(QPointF(15, 9), QPointF(21, 15));
			p.drawLine(QPointF(21, 9), QPointF(15, 15));
		}
		break;
	}
	case G::Headphones:
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 2.6));
		p.drawArc(QRectF(4, 4, 16, 16), 0, 180 * 16);
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		p.drawRoundedRect(QRectF(2.5, 12, 5, 8.5), 1.5, 1.5);
		p.drawRoundedRect(QRectF(16.5, 12, 5, 8.5), 1.5, 1.5);
		break;
	case G::Close:
		p.setPen(QPen(c, 2.6, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(QPointF(6, 6), QPointF(18, 18));
		p.drawLine(QPointF(18, 6), QPointF(6, 18));
		break;
	case G::Follow: {
		// Two opposite arrows: audio follows video.
		QPainterPath path;
		path.moveTo(3, 8);
		path.lineTo(15, 8);
		path.lineTo(15, 4);
		path.lineTo(21, 9.5);
		path.lineTo(15, 15);
		path.lineTo(15, 11);
		path.lineTo(3, 11);
		path.closeSubpath();
		path.moveTo(21, 16);
		path.lineTo(9, 16);
		path.lineTo(9, 13);
		path.lineTo(3, 17.5);
		path.lineTo(9, 22);
		path.lineTo(9, 19);
		path.lineTo(21, 19);
		path.closeSubpath();
		p.drawPath(path);
		break;
	}
	case G::Menu:
		for (int i = 0; i < 3; i++)
			p.drawRect(QRectF(4, 5.5 + i * 5.5, 16, 2.8));
		break;
	case G::Stats:
		p.setBrush(QColor(230, 0, 0));
		p.drawRect(QRectF(3.5, 13, 5, 8));
		p.setBrush(QColor(240, 220, 0));
		p.drawRect(QRectF(9.5, 8.5, 5, 12.5));
		p.setBrush(QColor(0, 200, 0));
		p.drawRect(QRectF(15.5, 4, 5, 17));
		break;
	case G::Grid:
		p.drawRect(QRectF(4, 4, 7, 7));
		p.drawRect(QRectF(13, 4, 7, 7));
		p.drawRect(QRectF(4, 13, 7, 7));
		p.drawRect(QRectF(13, 13, 7, 7));
		break;
	case G::Camera:
		p.drawRoundedRect(QRectF(2.5, 7, 19, 13), 2, 2);
		p.drawRect(QRectF(8, 4.5, 7, 3));
		p.setBrush(QColor(0x34, 0x39, 0x45));
		p.drawEllipse(QPointF(12, 13.5), 4.2, 4.2);
		p.setBrush(c);
		p.drawEllipse(QPointF(12, 13.5), 2.2, 2.2);
		break;
	case G::Lock:
	case G::Unlock:
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 2.6));
		if (glyph == G::Lock)
			p.drawArc(QRectF(7, 3.5, 10, 11), 0, 180 * 16);
		else
			p.drawArc(QRectF(11, 2, 10, 11), 0, 180 * 16);
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		p.drawRoundedRect(QRectF(5, 10.5, 14, 11), 1.5, 1.5);
		break;
	case G::ColourBars:
		p.setPen(QPen(Qt::white, 1.4));
		p.setBrush(Qt::NoBrush);
		p.drawRect(QRectF(3.5, 4.5, 17, 15));
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(230, 30, 30));
		p.drawRect(QRectF(4.2, 5.2, 5.2, 13.6));
		p.setBrush(QColor(0, 200, 0));
		p.drawRect(QRectF(9.4, 5.2, 5.2, 13.6));
		p.setBrush(QColor(40, 90, 255));
		p.drawRect(QRectF(14.6, 5.2, 5.2, 13.6));
		break;
	case G::Layout:
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 1.8));
		p.drawRect(QRectF(3, 5, 18, 14));
		p.drawRect(QRectF(7, 8.5, 10, 7));
		break;
	case G::Pin:
	case G::Unpinned: {
		// Push pin: head, collar, plate and needle. Tilted when the panel is floating.
		p.save();
		if (glyph == G::Unpinned) {
			p.translate(12, 12);
			p.rotate(45);
			p.translate(-12, -12);
		}
		p.drawRoundedRect(QRectF(8, 2.5, 8, 8), 1.5, 1.5);
		p.drawRect(QRectF(9.5, 10, 5, 3));
		p.drawRoundedRect(QRectF(5, 12.5, 14, 3), 1.2, 1.2);
		p.setPen(QPen(c, 1.8, Qt::SolidLine, Qt::RoundCap));
		p.drawLine(QPointF(12, 15.5), QPointF(12, 22));
		p.restore();
		break;
	}
	case G::Video:
	case G::List: {
		// Film frame with a play mark; List adds a second frame behind it.
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 1.8));
		const QRectF front = glyph == G::List ? QRectF(2.5, 6.5, 15, 15) : QRectF(3, 3, 18, 18);
		if (glyph == G::List)
			p.drawPolyline(QPolygonF({QPointF(6.5, 6.5), QPointF(6.5, 2.5), QPointF(21.5, 2.5),
						  QPointF(21.5, 17.5), QPointF(17.5, 17.5)}));
		p.drawRect(front);
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		const QPointF m = front.center();
		const qreal s = front.width() / 18.0;
		QPainterPath play;
		play.moveTo(m + QPointF(-3.5 * s, -5 * s));
		play.lineTo(m + QPointF(5 * s, 0));
		play.lineTo(m + QPointF(-3.5 * s, 5 * s));
		play.closeSubpath();
		p.drawPath(play);
		break;
	}
	case G::Image: {
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 1.8));
		p.drawRect(QRectF(3, 3, 18, 18));
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		p.drawEllipse(QPointF(15.5, 8.5), 2.2, 2.2);
		QPainterPath hills;
		hills.moveTo(4, 20);
		hills.lineTo(10, 11);
		hills.lineTo(14, 16);
		hills.lineTo(16, 14);
		hills.lineTo(20, 20);
		hills.closeSubpath();
		p.drawPath(hills);
		break;
	}
	case G::Microphone: {
		// A capsule on a stand.
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		p.drawRoundedRect(QRectF(8.5, 2.5, 7, 12), 3.5, 3.5);
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 1.8, Qt::SolidLine, Qt::RoundCap));
		p.drawArc(QRectF(5.5, 5.5, 13, 12), 180 * 16, 180 * 16);
		p.drawLine(QPointF(12, 17.5), QPointF(12, 20.5));
		p.drawLine(QPointF(8.5, 21), QPointF(15.5, 21));
		break;
	}
	case G::Stream: {
		// A mast with waves on both sides.
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 1.8, Qt::SolidLine, Qt::RoundCap));
		for (int i = 0; i < 2; i++) {
			const double r = 4.5 + 4.0 * i;
			const QRectF arc(12 - r, 9 - r, 2 * r, 2 * r);
			p.drawArc(arc, 135 * 16, 90 * 16);  // left
			p.drawArc(arc, -45 * 16, 90 * 16);  // right
		}
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		p.drawEllipse(QPointF(12, 9), 2.2, 2.2);
		QPainterPath mast;
		mast.moveTo(12, 10);
		mast.lineTo(16, 21);
		mast.lineTo(8, 21);
		mast.closeSubpath();
		p.drawPath(mast);
		break;
	}
	case G::Photos: {
		// A picture in front of another one.
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 1.8));
		QPainterPath back;
		back.moveTo(7, 4);
		back.lineTo(21, 4);
		back.lineTo(21, 17);
		p.drawPath(back);
		p.drawRect(QRectF(3, 7.5, 15, 13.5));
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		p.drawEllipse(QPointF(13.5, 11.5), 1.7, 1.7);
		QPainterPath hills;
		hills.moveTo(4, 20);
		hills.lineTo(8.5, 13.5);
		hills.lineTo(12, 17.5);
		hills.lineTo(13.5, 16);
		hills.lineTo(17, 20);
		hills.closeSubpath();
		p.drawPath(hills);
		break;
	}
	case G::Colour: {
		// Three shades, light to dark (Colour).
		for (int i = 0; i < 3; i++) {
			QColor shade = c;
			shade.setAlphaF(c.alphaF() * (1.0f - 0.3f * float(i)));
			p.setBrush(shade);
			p.drawRect(QRectF(3 + 6 * i, 3, 6, 18));
		}
		break;
	}
	case G::Raffle: {
		// A ticket: notched on both sides, a dashed tear line, a star.
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 1.8, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		QPainterPath ticket;
		ticket.moveTo(3, 6);
		ticket.lineTo(21, 6);
		ticket.lineTo(21, 10);
		ticket.arcTo(QRectF(19, 10, 4, 4), 90, 180);
		ticket.lineTo(21, 18);
		ticket.lineTo(3, 18);
		ticket.lineTo(3, 14);
		ticket.arcTo(QRectF(1, 10, 4, 4), 270, 180);
		ticket.closeSubpath();
		p.drawPath(ticket);
		p.setPen(QPen(c, 1.4, Qt::DashLine));
		p.drawLine(QPointF(15.5, 7.5), QPointF(15.5, 16.5));
		p.setPen(Qt::NoPen);
		p.setBrush(c);
		QPainterPath star;
		for (int i = 0; i < 10; i++) {
			const double pi = 3.14159265358979323846;
			const double r = i % 2 ? 1.4 : 3.2, a = -pi / 2 + i * pi / 5;
			const QPointF pt(9.5 + r * std::cos(a), 12 + r * std::sin(a));
			if (i)
				star.lineTo(pt);
			else
				star.moveTo(pt);
		}
		star.closeSubpath();
		p.drawPath(star);
		break;
	}
	case G::Browser:
		p.setBrush(Qt::NoBrush);
		p.setPen(QPen(c, 1.8));
		p.drawRect(QRectF(3, 3, 18, 18));
		for (qreal y : {8.0, 12.0, 16.0})
			p.drawLine(QPointF(6.5, y), QPointF(17.5, y));
		break;
	case G::Database: {
		// Three stacked discs (a solid "database" glyph).
		p.drawEllipse(QRectF(4, 2.5, 16, 6));
		QPainterPath body;
		for (qreal top : {9.5, 15.0}) {
			QPainterPath band;
			band.addRoundedRect(QRectF(4, top - 2, 16, 6.5), 8, 3);
			QPainterPath cut;
			cut.addEllipse(QRectF(4, top - 3.5, 16, 5));
			body.addPath(band.subtracted(cut));
		}
		p.drawPath(body);
		break;
	}
	case G::Clock: {
		// A solid disc with the hands cut out.
		QPainterPath face;
		face.addEllipse(QPointF(12, 12), 9.5, 9.5);
		QPainterPath hands;
		hands.addRoundedRect(QRectF(11, 6, 2, 7), 1, 1);
		QPainterPath minute;
		minute.addRoundedRect(QRectF(11, 11, 6, 2), 1, 1);
		p.drawPath(face.subtracted(hands.united(minute)));
		break;
	}
	case G::Plus:
		p.drawRoundedRect(QRectF(10.5, 4, 3, 16), 1.2, 1.2);
		p.drawRoundedRect(QRectF(4, 10.5, 16, 3), 1.2, 1.2);
		break;
	case G::Minus:
		p.drawRoundedRect(QRectF(4, 10.5, 16, 3), 1.2, 1.2);
		break;
	case G::CaretDown: {
		QPainterPath path;
		path.moveTo(6, 9);
		path.lineTo(18, 9);
		path.lineTo(12, 16);
		path.closeSubpath();
		p.drawPath(path);
		break;
	}
	case G::CaretUp: {
		QPainterPath path;
		path.moveTo(6, 15);
		path.lineTo(18, 15);
		path.lineTo(12, 8);
		path.closeSubpath();
		p.drawPath(path);
		break;
	}
	case G::ArrowUp:
	case G::ArrowDown: {
		// A solid arrow: head and shaft.
		p.save();
		if (glyph == G::ArrowDown) {
			p.translate(12, 12);
			p.rotate(180);
			p.translate(-12, -12);
		}
		QPainterPath path;
		path.moveTo(12, 3);
		path.lineTo(20.5, 12);
		path.lineTo(15, 12);
		path.lineTo(15, 21);
		path.lineTo(9, 21);
		path.lineTo(9, 12);
		path.lineTo(3.5, 12);
		path.closeSubpath();
		p.drawPath(path);
		p.restore();
		break;
	}
	case G::Stopwatch: {
		// A solid disc with a hand cut out, the button on top.
		QPainterPath face;
		face.addEllipse(QPointF(12, 13.5), 8.5, 8.5);
		QPainterPath hand;
		hand.addRoundedRect(QRectF(11, 8.5, 2, 6.5), 1, 1);
		p.drawPath(face.subtracted(hand));
		p.drawRoundedRect(QRectF(9, 1.5, 6, 2.5), 1, 1);
		p.drawRect(QRectF(11, 3.5, 2, 2));
		p.save();
		p.translate(19, 6);
		p.rotate(45);
		p.drawRoundedRect(QRectF(-1.2, -1.8, 2.4, 3.6), 0.8, 0.8);
		p.restore();
		break;
	}
	}
}

class GlyphEngine : public QIconEngine {
public:
	GlyphEngine(Icons::Glyph g, const QColor &c) : glyph(g), colour(c) {}

	void paint(QPainter *painter, const QRect &rect, QIcon::Mode mode, QIcon::State) override
	{
		painter->save();
		painter->translate(rect.topLeft());
		painter->scale(rect.width() / 24.0, rect.height() / 24.0);
		QColor c = colour;
		if (mode == QIcon::Disabled)
			c.setAlphaF(0.35f);
		drawGlyph(*painter, glyph, c);
		painter->restore();
	}

	QPixmap pixmap(const QSize &size, QIcon::Mode mode, QIcon::State state) override
	{
		QPixmap pm(size);
		pm.fill(Qt::transparent);
		QPainter p(&pm);
		paint(&p, QRect(QPoint(0, 0), size), mode, state);
		return pm;
	}

	QIconEngine *clone() const override { return new GlyphEngine(glyph, colour); }

private:
	Icons::Glyph glyph;
	QColor colour;
};

} // namespace

QIcon Icons::icon(Glyph glyph, const QColor &colour)
{
	return QIcon(new GlyphEngine(glyph, colour));
}

void Icons::paint(QPainter &painter, Glyph glyph, const QRectF &rect, const QColor &colour)
{
	painter.save();
	painter.translate(rect.topLeft());
	painter.scale(rect.width() / 24.0, rect.height() / 24.0);
	drawGlyph(painter, glyph, colour);
	painter.restore();
}
