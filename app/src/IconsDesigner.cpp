// Title Designer glyphs (docs/14): flat white, drawn in the 24x24 box like every icon in Icons.cpp.
#include "Icons.hpp"

#include <QFont>
#include <QPainter>
#include <QPainterPath>

#include <utility>

void Icons::drawDesignerGlyph(QPainter &p, Glyph glyph, const QColor &c)
{
	using G = Glyph;
	p.setRenderHint(QPainter::Antialiasing);
	const QPen line(c, 1.9, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
	auto outline = [&] {
		p.setPen(line);
		p.setBrush(Qt::NoBrush);
	};
	auto solid = [&] {
		p.setPen(Qt::NoPen);
		p.setBrush(c);
	};
	auto letter = [&](const QString &text, bool bold, bool italic) {
		QFont f(QStringLiteral("Arial"));
		f.setPixelSize(19);
		f.setBold(bold);
		f.setItalic(italic);
		p.setFont(f);
		p.setPen(c);
		p.drawText(QRectF(0, 0, 24, 24), Qt::AlignCenter, text);
	};
	switch (glyph) {
	case G::Pointer: {
		// The arrow of a mouse pointer.
		solid();
		QPainterPath a;
		a.moveTo(6, 2.5);
		a.lineTo(6, 19.5);
		a.lineTo(10.2, 15.5);
		a.lineTo(13.2, 21.8);
		a.lineTo(16, 20.5);
		a.lineTo(13, 14.3);
		a.lineTo(18.6, 14.3);
		a.closeSubpath();
		p.drawPath(a);
		break;
	}
	case G::TextTool:
		solid();
		p.drawRect(QRectF(4, 3.5, 16, 3.2));
		p.drawRect(QRectF(10.4, 3.5, 3.2, 17));
		p.drawRect(QRectF(8, 18.5, 8, 2));
		break;
	case G::Square:
		outline();
		p.drawRoundedRect(QRectF(4, 4, 16, 16), 1.5, 1.5);
		break;
	case G::Circle:
		outline();
		p.drawEllipse(QPointF(12, 12), 8.5, 8.5);
		break;
	case G::TriangleShape:
		outline();
		p.drawPolygon(QPolygonF({QPointF(12, 3.5), QPointF(21, 20), QPointF(3, 20)}));
		break;
	case G::QrCode:
		solid();
		for (const QPointF &at : {QPointF(3, 3), QPointF(14, 3), QPointF(3, 14)}) {
			QPainterPath finder;
			finder.addRect(QRectF(at, QSizeF(7, 7)));
			finder.addRect(QRectF(at + QPointF(1.6, 1.6), QSizeF(3.8, 3.8)));
			finder.setFillRule(Qt::OddEvenFill);
			p.drawPath(finder);
		}
		for (const QPointF &at : {QPointF(14, 14), QPointF(18, 14), QPointF(16, 17), QPointF(14, 19), QPointF(18.5, 19)})
			p.drawRect(QRectF(at, QSizeF(2.6, 2.6)));
		break;
	case G::Folder: {
		solid();
		QPainterPath f;
		f.moveTo(2.5, 6);
		f.lineTo(9, 6);
		f.lineTo(11, 8);
		f.lineTo(21.5, 8);
		f.lineTo(21.5, 19.5);
		f.lineTo(2.5, 19.5);
		f.closeSubpath();
		p.drawPath(f);
		break;
	}
	case G::Copy:
		outline();
		p.drawRoundedRect(QRectF(8.5, 8.5, 12, 12), 1.5, 1.5);
		p.drawPolyline(QPolygonF({QPointF(5.5, 15.5), QPointF(3.5, 15.5), QPointF(3.5, 3.5), QPointF(15.5, 3.5), QPointF(15.5, 5.5)}));
		break;
	case G::Trash:
		solid();
		p.drawRect(QRectF(4, 5, 16, 2.2));
		p.drawRect(QRectF(9.5, 2.8, 5, 2.2));
		{
			QPainterPath can;
			can.moveTo(5.5, 8.5);
			can.lineTo(18.5, 8.5);
			can.lineTo(17.3, 21.5);
			can.lineTo(6.7, 21.5);
			can.closeSubpath();
			QPainterPath cuts;
			cuts.addRect(QRectF(9, 11, 1.6, 8));
			cuts.addRect(QRectF(13.4, 11, 1.6, 8));
			p.drawPath(can.subtracted(cuts));
		}
		break;
	case G::Eye:
	case G::EyeOff: {
		QPainterPath eye;
		eye.moveTo(2, 12);
		eye.cubicTo(6, 5, 18, 5, 22, 12);
		eye.cubicTo(18, 19, 6, 19, 2, 12);
		QPainterPath pupil;
		pupil.addEllipse(QPointF(12, 12), 3.6, 3.6);
		QPainterPath ring;
		ring.addEllipse(QPointF(12, 12), 5.4, 5.4);
		solid();
		p.drawPath(eye.subtracted(ring).united(pupil));
		if (glyph == G::EyeOff) {
			p.setPen(QPen(QColor(0x23, 0x26, 0x2E), 4.5, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(QPointF(4, 3.5), QPointF(20, 20.5));
			p.setPen(QPen(c, 2, Qt::SolidLine, Qt::RoundCap));
			p.drawLine(QPointF(4, 3.5), QPointF(20, 20.5));
		}
		break;
	}
	case G::Undo:
	case G::Redo: {
		p.save();
		if (glyph == G::Redo) {
			p.translate(24, 0);
			p.scale(-1, 1);
		}
		p.setPen(QPen(c, 2.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
		p.setBrush(Qt::NoBrush);
		QPainterPath arc;
		arc.moveTo(5, 10);
		arc.lineTo(14, 10);
		arc.cubicTo(22, 10, 22, 20, 14, 20);
		arc.lineTo(9, 20);
		p.drawPath(arc);
		p.drawPolyline(QPolygonF({QPointF(9, 5.5), QPointF(4.5, 10), QPointF(9, 14.5)}));
		p.restore();
		break;
	}
	case G::FileNew: {
		outline();
		QPainterPath f;
		f.moveTo(5, 2.5);
		f.lineTo(14, 2.5);
		f.lineTo(19, 7.5);
		f.lineTo(19, 21.5);
		f.lineTo(5, 21.5);
		f.closeSubpath();
		p.drawPath(f);
		p.drawPolyline(QPolygonF({QPointF(14, 2.5), QPointF(14, 7.5), QPointF(19, 7.5)}));
		p.drawLine(QPointF(12, 11), QPointF(12, 18));
		p.drawLine(QPointF(8.5, 14.5), QPointF(15.5, 14.5));
		break;
	}
	case G::FolderOpen: {
		solid();
		QPainterPath back;
		back.moveTo(2.5, 5);
		back.lineTo(8.5, 5);
		back.lineTo(10.5, 7);
		back.lineTo(19, 7);
		back.lineTo(19, 10);
		back.lineTo(6, 10);
		back.lineTo(2.5, 18);
		back.closeSubpath();
		p.drawPath(back);
		QPainterPath front;
		front.moveTo(6.8, 11.5);
		front.lineTo(22.5, 11.5);
		front.lineTo(18.5, 20);
		front.lineTo(2.5, 20);
		front.closeSubpath();
		p.drawPath(front);
		break;
	}
	case G::Save: {
		QPainterPath disk;
		disk.moveTo(3, 3);
		disk.lineTo(17.5, 3);
		disk.lineTo(21, 6.5);
		disk.lineTo(21, 21);
		disk.lineTo(3, 21);
		disk.closeSubpath();
		QPainterPath holes;
		holes.addRect(QRectF(7, 5, 9, 5));
		holes.addRoundedRect(QRectF(7, 13.5, 10, 5.5), 1, 1);
		solid();
		p.drawPath(disk.subtracted(holes));
		p.drawRect(QRectF(12.5, 5.8, 2, 3.4));
		break;
	}
	case G::Fit:
		p.setPen(QPen(c, 2.2, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
		p.setBrush(Qt::NoBrush);
		p.drawPolyline(QPolygonF({QPointF(3, 9), QPointF(3, 3), QPointF(9, 3)}));
		p.drawPolyline(QPolygonF({QPointF(15, 3), QPointF(21, 3), QPointF(21, 9)}));
		p.drawPolyline(QPolygonF({QPointF(21, 15), QPointF(21, 21), QPointF(15, 21)}));
		p.drawPolyline(QPolygonF({QPointF(9, 21), QPointF(3, 21), QPointF(3, 15)}));
		break;
	case G::AlignLeft:
	case G::AlignCentre:
	case G::AlignRight: {
		solid();
		const double widths[] = {18, 12, 16, 10};
		for (int i = 0; i < 4; i++) {
			const double w = widths[i];
			const double x = glyph == G::AlignLeft ? 3 : glyph == G::AlignRight ? 21 - w : 12 - w / 2;
			p.drawRect(QRectF(x, 4 + i * 4.5, w, 2.3));
		}
		break;
	}
	case G::AlignJustify:
		solid();
		for (int i = 0; i < 4; i++)
			p.drawRect(QRectF(3, 4 + i * 4.5, i == 3 ? 11 : 18, 2.3));
		break;
	case G::TextColour: {
		QFont f(QStringLiteral("Arial"));
		f.setPixelSize(16);
		f.setBold(true);
		p.setFont(f);
		p.setPen(c);
		p.drawText(QRectF(0, 0, 24, 18), Qt::AlignCenter, QStringLiteral("A"));
		break;
	}
	case G::Bold:
		letter(QStringLiteral("B"), true, false);
		break;
	case G::Italic:
		letter(QStringLiteral("I"), false, true);
		break;
	case G::Hand: {
		// An open hand (pan).
		solid();
		for (int i = 0; i < 4; i++)
			p.drawRoundedRect(QRectF(6.2 + i * 3.3, i == 0 || i == 3 ? 6 : 3.5, 2.6, 11), 1.3, 1.3);
		p.drawRoundedRect(QRectF(6.2, 11, 12.5, 10.5), 3.5, 3.5);
		p.save();
		p.translate(6.5, 15);
		p.rotate(-40);
		p.drawRoundedRect(QRectF(-1.3, -7, 2.6, 8), 1.3, 1.3);
		p.restore();
		break;
	}
	case G::ObjAlignLeft:
	case G::ObjAlignHCentre:
	case G::ObjAlignRight:
	case G::ObjAlignTop:
	case G::ObjAlignVCentre:
	case G::ObjAlignBottom: {
		// Drawn for the horizontal cases; the vertical ones are the same turned a quarter.
		const bool vertical = glyph == G::ObjAlignTop || glyph == G::ObjAlignVCentre || glyph == G::ObjAlignBottom;
		const int side = (glyph == G::ObjAlignLeft || glyph == G::ObjAlignTop)	      ? 0
				 : (glyph == G::ObjAlignHCentre || glyph == G::ObjAlignVCentre) ? 1
												: 2;
		p.save();
		if (vertical) {
			p.translate(12, 12);
			p.rotate(90);
			p.translate(-12, -12);
		}
		const double lineX = side == 0 ? 3.5 : side == 1 ? 12 : 20.5;
		solid();
		const double long_ = 15, short_ = 9;
		for (const auto &[y, w] : {std::pair<double, double>{5, long_}, std::pair<double, double>{14, short_}}) {
			const double x = side == 0 ? 5.5 : side == 1 ? 12 - w / 2 : 18.5 - w;
			p.drawRoundedRect(QRectF(x, y, w, 5), 1, 1);
		}
		p.fillRect(QRectF(lineX - 1, 2, 2, 20), c);
		p.restore();
		break;
	}
	case G::DistributeH:
	case G::DistributeV: {
		p.save();
		if (glyph == G::DistributeV) {
			p.translate(12, 12);
			p.rotate(90);
			p.translate(-12, -12);
		}
		solid();
		for (double x : {2.5, 9.5, 16.5})
			p.drawRoundedRect(QRectF(x, 6, 5, 12), 1, 1);
		p.restore();
		break;
	}
	default:
		break;
	}
}
