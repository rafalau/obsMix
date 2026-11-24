// Title Designer (docs/14): selecting several items (Shift / Ctrl), moving them together and
// aligning / distributing them, like Photoshop's Move tool options.
#include "TitleDesigner.hpp"

#include <algorithm>

namespace {

bool startsWith(const ElementPath &path, const ElementPath &prefix)
{
	return !prefix.isEmpty() && path.size() >= prefix.size() && std::equal(prefix.begin(), prefix.end(), path.begin());
}

} // namespace

QVector<ElementPath> TitleDesigner::selectedPaths() const
{
	QVector<ElementPath> all;
	if (TitleModel::at(doc, current))
		all << current;
	for (const ElementPath &p : others)
		if (TitleModel::at(doc, p) && !all.contains(p))
			all << p;
	// An item inside a selected group moves with the group: only the group counts.
	QVector<ElementPath> out;
	for (const ElementPath &p : all) {
		bool inside = false;
		for (const ElementPath &q : all)
			inside = inside || (q != p && startsWith(p, q));
		if (!inside)
			out << p;
	}
	return out;
}

bool TitleDesigner::isSelected(const ElementPath &path) const
{
	return !path.isEmpty() && (path == current || others.contains(path));
}

void TitleDesigner::toggleSelected(const ElementPath &path)
{
	if (!TitleModel::at(doc, path))
		return;
	if (isSelected(path)) {
		// Out of the selection; the last other one becomes the main one.
		others.removeAll(path);
		if (path == current)
			current = others.isEmpty() ? ElementPath() : others.takeLast();
	} else {
		if (TitleModel::at(doc, current))
			others << current;
		current = path;
	}
	emit selectionChanged();
}

void TitleDesigner::setSelection(const ElementPath &primary, const QVector<ElementPath> &all)
{
	ElementPath main = TitleModel::at(doc, primary) ? primary : (all.isEmpty() ? ElementPath() : all.first());
	QVector<ElementPath> rest;
	for (const ElementPath &p : all)
		if (p != main && TitleModel::at(doc, p) && !rest.contains(p))
			rest << p;
	if (main == current && rest == others)
		return;
	current = main;
	others = rest;
	emit selectionChanged();
}

void TitleDesigner::dropStaleSelection()
{
	others.erase(std::remove_if(others.begin(), others.end(),
				    [this](const ElementPath &p) { return !TitleModel::at(doc, p) || p == current; }),
		     others.end());
}

void TitleDesigner::moveSelected(double dx, double dy, const QString &mergeKey)
{
	const QVector<ElementPath> paths = selectedPaths();
	if (paths.isEmpty() || (dx == 0.0 && dy == 0.0))
		return;
	change(
		[paths, dx, dy](Title::Document &d) {
			for (const ElementPath &p : paths)
				if (Title::Element *e = TitleModel::at(d, p); e && !e->locked)
					TitleModel::move(*e, dx, dy);
		},
		mergeKey);
}

void TitleDesigner::align(Align how)
{
	const QVector<ElementPath> paths = selectedPaths();
	if (paths.isEmpty())
		return;
	// The reference: the box around every selected item, or the title for a single one.
	QRectF box;
	if (paths.size() == 1) {
		box = QRectF(QPointF(0, 0), doc.size);
	} else {
		for (const ElementPath &p : paths)
			box = box.isNull() ? TitleModel::at(doc, p)->rect : box.united(TitleModel::at(doc, p)->rect);
	}
	if (how == Align::DistributeH || how == Align::DistributeV) {
		if (paths.size() < 3)
			return; // spacing needs three or more
		// Equal gaps between the items, from the first to the last (in the order they stand).
		const bool horizontal = how == Align::DistributeH;
		QVector<ElementPath> order = paths;
		std::sort(order.begin(), order.end(), [this, horizontal](const ElementPath &a, const ElementPath &b) {
			const QRectF ra = TitleModel::at(doc, a)->rect, rb = TitleModel::at(doc, b)->rect;
			return horizontal ? ra.left() < rb.left() : ra.top() < rb.top();
		});
		double used = 0.0;
		for (const ElementPath &p : order) {
			const QRectF r = TitleModel::at(doc, p)->rect;
			used += horizontal ? r.width() : r.height();
		}
		const double gap = ((horizontal ? box.width() : box.height()) - used) / double(order.size() - 1);
		change([order, horizontal, gap, box](Title::Document &d) {
			double at = horizontal ? box.left() : box.top();
			for (const ElementPath &p : order) {
				Title::Element *e = TitleModel::at(d, p);
				if (!e)
					continue;
				if (!e->locked)
					TitleModel::move(*e, horizontal ? at - e->rect.left() : 0.0, horizontal ? 0.0 : at - e->rect.top());
				at += (horizontal ? e->rect.width() : e->rect.height()) + gap;
			}
		});
		return;
	}
	change([paths, how, box](Title::Document &d) {
		for (const ElementPath &p : paths) {
			Title::Element *e = TitleModel::at(d, p);
			if (!e || e->locked)
				continue;
			const QRectF r = e->rect;
			double dx = 0.0, dy = 0.0;
			switch (how) {
			case Align::Left:
				dx = box.left() - r.left();
				break;
			case Align::HCentre:
				dx = box.center().x() - r.center().x();
				break;
			case Align::Right:
				dx = box.right() - r.right();
				break;
			case Align::Top:
				dy = box.top() - r.top();
				break;
			case Align::VCentre:
				dy = box.center().y() - r.center().y();
				break;
			case Align::Bottom:
				dy = box.bottom() - r.bottom();
				break;
			default:
				break;
			}
			TitleModel::move(*e, dx, dy);
		}
	});
}
