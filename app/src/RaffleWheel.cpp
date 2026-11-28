#include "RaffleWheel.hpp"

#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace {

constexpr double Pi = 3.14159265358979323846;

// Slices in turn; the last one changes when it would touch a slice of the same colour.
const QColor Slices[] = {QColor(0x0f, 0x76, 0x6e), QColor(0xea, 0x58, 0x0c), QColor(0x25, 0x63, 0xeb),
			 QColor(0xd9, 0x77, 0x06), QColor(0x7c, 0x3a, 0xed), QColor(0xe1, 0x1d, 0x48)};
constexpr int SliceColours = 6;
const QColor Dark(0x02, 0x06, 0x17);
const QColor Teal(0x0f, 0x76, 0x6e);

QFont wheelFont(double pixels)
{
	QFont f;
	f.setFamilies({QStringLiteral("Roboto"), QStringLiteral("Arial"), QStringLiteral("Helvetica"),
		       QStringLiteral("Liberation Sans"), QStringLiteral("DejaVu Sans")});
	f.setWeight(QFont::Black);
	f.setPixelSize(std::max(1, int(std::lround(pixels))));
	return f;
}

QColor sliceColour(int i, int n)
{
	int c = i % SliceColours;
	if (n > 1 && i == n - 1 && c == 0)
		c = 2; // would sit next to the first slice, of the same colour
	return Slices[c];
}

} // namespace

namespace RaffleWheel {

QImage drawWheel(const QStringList &entries, int diameter, double s)
{
	QImage image(diameter, diameter, QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	const double r = diameter / 2.0 - 2.0;
	const QPointF c(diameter / 2.0, diameter / 2.0);
	const double rim = std::max(6.0, r * 0.045);
	const double inner = r - rim; // the slices

	// The rim: dark, with a thin light edge.
	p.setPen(Qt::NoPen);
	p.setBrush(Dark);
	p.drawEllipse(c, r, r);

	const int n = int(entries.size());
	const QRectF box(c.x() - inner, c.y() - inner, 2 * inner, 2 * inner);
	if (n == 0) {
		p.setBrush(QColor(0x94, 0xa3, 0xb8));
		p.drawEllipse(c, inner, inner);
	} else if (n == 1) {
		p.setBrush(sliceColour(0, 1));
		p.drawEllipse(c, inner, inner);
	} else {
		const double a = 360.0 / n;
		for (int i = 0; i < n; i++) {
			p.setBrush(sliceColour(i, n));
			// Qt counts counter-clockwise from 3 o'clock, in 1/16 degree.
			p.drawPie(box, int(std::lround((90.0 - i * a) * 16.0)), -int(std::ceil(a * 16.0)));
		}
		if (n <= 120) {
			p.setPen(QPen(QColor(255, 255, 255, 150), std::max(1.0, 2.0 * s)));
			for (int i = 0; i < n; i++) {
				const double t = (i * a - 90.0) * Pi / 180.0;
				p.drawLine(c, c + QPointF(std::cos(t), std::sin(t)) * inner);
			}
		}
	}

	// The names / numbers along the radius, out to the rim.
	if (n > 0) {
		const double a = 360.0 / n;
		const double from = inner * 0.24, to = inner * 0.93;
		// As big as the slice allows at two thirds of the radius, never more than a headline.
		const double pixels = std::min(inner * 0.085, n == 1 ? inner : 0.62 * inner * 2.0 * std::sin(Pi / n) * 0.62);
		if (pixels >= 9.0 * s) {
			const QFont font = wheelFont(pixels);
			const QFontMetricsF fm(font);
			for (int i = 0; i < n; i++) {
				// A long name gets smaller (down to 60 %) before it is cut.
				QFont fit = font;
				const double w = fm.horizontalAdvance(entries[i]);
				if (w > to - from)
					fit = wheelFont(std::max(pixels * 0.6, pixels * (to - from) / w * 0.98));
				const QFontMetricsF fitMetrics(fit);
				const QString text = fitMetrics.elidedText(entries[i], Qt::ElideRight, to - from);
				p.setFont(fit);
				p.save();
				p.translate(c);
				p.rotate((i + 0.5) * a - 90.0); // x now points at the middle of the slice
				p.setPen(QColor(0, 0, 0, 70));
				p.drawText(QRectF(from, -pixels + 2.0 * s, to - from, 2 * pixels), Qt::AlignRight | Qt::AlignVCenter, text);
				p.setPen(Qt::white);
				p.drawText(QRectF(from, -pixels, to - from, 2 * pixels), Qt::AlignRight | Qt::AlignVCenter, text);
				p.restore();
			}
		}
	}

	// Pins on the rim, between the slices (evenly when there are many).
	const int pins = n >= 2 && n <= 72 ? n : 24;
	p.setPen(Qt::NoPen);
	p.setBrush(Qt::white);
	for (int i = 0; i < pins; i++) {
		const double t = (i * 360.0 / pins - 90.0) * Pi / 180.0;
		p.drawEllipse(c + QPointF(std::cos(t), std::sin(t)) * (r - rim / 2.0), rim * 0.22, rim * 0.22);
	}

	// The hub.
	const double hub = inner * 0.12;
	p.setBrush(Qt::white);
	p.setPen(QPen(Dark, std::max(2.0, hub * 0.16)));
	p.drawEllipse(c, hub, hub);
	p.setPen(Qt::NoPen);
	p.setBrush(Teal);
	p.drawEllipse(c, hub * 0.42, hub * 0.42);
	return image;
}

QImage drawPointer(int wheelDiameter, double s)
{
	const double w = wheelDiameter * 0.085, h = wheelDiameter * 0.105;
	const double pad = 4.0 * s + 2.0;
	QImage image(int(std::ceil(w + 2 * pad)), int(std::ceil(h + 2 * pad)), QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	// A drop pointing down: round at the top, its tip touching the slices.
	QPainterPath shape;
	const double cx = image.width() / 2.0, top = pad, r = w / 2.0;
	shape.moveTo(cx, top + h);
	shape.lineTo(cx - r * 0.92, top + r * 1.25);
	shape.arcTo(QRectF(cx - r, top, 2 * r, 2 * r), 200, -220);
	shape.closeSubpath();
	p.setPen(QPen(Qt::white, std::max(2.0, 4.0 * s), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	p.setBrush(Dark);
	p.drawPath(shape);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(0xea, 0x58, 0x0c));
	p.drawEllipse(QPointF(cx, top + r), r * 0.38, r * 0.38);
	return image;
}

QImage drawWinner(const QString &winner, int maxWidth, double s)
{
	double pixels = 120.0 * s;
	QFont font = wheelFont(pixels);
	QFontMetricsF fm(font);
	const double padX = 48.0 * s, padY = 22.0 * s;
	const double room = maxWidth - 2 * padX;
	double w = fm.horizontalAdvance(winner);
	if (w > room) {
		pixels = std::max(28.0 * s, pixels * room / w * 0.97); // a little under: the size is rounded to whole pixels
		font = wheelFont(pixels);
		fm = QFontMetricsF(font);
		w = std::min(room, fm.horizontalAdvance(winner));
	}
	const QString text = fm.elidedText(winner, Qt::ElideRight, room + 1.0);
	const double cardW = w + 2 * padX, cardH = fm.height() + 2 * padY;
	const double border = std::max(3.0, 6.0 * s);
	QImage image(int(std::ceil(cardW + 2 * border)), int(std::ceil(cardH + 2 * border)), QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	const QRectF card(border, border, cardW, cardH);
	p.setPen(QPen(Qt::white, border));
	p.setBrush(Dark); // opaque: see-through looks lighter than it is when blended on the output
	p.drawRoundedRect(card, 24.0 * s, 24.0 * s);
	p.setFont(font);
	p.setPen(Qt::white);
	p.drawText(card, Qt::AlignCenter, text);
	return image;
}

double landingAngle(double from, int slice, int slices, double offset, int turns)
{
	const double a = 360.0 / std::max(1, slices);
	const double middle = (slice + 0.5 + offset) * a;
	// Turned by t, the pointer shows the wheel at -t: the end is -middle, in the turn after `turns`.
	double rest = std::fmod(-middle - from, 360.0);
	if (rest < 0)
		rest += 360.0;
	return from + turns * 360.0 + rest;
}

int sliceAt(double angle, int slices)
{
	if (slices <= 0)
		return -1;
	double under = std::fmod(-angle, 360.0);
	if (under < 0)
		under += 360.0;
	return std::min(slices - 1, int(under / (360.0 / slices)));
}

} // namespace RaffleWheel
