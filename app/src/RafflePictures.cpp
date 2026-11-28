#include "RafflePictures.hpp"

#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QRadialGradient>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr double PageWidth = 1920.0;
const QColor TextColour(0x02, 0x06, 0x17);
const QColor ChipText(0x1e, 0x29, 0x3b);

} // namespace

namespace RafflePictures {

double scaleOf(uint32_t cx)
{
	return cx / PageWidth;
}

QFont screenFont(double pixels)
{
	QFont f;
	f.setFamilies({QStringLiteral("Roboto"), QStringLiteral("Arial"), QStringLiteral("Helvetica"),
		       QStringLiteral("Liberation Sans"), QStringLiteral("DejaVu Sans")});
	f.setWeight(QFont::Black);
	f.setPixelSize(std::max(1, int(std::lround(pixels))));
	f.setStyleStrategy(QFont::PreferAntialias);
	return f;
}

// Font size of the value: a number very big (26 % of the width), a name like a headline.
double valuePixels(bool names, uint32_t cx)
{
	return names ? 96.0 * scaleOf(cx) : 0.26 * cx;
}

// The wheel: 82 % of the height, a little below the middle (the pointer stands above it).
int wheelDiameter(uint32_t cy)
{
	return std::max(64, int(cy * 0.82));
}

double wheelCentreY(uint32_t cy)
{
	return cy / 2.0 + cy * 0.025;
}

QImage gpuImage(const QImage &image)
{
	return image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
}

// The page background: a light diagonal gradient with a teal and a blue glow.
QImage drawBackground(uint32_t cx, uint32_t cy)
{
	QImage image(int(cx), int(cy), QImage::Format_RGBA8888_Premultiplied);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	const double s = scaleOf(cx);
	// 135 degrees: from the top left to the bottom right, as long as the box seen on that diagonal.
	const QPointF centre(cx / 2.0, cy / 2.0);
	const double half = (cx + cy) * std::sqrt(0.5) / 2.0;
	const QPointF dir(std::sqrt(0.5), std::sqrt(0.5));
	QLinearGradient linear(centre - dir * half, centre + dir * half);
	linear.setColorAt(0.0, QColor(0xe0, 0xf2, 0xfe));
	linear.setColorAt(0.48, QColor(0xcc, 0xfb, 0xf1));
	linear.setColorAt(1.0, QColor(0xdb, 0xea, 0xfe));
	p.fillRect(image.rect(), linear);
	auto glow = [&](double fx, double fy, double radius, QColor colour) {
		QRadialGradient g(QPointF(cx * fx, cy * fy), radius * s);
		g.setColorAt(0.0, colour);
		colour.setAlphaF(0.0f);
		g.setColorAt(1.0, colour);
		p.fillRect(image.rect(), g);
	};
	glow(0.82, 0.22, 480.0, QColor(59, 130, 246, 77)); // blue under
	glow(0.18, 0.18, 544.0, QColor(45, 212, 191, 87)); // teal on top
	return image;
}

// The value: one line for a number (smaller if it does not fit), names wrapped to the width.
QImage drawText(const QString &value, bool names, uint32_t cx)
{
	const double s = scaleOf(cx);
	const double maxWidth = cx - 32.0 * s;
	double pixels = valuePixels(names, cx);
	QFont font = screenFont(pixels);
	QFontMetricsF fm(font);
	if (!names) {
		const double w = fm.horizontalAdvance(value);
		if (w > maxWidth) {
			pixels *= maxWidth / w;
			font = screenFont(pixels);
			fm = QFontMetricsF(font);
		}
	}
	int flags = int(Qt::AlignHCenter | Qt::AlignTop);
	if (names)
		flags |= int(Qt::TextWordWrap);
	const QRectF bound = fm.boundingRect(QRectF(0, 0, maxWidth, 1e6), flags, value);
	const int w = std::max(1, int(std::ceil(bound.width())) + 8);
	// At least 1.1 lines high, as the page keeps the value's box.
	const int h = std::max(int(std::ceil(bound.height())), int(std::ceil(1.1 * pixels)));
	QImage image(w, h, QImage::Format_RGBA8888_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setFont(font);
	p.setPen(TextColour);
	p.drawText(QRectF(0, 0, w, bound.height()), flags, value);
	return image;
}

// The numbers drawn, as small round chips in rows (at most 896 wide), centred.
QImage drawHistory(const QStringList &history, uint32_t cx)
{
	const double s = scaleOf(cx);
	const double chip = 36.0 * s, gap = 8.0 * s, maxWidth = std::min(896.0 * s, cx - 32.0 * s);
	const QFont font = screenFont(14.0 * s);
	const QFontMetricsF fm(font);
	struct Item {
		QString text;
		double w;
	};
	std::vector<std::vector<Item>> rows(1);
	double rowWidth = 0.0;
	for (const QString &number : history) {
		const double w = std::max(chip, fm.horizontalAdvance(number) + 14.0 * s);
		if (!rows.back().empty() && rowWidth + gap + w > maxWidth) {
			rows.emplace_back();
			rowWidth = 0.0;
		}
		rowWidth += (rows.back().empty() ? 0.0 : gap) + w;
		rows.back().push_back({number, w});
	}
	const int w = int(std::ceil(maxWidth)) + 4;
	const int h = int(std::ceil(rows.size() * chip + (rows.size() - 1) * gap)) + 4;
	QImage image(w, h, QImage::Format_RGBA8888_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setFont(font);
	double y = 2.0;
	for (const auto &row : rows) {
		double width = 0.0;
		for (const Item &item : row)
			width += item.w;
		width += gap * double(row.size() - 1);
		double x = (w - width) / 2.0;
		for (const Item &item : row) {
			const QRectF r(x, y, item.w, chip);
			p.setPen(QPen(QColor(255, 255, 255, 204), std::max(1.0, s)));
			p.setBrush(QColor(255, 255, 255, 179));
			p.drawRoundedRect(r, chip / 2.0, chip / 2.0);
			p.setPen(ChipText);
			p.drawText(r, Qt::AlignCenter, item.text);
			x += item.w + gap;
		}
		y += chip + gap;
	}
	return image;
}

} // namespace RafflePictures
