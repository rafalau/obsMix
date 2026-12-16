#include "LayerLayouts.hpp"

#include <QPainter>
#include <QPixmap>
#include <QtGlobal>

#include <algorithm>
#include <iterator>

namespace {

Placement at(double zoom, double panX, double panY)
{
	Placement p;
	p.zoom = zoom;
	p.panX = panX;
	p.panY = panY;
	return p;
}

// A window of the output (fractions of its width and height). The picture fills it: it is never
// stretched, what does not fit is cropped equally on both sides.
Placement window(double x, double y, double w, double h)
{
	const double zoom = std::max(w, h);
	Placement p = at(zoom, 2 * (x + w / 2) - 1, 1 - 2 * (y + h / 2));
	if (!qFuzzyCompare(w, h)) {
		p.crop = true;
		p.cropX1 = (1 - w / zoom) / 2;
		p.cropX2 = 1 - p.cropX1;
		p.cropY1 = (1 - h / zoom) / 2;
		p.cropY2 = 1 - p.cropY1;
	}
	return p;
}

// Rows of equal windows, each row and the whole centred on the output.
std::vector<Placement> rows(const std::vector<int> &counts, double w, double h, double gapX = 0, double gapY = 0)
{
	std::vector<Placement> out;
	const double n = double(counts.size());
	double y = (1 - n * h - (n - 1) * gapY) / 2;
	for (int count : counts) {
		double x = (1 - count * w - (count - 1) * gapX) / 2;
		for (int i = 0; i < count; i++, x += w + gapX)
			out.push_back(window(x, y, w, h));
		y += h + gapY;
	}
	return out;
}

// A large window (layer 1) and on its right a column of n equal windows (layers 2..), all with
// the same small gap (1% of the width; down, the same in pixels). The column is never taller than
// the large window: one window is half its height, centred; 2 or 3 fill its height.
std::vector<Placement> largeAndColumn(int n)
{
	const double gap = 0.01, gapDown = gap * 16 / 9;
	const double large = 0.767, top = (1 - large) / 2;
	const double columnX = gap + large + gap, columnW = 1 - gap - columnX;
	std::vector<Placement> out{window(gap, top, large, large)};
	const double h = n == 1 ? large / 2 : (large - (n - 1) * gapDown) / n;
	double y = n == 1 ? (1 - h) / 2 : top;
	for (int i = 0; i < n; i++, y += h + gapDown)
		out.push_back(window(columnX, y, columnW, h));
	return out;
}

std::vector<LayerLayout> build()
{
	const double third = 1.0 / 3;
	return {
		{"Side by side", {at(0.5, -0.5, 0), at(0.5, 0.5, 0)}},
		{"Side by side, cropped", {window(0, 0, 0.5, 1), window(0.5, 0, 0.5, 1)}},
		{"Top and bottom, cropped", {window(0, 0, 1, 0.5), window(0, 0.5, 1, 0.5)}},

		{"Large and one right", largeAndColumn(1)},
		{"Large and two right", largeAndColumn(2)},
		{"Large and three right", largeAndColumn(3)},

		{"One and two", {window(0, 0, 0.5, 1), at(0.5, 0.5, 0.5), at(0.5, 0.5, -0.5)}},
		{"Three in a row", rows({3}, 0.32, 0.32, 0.01)},
		{"Three in a row, cropped", rows({3}, 0.95 / 3, 0.4, 0.04 / 3)},
		{"Three, full screen", rows({3}, third, 1)},
		{"Four", rows({2, 2}, 0.5, 0.5)},
		{"Four, spaced", rows({2, 2}, 0.485, 0.485, 0.01, 0.01 * 16 / 9)},
		{"Four, full screen", rows({4}, 0.25, 1)},

		{"Five, edge to edge", rows({3, 2}, third, third)},
		{"Five, spaced", rows({3, 2}, 0.32, 0.32, 0.01, 0.01 * 16 / 9)},
		{"Five, full screen", rows({5}, 0.2, 1)},

		{"Six, edge to edge", rows({3, 3}, third, third)},
		{"Six, margin", rows({3, 3}, 0.296, 0.296)},
		{"Six, spaced", rows({3, 3}, 0.32, 0.32, 0.01, 0.01 * 16 / 9)}, // the same small gap across and down
		{"Six, medium", rows({3, 3}, 0.25, 0.25, 0.06, 0.093)},
		{"Six, small", rows({3, 3}, 0.22, 0.22, 0.109, 0.196)},
		{"Six, full screen", rows({3, 3}, third, 0.5)},

		{"Seven, two strips", rows({4, 3}, 0.25, 0.25, 0, 0.08)},
		{"Seven, spaced", rows({4, 3}, 0.2325, 0.2325, 0.0135, 0.024)},
		{"Seven, cropped", rows({4, 3}, 0.174, 0.248, 0.026, 0.052)},

		{"Eight, edge to edge", rows({4, 4}, 0.25, 0.25)},
		{"Eight, spaced", rows({4, 4}, 0.24, 0.24, 0.008, 0.008 * 16 / 9)},
		{"Eight, full screen", rows({4, 4}, 0.25, 0.5)},

		{"Nine, full screen", rows({3, 3, 3}, third, third)},
		{"Nine, margin", rows({3, 3, 3}, 0.272, 0.272)},
		{"Nine, spaced", rows({3, 3, 3}, 0.255, 0.255, 0.0175, 0.031)},
	};
}

} // namespace

const std::vector<LayerLayout> &layerLayouts()
{
	static const std::vector<LayerLayout> list = build();
	return list;
}

QRectF placementBox(const Placement &p)
{
	const double w = p.zoom * p.zoomX, h = p.zoom * p.zoomY;
	const QRectF box((1 + p.panX - w) / 2, (1 - p.panY - h) / 2, w, h);
	if (!p.crop)
		return box;
	return QRectF(box.left() + w * p.cropX1, box.top() + h * p.cropY1, w * (p.cropX2 - p.cropX1), h * (p.cropY2 - p.cropY1));
}

// A layout drawn as boxes on the output (16:9), numbered like the layers.
QIcon layoutIcon(const LayerLayout &layout)
{
	const QSize size = LayoutIconSize;
	QPixmap pm(size * 2);
	pm.setDevicePixelRatio(2);
	pm.fill(QColor(0x3A, 0x44, 0x50)); // the output (the main picture)
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	static const QColor colours[] = {QColor(0x8B, 0x6C, 0xFF), QColor(0xE0, 0x4F, 0x4F), QColor(0x3F, 0xB9, 0x6B),
					 QColor(0xC9, 0x8A, 0x1E), QColor(0x2F, 0x86, 0xD6), QColor(0xD0, 0x55, 0x9A),
					 QColor(0x2A, 0x9D, 0x96), QColor(0xD9, 0x6B, 0x2B), QColor(0x6E, 0x9E, 0x1F)};
	QFont f = p.font();
	f.setPixelSize(9);
	f.setBold(true);
	p.setFont(f);
	for (size_t i = 0; i < layout.layers.size(); i++) {
		const Placement &l = layout.layers[i];
		const QRectF part = placementBox(l);
		const QRectF box(part.x() * size.width(), part.y() * size.height(), part.width() * size.width(),
				 part.height() * size.height());
		p.setPen(l.border ? QPen(Qt::white, 1) : Qt::NoPen);
		p.setBrush(colours[i % std::size(colours)]);
		p.drawRoundedRect(box, l.border ? 2 : 0, l.border ? 2 : 0);
		p.setPen(Qt::white);
		p.drawText(box, Qt::AlignCenter, QString::number(i + 1));
	}
	p.end();
	QIcon icon(pm);
	icon.addPixmap(pm, QIcon::Selected); // chosen: the same colours, not tinted
	return icon;
}
