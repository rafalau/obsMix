#include "TitleCanvas.hpp"

#include "TitleDesigner.hpp"

#include <QCursor>
#include <QKeyEvent>
#include <QWheelEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>

namespace {

constexpr double HandleSize = 9.0; // widget pixels
constexpr double SnapDistance = 7.0; // widget pixels
constexpr double HoldSeconds = 1.5;  // Preview: shown still between In and Out

QTransform rotationOf(const Title::Element &e)
{
	QTransform t;
	if (e.rotation == 0.0)
		return t;
	const QPointF c = e.rect.center();
	t.translate(c.x(), c.y());
	t.rotate(e.rotation);
	t.translate(-c.x(), -c.y());
	return t;
}

// Leaves and groups in drawing order, with their paths (for picking and snapping).
void flatten(const QVector<Title::Element> &list, const ElementPath &base, QVector<QPair<ElementPath, const Title::Element *>> *out)
{
	for (int i = 0; i < list.size(); i++) {
		ElementPath path = base;
		path << i;
		const Title::Element &e = list[i];
		if (!e.visible)
			continue;
		out->push_back({path, &e});
		flatten(e.children, path, out);
	}
}

bool startsWith(const ElementPath &path, const ElementPath &prefix)
{
	return path.size() >= prefix.size() && path.mid(0, prefix.size()) == prefix;
}

} // namespace

TitleCanvas::TitleCanvas(TitleDesigner *designer) : QWidget(designer), designer(designer)
{
	setFocusPolicy(Qt::StrongFocus);
	setMouseTracking(true);
	setMinimumSize(480, 270);
	timer.setInterval(33);
	connect(&timer, &QTimer::timeout, this, &TitleCanvas::tick);
	connect(designer, &TitleDesigner::documentChanged, this, [this] {
		stopPreview();
		stale = true;
		update();
	});
	connect(designer, &TitleDesigner::selectionChanged, this, qOverload<>(&QWidget::update));
}

QRectF TitleCanvas::view() const
{
	const QSizeF size = designer->document().size;
	if (zoom > 0.0)
		return QRectF(pan, size * zoom);
	QSizeF fit = size;
	fit.scale(QSizeF(width() - 24, height() - 24), Qt::KeepAspectRatio);
	return QRectF(QPointF((width() - fit.width()) / 2, (height() - fit.height()) / 2), fit);
}

double TitleCanvas::scale() const
{
	return view().width() / std::max(1, designer->document().size.width());
}

void TitleCanvas::setTool(int kind)
{
	toolKind = kind;
	setCursor(kind >= 0 ? Qt::CrossCursor : Qt::ArrowCursor);
}

void TitleCanvas::fitToWindow()
{
	zoom = 0.0;
	emit viewChanged();
	update();
}

void TitleCanvas::zoomBy(double factor, const QPointF &at)
{
	const QPointF title = toTitle(at);
	const double s = std::clamp(scale() * factor, 0.05, 8.0);
	zoom = s;
	pan = at - title * s; // the point under the mouse stays where it is
	emit viewChanged();
	update();
}

void TitleCanvas::wheelEvent(QWheelEvent *event)
{
	const QPointF d = event->angleDelta();
	if (event->modifiers() & Qt::ControlModifier) {
		zoomBy(std::pow(1.0015, d.y()), event->position());
		return;
	}
	if (zoom <= 0.0) {
		zoom = scale();
		pan = view().topLeft();
	}
	pan += event->modifiers() & Qt::ShiftModifier ? QPointF(d.y() / 2.0, 0.0) : QPointF(d.x() / 2.0, d.y() / 2.0);
	emit viewChanged();
	update();
}

void TitleCanvas::resizeEvent(QResizeEvent *)
{
	emit viewChanged();
}

void TitleCanvas::keyReleaseEvent(QKeyEvent *event)
{
	if (event->key() == Qt::Key_Space && !event->isAutoRepeat()) {
		space = false;
		setCursor(toolKind >= 0 ? Qt::CrossCursor : Qt::ArrowCursor);
	}
	QWidget::keyReleaseEvent(event);
}

QTransform TitleCanvas::titleToWidget() const
{
	const QRectF v = view();
	QTransform t;
	t.translate(v.left(), v.top());
	t.scale(scale(), scale());
	return t;
}

QPointF TitleCanvas::toTitle(const QPointF &widget) const
{
	return titleToWidget().inverted().map(widget);
}

QPolygonF TitleCanvas::handlePoints(const Title::Element &e) const
{
	const QRectF r = e.rect;
	const QPolygonF local{r.topLeft(),	QPointF(r.center().x(), r.top()),    r.topRight(),
			      QPointF(r.right(), r.center().y()), r.bottomRight(), QPointF(r.center().x(), r.bottom()),
			      r.bottomLeft(),	QPointF(r.left(), r.center().y())};
	return rotationOf(e).map(local);
}

QPointF TitleCanvas::rotateHandle(const Title::Element &e) const
{
	const QPointF top(e.rect.center().x(), e.rect.top() - 30.0 / scale());
	return rotationOf(e).map(top);
}

QRectF TitleCanvas::selectionBox() const
{
	QRectF box;
	for (const ElementPath &p : designer->selectedPaths())
		if (const Title::Element *e = TitleModel::at(designer->document(), p))
			box = box.isNull() ? e->rect : box.united(e->rect);
	return box;
}

int TitleCanvas::handleAt(const QPointF &widget) const
{
	const Title::Element *e = designer->selected();
	if (!e || e->locked || designer->selectedPaths().size() > 1) // several items: no resize / turn
		return -1;
	const QTransform t = titleToWidget();
	auto near = [&](const QPointF &title) {
		const QPointF d = t.map(title) - widget;
		return std::abs(d.x()) <= HandleSize && std::abs(d.y()) <= HandleSize;
	};
	if (e->kind != Title::Element::Group && near(rotateHandle(*e)))
		return 8;
	const QPolygonF points = handlePoints(*e);
	for (int i = 0; i < points.size(); i++)
		if (near(points[i]))
			return i;
	return -1;
}

void TitleCanvas::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	paintScene(p);
	paintRulers(p); // always on top
}

void TitleCanvas::paintScene(QPainter &p)
{
	p.fillRect(rect(), QColor(0x1B, 0x1D, 0x23));
	const QRectF v = view();
	// Transparent parts show as a checkerboard (titles are drawn over the video).
	const int cell = 12;
	p.save();
	p.setClipRect(v);
	const QRectF shown = v.intersected(QRectF(rect())); // only the visible part (zoomed in, the picture is huge)
	const int x0 = int(v.left()) + int((shown.left() - v.left()) / cell) * cell;
	const int y0 = int(v.top()) + int((shown.top() - v.top()) / cell) * cell;
	for (int y = y0; y < shown.bottom(); y += cell)
		for (int x = x0; x < shown.right(); x += cell)
			p.fillRect(x, y, cell, cell, ((x - int(v.left())) / cell + (y - int(v.top())) / cell) % 2 ? QColor(0x3A, 0x3F, 0x45) : QColor(0x2C, 0x31, 0x36));
	p.restore();

	p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
	if (previewing()) {
		paintPreview(p);
		return;
	}
	if (stale) {
		image = Title::render(designer->document(), {});
		stale = false;
	}
	p.drawImage(v, image);

	// Guides while dragging.
	const QTransform t = titleToWidget();
	paintSafeAreas(p, t);
	paintGuides(p, t);
	if (drag == Draw) {
		p.setPen(QPen(QColor(0x00, 0xA2, 0xFF), 1, Qt::DashLine));
		p.setBrush(QColor(0x00, 0xA2, 0xFF, 40));
		p.drawRect(QRectF(pressWidget, mapFromGlobal(QCursor::pos()).toPointF()).normalized());
	}
	p.setPen(QPen(QColor(0xFF, 0x3D, 0xB0), 1));
	for (const QLineF &g : guides)
		p.drawLine(t.map(g));

	// Several items: each outlined, a dashed box around them all, no handles.
	const QVector<ElementPath> chosen = designer->selectedPaths();
	if (chosen.size() > 1) {
		p.setBrush(Qt::NoBrush);
		for (const ElementPath &path : chosen)
			if (const Title::Element *x = TitleModel::at(designer->document(), path)) {
				p.setPen(QPen(path == designer->selection() ? QColor(0x00, 0xA2, 0xFF) : QColor(0x6C, 0xC4, 0xFF), 1.5));
				p.drawPolygon(t.map(rotationOf(*x).map(QPolygonF(x->rect))));
			}
		p.setPen(QPen(QColor(0x00, 0xA2, 0xFF), 1, Qt::DashLine));
		p.drawRect(t.mapRect(selectionBox()));
		return;
	}
	// One item: outline, 8 handles, the turning handle.
	const Title::Element *e = designer->selected();
	if (!e)
		return;
	const QPolygonF outline = t.map(rotationOf(*e).map(QPolygonF(e->rect)));
	p.setPen(QPen(QColor(0x00, 0xA2, 0xFF), 1.5));
	p.setBrush(Qt::NoBrush);
	p.drawPolygon(outline);
	if (e->locked)
		return;
	p.setBrush(Qt::white);
	p.setPen(QPen(QColor(0x00, 0x6B, 0xB7), 1));
	for (const QPointF &h : handlePoints(*e)) {
		const QPointF w = t.map(h);
		p.drawRect(QRectF(w.x() - HandleSize / 2, w.y() - HandleSize / 2, HandleSize, HandleSize));
	}
	if (e->kind != Title::Element::Group) {
		const QPointF top = t.map(rotationOf(*e).map(QPointF(e->rect.center().x(), e->rect.top())));
		const QPointF r = t.map(rotateHandle(*e));
		p.setPen(QPen(QColor(0x00, 0xA2, 0xFF), 1));
		p.drawLine(top, r);
		p.setBrush(QColor(0x00, 0xA2, 0xFF));
		p.drawEllipse(r, HandleSize / 2 + 1, HandleSize / 2 + 1);
	}
}

void TitleCanvas::mousePressEvent(QMouseEvent *event)
{
	setFocus();
	const QPointF pos = event->position();
	pressWidget = pos;
	clickedInGroup.clear();
	// Moving the view: middle button, or Space + drag (like Photoshop's hand).
	if (event->button() == Qt::MiddleButton || (event->button() == Qt::LeftButton && space)) {
		if (zoom <= 0.0) {
			zoom = scale();
			pan = view().topLeft();
		}
		panStart = pan;
		drag = Pan;
		setCursor(Qt::ClosedHandCursor);
		return;
	}
	if (event->button() != Qt::LeftButton)
		return;
	stopPreview();
	if (guidePress(pos)) // out of a ruler, or an existing guide
		return;
	if (toolKind >= 0) {
		drag = Draw; // a shape / text tool: drag out its box
		pressTitle = toTitle(pos);
		return;
	}
	handle = handleAt(pos);
	pressTitle = toTitle(pos);
	if (handle >= 0) {
		const Title::Element *e = designer->selected();
		drag = handle == 8 ? Rotate : Resize;
		startRect = e->rect;
		startRotation = e->rotation;
		designer->endMerge();
		return;
	}
	// The front-most item under the mouse (not locked ones).
	QVector<QPair<ElementPath, const Title::Element *>> items;
	flatten(designer->document().elements, {}, &items);
	ElementPath hit;
	for (int i = int(items.size()) - 1; i >= 0; i--) {
		const Title::Element *e = items[i].second;
		if (e->locked || e->kind == Title::Element::Group)
			continue;
		const QPointF local = rotationOf(*e).inverted().map(pressTitle);
		if (e->rect.contains(local)) {
			hit = items[i].first;
			break;
		}
	}
	// Clicking inside a selected group keeps the group (layers pick a group; the canvas moves it).
	for (const ElementPath &p : designer->selectedPaths()) {
		const Title::Element *g = TitleModel::at(designer->document(), p);
		if (g && g->kind == Title::Element::Group && !hit.isEmpty() && startsWith(hit, p))
			hit = p;
	}
	if (event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) {
		// Shift / Ctrl: this item in or out of the selection.
		if (hit.isEmpty())
			return;
		designer->toggleSelected(hit);
		if (!designer->isSelected(hit))
			return;
	} else if (!designer->isSelected(hit)) {
		designer->select(hit);
	} else if (designer->selectedPaths().size() > 1) {
		clickedInGroup = hit; // kept to drag them all; a click without moving leaves just this one
	}
	bool movable = false;
	for (const ElementPath &p : designer->selectedPaths())
		if (const Title::Element *x = TitleModel::at(designer->document(), p))
			movable = movable || !x->locked;
	if (movable) {
		drag = Move;
		startRect = selectionBox();
		designer->endMerge();
	}
}

void TitleCanvas::snapMove(QRectF *r)
{
	guides.clear();
	const QSizeF size = designer->document().size;
	QVector<double> xs{0.0, size.width() / 2, size.width()}, ys{0.0, size.height() / 2, size.height()};
	addSnapLines(&xs, &ys); // safe areas and guides
	QVector<QPair<ElementPath, const Title::Element *>> items;
	flatten(designer->document().elements, {}, &items);
	for (const auto &[path, e] : items) {
		bool mine = e->kind == Title::Element::Group;
		for (const ElementPath &p : designer->selectedPaths())
			mine = mine || path == p || startsWith(path, p);
		if (mine)
			continue;
		xs << e->rect.left() << e->rect.center().x() << e->rect.right();
		ys << e->rect.top() << e->rect.center().y() << e->rect.bottom();
	}
	const double limit = SnapDistance / scale();
	auto best = [limit](const QVector<double> &mine, const QVector<double> &targets, double *shift, double *line) {
		double found = limit + 1.0;
		for (double m : mine)
			for (double t : targets)
				if (std::abs(t - m) < std::abs(found) && std::abs(t - m) <= limit) {
					found = t - m;
					*line = t;
				}
		*shift = std::abs(found) <= limit ? found : 0.0;
		return std::abs(found) <= limit;
	};
	double dx = 0.0, dy = 0.0, lx = 0.0, ly = 0.0;
	if (best({r->left(), r->center().x(), r->right()}, xs, &dx, &lx))
		guides << QLineF(lx, 0, lx, size.height());
	if (best({r->top(), r->center().y(), r->bottom()}, ys, &dy, &ly))
		guides << QLineF(0, ly, size.width(), ly);
	r->translate(dx, dy);
}

void TitleCanvas::mouseMoveEvent(QMouseEvent *event)
{
	const QPointF pos = event->position();
	emit pointerMoved(toTitle(pos));
	if (guideMove(pos))
		return;
	if (drag == Pan) {
		pan = panStart + (pos - pressWidget);
		emit viewChanged();
		update();
		return;
	}
	if (drag == Draw) {
		update();
		return;
	}
	if (drag == None) {
		if (guideHover(pos))
			return;
		if (toolKind >= 0 || space)
			return;
		const int h = handleAt(pos);
		setCursor(h == 8				? Qt::CrossCursor
			  : (h == 0 || h == 4)			? Qt::SizeFDiagCursor
			  : (h == 2 || h == 6)			? Qt::SizeBDiagCursor
			  : (h == 1 || h == 5)			? Qt::SizeVerCursor
			  : (h == 3 || h == 7)			? Qt::SizeHorCursor
								: Qt::ArrowCursor);
		return;
	}
	const QPointF now = toTitle(pos);
	const bool shift = event->modifiers() & Qt::ShiftModifier;
	if (drag == Move) {
		QRectF r = startRect.translated(now - pressTitle);
		if (!(event->modifiers() & Qt::AltModifier)) // Alt: no snapping
			snapMove(&r);
		const QPointF d = r.topLeft() - selectionBox().topLeft();
		designer->moveSelected(d.x(), d.y(), QStringLiteral("drag")); // every selected item together
	} else if (drag == Rotate) {
		const QPointF c = startRect.center();
		double angle = std::atan2(now.y() - c.y(), now.x() - c.x()) * 180.0 / 3.14159265358979323846 + 90.0;
		if (shift)
			angle = std::round(angle / 15.0) * 15.0; // Shift: steps of 15 degrees
		angle = std::fmod(angle + 360.0, 360.0);
		if (angle > 180.0)
			angle -= 360.0;
		designer->changeSelected([angle](Title::Element &e) { e.rotation = angle; }, QStringLiteral("drag"));
	} else if (drag == Resize) {
		// In the item's own (unturned) frame.
		QTransform unturn;
		const QPointF c = startRect.center();
		unturn.translate(c.x(), c.y());
		unturn.rotate(-startRotation);
		unturn.translate(-c.x(), -c.y());
		const QPointF a = unturn.map(pressTitle), b = unturn.map(now);
		const QPointF d = b - a;
		QRectF r = startRect;
		const int h = handle;
		if (h == 0 || h == 6 || h == 7)
			r.setLeft(r.left() + d.x());
		if (h == 2 || h == 3 || h == 4)
			r.setRight(r.right() + d.x());
		if (h == 0 || h == 1 || h == 2)
			r.setTop(r.top() + d.y());
		if (h == 4 || h == 5 || h == 6)
			r.setBottom(r.bottom() + d.y());
		if (shift && (h % 2 == 0) && startRect.height() > 0) {
			// Shift on a corner: keeps the proportions.
			const double ratio = startRect.width() / startRect.height();
			const double w = std::max(r.width(), r.height() * ratio);
			if (h == 0 || h == 6)
				r.setLeft(r.right() - w);
			else
				r.setRight(r.left() + w);
			if (h == 0 || h == 2)
				r.setTop(r.bottom() - w / ratio);
			else
				r.setBottom(r.top() + w / ratio);
		}
		r = r.normalized();
		if (r.width() < 4)
			r.setWidth(4);
		if (r.height() < 4)
			r.setHeight(4);
		designer->changeSelected([r](Title::Element &e) { e.rect = r; }, QStringLiteral("drag"));
	}
}

void TitleCanvas::mouseReleaseEvent(QMouseEvent *event)
{
	if (guideRelease(event->position()))
		return;
	if (drag == Pan)
		setCursor(space ? Qt::OpenHandCursor : toolKind >= 0 ? Qt::CrossCursor : Qt::ArrowCursor);
	if (drag == Draw) {
		// A click (no drag) puts an item of the usual size there.
		const QPointF end = toTitle(event->position());
		const bool dragged = (event->position() - pressWidget).manhattanLength() > 6;
		drag = None;
		update();
		emit drawRequested(toolKind, dragged ? QRectF(pressTitle, end).normalized() : QRectF(pressTitle, QSizeF()));
		return;
	}
	if (drag != None)
		designer->endMerge();
	if (drag == Move && !clickedInGroup.isEmpty() && (event->position() - pressWidget).manhattanLength() <= 3)
		designer->select(clickedInGroup);
	clickedInGroup.clear();
	drag = None;
	handle = -1;
	if (!guides.isEmpty()) {
		guides.clear();
		update();
	}
}

void TitleCanvas::mouseDoubleClickEvent(QMouseEvent *event)
{
	mousePressEvent(event);
	drag = None;
	const Title::Element *e = designer->selected();
	if (e && (e->kind == Title::Element::Text || e->kind == Title::Element::QRCode))
		emit editTextRequested();
}

void TitleCanvas::keyPressEvent(QKeyEvent *event)
{
	// Like Photoshop: Ctrl + R rulers, Ctrl + ; guides.
	if (event->modifiers() & Qt::ControlModifier) {
		if (event->key() == Qt::Key_R) {
			setRulers(!rulersOn);
			emit rulersChanged(rulersOn);
			return;
		}
		if (event->key() == Qt::Key_Semicolon) {
			setGuidesShown(!guidesOn);
			emit guidesShownChanged(guidesOn);
			return;
		}
	}
	const double step = event->modifiers() & Qt::ShiftModifier ? 10.0 : 1.0;
	double dx = 0.0, dy = 0.0;
	switch (event->key()) {
	case Qt::Key_Left:
		dx = -step;
		break;
	case Qt::Key_Right:
		dx = step;
		break;
	case Qt::Key_Up:
		dy = -step;
		break;
	case Qt::Key_Down:
		dy = step;
		break;
	case Qt::Key_Delete:
	case Qt::Key_Backspace:
		designer->deleteSelected();
		return;
	case Qt::Key_Escape:
		stopPreview();
		designer->select({});
		return;
	case Qt::Key_Space:
		if (!event->isAutoRepeat()) {
			space = true;
			setCursor(Qt::OpenHandCursor);
		}
		return;
	default:
		QWidget::keyPressEvent(event);
		return;
	}
	designer->moveSelected(dx, dy, QStringLiteral("keys"));
}

// --- Preview ---------------------------------------------------------------------------------

void TitleCanvas::playPreview(Preview what, const QString &element)
{
	const Title::Document &doc = designer->document();
	plan = std::make_shared<TitleAnim::Plan>(doc);
	sprites = Title::sprites(doc, {}, plan->animated());
	mode = what;
	changeElement = element;
	clock.start();
	timer.start();
	tick();
}

void TitleCanvas::stopPreview()
{
	if (!timer.isActive())
		return;
	timer.stop();
	sprites.clear();
	plan.reset();
	emit previewStopped();
	update();
}

void TitleCanvas::tick()
{
	if (!plan)
		return;
	const double e = clock.elapsed() / 1000.0;
	loopClock = e;
	const double in = plan->inLength(), out = plan->outLength();
	QString name;
	double end = 0.0;
	switch (mode) {
	case PreviewIn:
		phase = e < in ? TitleAnim::Phase::In : TitleAnim::Phase::Still;
		phaseTime = e;
		name = QStringLiteral("in");
		end = in + 1.0;
		break;
	case PreviewOut:
		phase = TitleAnim::Phase::Out;
		phaseTime = std::min(e, out);
		name = QStringLiteral("out");
		end = out + 0.5;
		break;
	case PreviewLoop:
		phase = TitleAnim::Phase::Still;
		phaseTime = e;
		name = QStringLiteral("loop");
		end = 6.0;
		break;
	case PreviewChange: {
		const QString field = changeElement.contains(QLatin1Char('.'))
					      ? changeElement
					      : changeElement + QStringLiteral(".Text");
		phase = TitleAnim::Phase::Still;
		phaseTime = e;
		name = QStringLiteral("change");
		end = plan->changeOutLength(field) + plan->changeInLength(field) + 0.5;
		break;
	}
	case PreviewAll:
		if (e < in) {
			phase = TitleAnim::Phase::In;
			phaseTime = e;
			name = QStringLiteral("in");
		} else if (e < in + HoldSeconds) {
			phase = TitleAnim::Phase::Still;
			phaseTime = e - in;
			name = QStringLiteral("loop");
		} else {
			phase = TitleAnim::Phase::Out;
			phaseTime = std::min(e - in - HoldSeconds, out);
			name = QStringLiteral("out");
		}
		end = in + HoldSeconds + out + 0.5;
		break;
	}
	emit previewTick(name, phaseTime);
	update();
	if (e >= end)
		stopPreview();
}

void TitleCanvas::paintPreview(QPainter &p)
{
	p.save();
	p.setClipRect(view());
	p.setTransform(titleToWidget());
	const QString field = changeElement.contains(QLatin1Char('.')) ? changeElement
								       : changeElement + QStringLiteral(".Text");
	const QSet<QString> changing = mode == PreviewChange ? plan->changeObjects(field) : QSet<QString>();
	for (const Title::Sprite &s : sprites) {
		if (s.object.isEmpty()) {
			p.setOpacity(1.0);
			p.drawImage(s.origin, s.image);
			continue;
		}
		TitleAnim::Pose pose;
		if (changing.contains(s.object))
			pose = plan->changePose(s.object, s.box, field, phaseTime, loopClock, &changeOld);
		else
			pose = plan->pose(s.object, s.box, phase, phaseTime, loopClock);
		if (s.isTicker) {
			// The strip's parts inside the box, where they are now.
			if (pose.opacity <= 0.002)
				continue;
			p.save();
			p.setOpacity(std::min(pose.opacity, 1.0));
			p.setWorldTransform(pose.inherited, true);
			p.translate(pose.dx, pose.dy);
			if (pose.clipping) {
				QPainterPath clip;
				clip.addPolygon(pose.clip);
				p.setClipPath(clip, Qt::IntersectClip);
			}
			for (const Title::TickerSegment &seg : Title::tickerSegments(s, loopClock))
				p.drawImage(QPointF(seg.x, s.origin.y()), s.image,
					    QRectF(seg.from, 0, seg.to - seg.from, s.image.height()));
			p.restore();
			continue;
		}
		if (pose.turning)
			pose.sx *= std::cos(pose.turn); // a cube: shown as its front face turning
		if (pose.opacity <= 0.002 || pose.sx == 0.0 || pose.sy == 0.0)
			continue;
		const int w = s.image.width(), h = s.image.height();
		const int x0 = int(std::clamp(pose.left, 0.0, 1.0) * w), x1 = int(std::clamp(pose.right, 0.0, 1.0) * w);
		const int y0 = int(std::clamp(pose.top, 0.0, 1.0) * h), y1 = int(std::clamp(pose.bottom, 0.0, 1.0) * h);
		if (x1 <= x0 || y1 <= y0)
			continue;
		const QRectF reference = pose.referenceBox.isEmpty() ? s.box : pose.referenceBox;
		const QPointF anchor(reference.left() + pose.ax * reference.width(),
				     reference.top() + pose.ay * reference.height());
		p.save();
		p.setOpacity(std::min(pose.opacity, 1.0));
		p.setWorldTransform(pose.inherited, true);
		p.translate(anchor + QPointF(pose.dx, pose.dy));
		p.rotate(pose.rotate);
		p.scale(pose.sx, pose.sy);
		p.translate(-anchor);
		if (pose.clipping) {
			QPainterPath clip;
			clip.addPolygon(pose.clip);
			p.setClipPath(clip, Qt::IntersectClip);
		}
		p.drawImage(QPointF(s.origin.x() + x0, s.origin.y() + y0), s.image, QRect(x0, y0, x1 - x0, y1 - y0));
		p.restore();
	}
	p.restore();
}
