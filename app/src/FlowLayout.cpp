#include "FlowLayout.hpp"

#include <QWidget>

FlowLayout::FlowLayout(QWidget *parent, int spacing) : QLayout(parent), gap(spacing)
{
	setContentsMargins(2, 2, 2, 2);
}

FlowLayout::~FlowLayout()
{
	while (QLayoutItem *item = takeAt(0))
		delete item;
}

void FlowLayout::addItem(QLayoutItem *item)
{
	items.append(item);
}

int FlowLayout::count() const
{
	return int(items.size());
}

QLayoutItem *FlowLayout::itemAt(int index) const
{
	return items.value(index);
}

QLayoutItem *FlowLayout::takeAt(int index)
{
	if (index >= 0 && index < items.size())
		return items.takeAt(index);
	return nullptr;
}

Qt::Orientations FlowLayout::expandingDirections() const
{
	return {};
}

bool FlowLayout::hasHeightForWidth() const
{
	return true;
}

int FlowLayout::heightForWidth(int width) const
{
	return doLayout(QRect(0, 0, width, 0), true);
}

QSize FlowLayout::minimumSize() const
{
	QSize size;
	for (const QLayoutItem *item : items)
		size = size.expandedTo(item->minimumSize());
	const QMargins m = contentsMargins();
	return size + QSize(m.left() + m.right(), m.top() + m.bottom());
}

QSize FlowLayout::sizeHint() const
{
	return minimumSize();
}

void FlowLayout::setGeometry(const QRect &rect)
{
	QLayout::setGeometry(rect);
	doLayout(rect, false);
}

int FlowLayout::doLayout(const QRect &rect, bool testOnly) const
{
	const QMargins m = contentsMargins();
	const QRect area = rect.adjusted(m.left(), m.top(), -m.right(), -m.bottom());
	int x = area.x();
	int y = area.y();
	int lineHeight = 0;

	for (QLayoutItem *item : items) {
		// Tiles filtered out by category or search are hidden explicitly and take no space.
		if (item->widget() && item->widget()->isHidden())
			continue;

		const QSize hint = item->sizeHint();
		int nextX = x + hint.width() + gap;
		if (nextX - gap > area.right() + 1 && lineHeight > 0) {
			x = area.x();
			y += lineHeight + gap;
			nextX = x + hint.width() + gap;
			lineHeight = 0;
		}
		if (!testOnly)
			item->setGeometry(QRect(QPoint(x, y), hint));
		x = nextX;
		lineHeight = qMax(lineHeight, hint.height());
	}
	return y + lineHeight - rect.y() + m.bottom();
}
