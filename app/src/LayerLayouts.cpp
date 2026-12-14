#include "LayerLayouts.hpp"

#include <QtGlobal>

#include <algorithm>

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

// A small window (layer 1) beside a large one (layer 2, not cropped), centred on the output.
std::vector<Placement> pair(double smallW, double smallH, double large, double gap, bool smallOnLeft)
{
	const double left = (1 - smallW - gap - large) / 2;
	const double smallX = smallOnLeft ? left : left + large + gap;
	const double largeX = smallOnLeft ? left + smallW + gap : left;
	return {window(smallX, (1 - smallH) / 2, smallW, smallH), window(largeX, (1 - large) / 2, large, large)};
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
	Placement pip = at(0.3, 0.62, 0.58);
	pip.border = true;
	pip.thickness = 4;
	pip.radius = 12;
	const double third = 1.0 / 3;
	return {
		{"Picture in picture", {pip}},
		{"Side by side", {at(0.5, -0.5, 0), at(0.5, 0.5, 0)}},
		{"Side by side, cropped", {window(0, 0, 0.5, 1), window(0.5, 0, 0.5, 1)}},
		{"Top and bottom, cropped", {window(0, 0, 1, 0.5), window(0, 0.5, 1, 0.5)}},

		{"Large and narrow right", pair(0.25, 0.75, 0.75, 0, false)},
		{"Large and narrow right, margin", pair(0.7 / 3, 0.7, 0.7, 0, false)},
		{"Large and narrow right, spaced", pair(0.7 / 3, 0.7, 0.7, 0.0225, false)},
		{"Narrow left and large", pair(0.25, 0.75, 0.75, 0, true)},
		{"Narrow left and large, margin", pair(0.7 / 3, 0.7, 0.7, 0, true)},
		{"Narrow left and large, spaced", pair(0.7 / 3, 0.7, 0.7, 0.0225, true)},
		{"Square left and large", pair(0.35, 0.65, 0.65, 0, true)},
		{"Small left and large", pair(0.27, 0.27, 0.62, 0.031, true)},
		{"Tall left and large, spaced", pair(0.245, 0.57, 0.57, 0.057, true)},
		{"Large and one right", largeAndColumn(1)},
		{"Large and two right", largeAndColumn(2)},
		{"Large and three right", largeAndColumn(3)},

		{"One and two", {window(0, 0, 0.5, 1), at(0.5, 0.5, 0.5), at(0.5, 0.5, -0.5)}},
		{"Three in a row", rows({3}, 0.32, 0.32, 0.01)},
		{"Three in a row, cropped", rows({3}, 0.95 / 3, 0.4, 0.04 / 3)},
		{"Four", rows({2, 2}, 0.5, 0.5)},

		{"Six, edge to edge", rows({3, 3}, third, third)},
		{"Six, margin", rows({3, 3}, 0.296, 0.296)},
		{"Six, two strips", rows({3, 3}, 0.296, 0.296, 0, 0.096)},
		{"Six, spaced", rows({3, 3}, 0.32, 0.32, 0.01, 0.01 * 16 / 9)}, // the same small gap across and down
		{"Six, medium", rows({3, 3}, 0.25, 0.25, 0.06, 0.093)},
		{"Six, small", rows({3, 3}, 0.22, 0.22, 0.109, 0.196)},
		{"Six, full screen", rows({3, 3}, third, 0.5)},
		{"Six, cropped, margin", rows({3, 3}, 0.207, 0.34)},
		{"Six, cropped, spaced", rows({3, 3}, 0.179, 0.267, 0.052, 0.077)},

		{"Seven, two strips", rows({4, 3}, 0.25, 0.25, 0, 0.08)},
		{"Seven, spaced", rows({4, 3}, 0.2325, 0.2325, 0.0135, 0.024)},
		{"Seven, small", rows({4, 3}, 0.2, 0.2, 0.046, 0.079)},
		{"Seven, cropped", rows({4, 3}, 0.174, 0.248, 0.026, 0.052)},

		{"Nine, full screen", rows({3, 3, 3}, third, third)},
		{"Nine, margin", rows({3, 3, 3}, 0.272, 0.272)},
		{"Nine, spaced", rows({3, 3, 3}, 0.255, 0.255, 0.0175, 0.031)},
		{"Nine, small", rows({3, 3, 3}, 0.2235, 0.2235, 0.0675, 0.081)},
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
