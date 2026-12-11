#include "Canvas.hpp"

#include "Connection.hpp"
#include "Icons.hpp"
#include "PageDialog.hpp"

#include <QGuiApplication>
#include <QHBoxLayout>
#include <QListWidget>
#include <QScreen>
#include <QJsonObject>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>

static int snap(int v)
{
	return (v + Canvas::GridStep / 2) / Canvas::GridStep * Canvas::GridStep;
}

Canvas::Canvas(Connection *connection_, QWidget *parent) : QWidget(parent), connection(connection_)
{
	setMinimumSize(800, 500);
}

void Canvas::setEditing(bool on)
{
	editMode = on;
	for (const auto &w : widgets)
		if (w)
			w->setEditing(on);
	if (!on)
		selected = nullptr;
	update();
}

ControlWidget *Canvas::adopt(ControlWidget *w)
{
	widgets.emplace_back(w);
	connect(w, &ControlWidget::changed, this, &Canvas::changed);
	connect(w, &ControlWidget::propertiesRequested, this, &Canvas::showProperties);
	connect(w, &ControlWidget::duplicateRequested, this, &Canvas::duplicate);
	connect(w, &ControlWidget::removeRequested, this, &Canvas::remove);
	connect(w, &ControlWidget::moveRequested, this, [this](ControlWidget *target, const QPoint &globalStart, bool resize) {
		select(target);
		target->raise();
		dragging = target;
		resizing = resize;
		dragStart = globalStart;
		startRect = target->geometry();
	});
	connect(w, &ControlWidget::dragMoved, this, [this](const QPoint &globalPos) {
		if (!dragging)
			return;
		const QPoint d = globalPos - dragStart;
		if (resizing)
			dragging->resize(std::max(80, snap(startRect.width() + d.x())), std::max(60, snap(startRect.height() + d.y())));
		else
			dragging->move(std::max(0, snap(startRect.x() + d.x())), std::max(0, snap(startRect.y() + d.y())));
	});
	connect(w, &ControlWidget::dragEnded, this, [this] {
		if (!dragging)
			return;
		const bool moved = dragging->geometry() != startRect;
		dragging = nullptr;
		fitSize();
		if (moved)
			emit changed();
	});
	connect(w, &ControlWidget::menuRequested, this, [this](ControlWidget *target, const QPoint &pos) {
		select(target);
		QMenu menu(this);
		menu.addAction(tr("Properties..."), this, [this, target] { showProperties(target); });
		menu.addAction(tr("Duplicate"), this, [this, target] { duplicate(target); });
		menu.addSeparator();
		menu.addAction(tr("Delete"), this, [this, target] { remove(target); });
		menu.exec(pos);
	});
	w->setEditing(editMode);
	w->show();
	return w;
}

QPoint Canvas::freeSpot(const QSize &size) const
{
	// The first place on the grid (left to right, top to bottom) where it overlaps nothing.
	for (int y = GridStep; y < 4000; y += GridStep * 2)
		for (int x = GridStep; x + size.width() < std::max(width(), 800); x += GridStep * 2) {
			const QRect r(QPoint(x, y), size);
			bool free = true;
			for (const auto &w : widgets)
				if (w && w->geometry().adjusted(-GridStep, -GridStep, GridStep, GridStep).intersects(r)) {
					free = false;
					break;
				}
			if (free)
				return r.topLeft();
		}
	return {GridStep, GridStep};
}

ControlWidget *Canvas::add(ControlWidget::Kind kind, const QPoint &at)
{
	ControlWidget *w = ControlWidget::create(kind, connection, this);
	const QSize size = w->defaultSize();
	w->setGeometry(QRect(at.x() >= 0 ? QPoint(snap(at.x()), snap(at.y())) : freeSpot(size), size));
	adopt(w);
	select(w);
	fitSize();
	emit changed();
	return w;
}

void Canvas::clear()
{
	for (const auto &w : widgets)
		delete w.data();
	widgets.clear();
	selected = nullptr;
	fitSize();
}

QJsonArray Canvas::save() const
{
	QJsonArray a;
	for (const auto &w : widgets)
		if (w)
			a.append(w->save());
	return a;
}

void Canvas::load(const QJsonArray &list)
{
	clear();
	for (const QJsonValue &v : list) {
		ControlWidget::Kind kind;
		if (!ControlWidget::kindFromId(v[QStringLiteral("type")].toString(), &kind))
			continue;
		ControlWidget *w = ControlWidget::create(kind, connection, this);
		w->load(v.toObject());
		adopt(w);
	}
	fitSize();
}

void Canvas::select(ControlWidget *w)
{
	if (selected == w)
		return;
	if (selected)
		selected->setSelected(false);
	selected = w;
	if (w)
		w->setSelected(true);
}

namespace {
// The Properties window: the obsMix look; the left menu only when there is more than one page.
class PropertiesDialog : public PageDialog {
public:
	using PageDialog::PageDialog;
	int exec() override
	{
		menu->setVisible(menu->count() > 1);
		return PageDialog::exec();
	}
};
} // namespace

void Canvas::showProperties(ControlWidget *w)
{
	if (!w)
		return;
	PropertiesDialog dialog(window());
	dialog.setWindowTitle(tr("%1 Properties").arg(ControlWidget::kindName(w->kind())));
	auto *page = new FormPage;
	ApplyList apply;
	ControlWidget::PageList more;
	w->buildProperties(page, apply, more);
	auto scrolled = [&dialog](QWidget *content) {
		auto *scroll = new QScrollArea(&dialog);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff); // the page fits the width, never scrolls sideways
		scroll->setWidget(content);
		return scroll;
	};
	dialog.addPage(more.isEmpty() ? ControlWidget::kindName(w->kind()) : tr("General"), scrolled(page));
	for (const auto &p : more)
		dialog.addPage(p.first, scrolled(p.second));
	dialog.footerLayout()->addStretch(1);
	QPushButton *ok = dialog.addFooterButton(tr("OK"));
	QPushButton *cancel = dialog.addFooterButton(tr("Cancel"));
	ok->setDefault(true);
	connect(ok, &QPushButton::clicked, &dialog, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
	// Roomy, but always inside the screen.
	const QRect area = (window()->screen() ? window()->screen() : QGuiApplication::primaryScreen())->availableGeometry();
	dialog.resize(QSize(1040, 760).boundedTo(area.size() * 0.92));
	QPointer<ControlWidget> guard(w);
	if (dialog.exec() == QDialog::Accepted && guard)
		for (const auto &f : apply)
			f();
}

void Canvas::duplicate(ControlWidget *w)
{
	if (!w)
		return;
	QJsonObject o = w->save();
	o.remove(QStringLiteral("id")); // a copy is a widget of its own (its own Stream Deck keys)
	o[QStringLiteral("x")] = w->x() + GridStep * 2;
	o[QStringLiteral("y")] = w->y() + GridStep * 2;
	ControlWidget *copy = ControlWidget::create(w->kind(), connection, this);
	copy->load(o);
	adopt(copy);
	select(copy);
	fitSize();
	emit changed();
}

void Canvas::remove(ControlWidget *w)
{
	if (!w)
		return;
	for (auto it = widgets.begin(); it != widgets.end(); ++it)
		if (*it == w) {
			widgets.erase(it);
			break;
		}
	if (selected == w)
		selected = nullptr;
	w->deleteLater();
	emit changed();
}

void Canvas::mousePressEvent(QMouseEvent *event)
{
	// A click on the empty page lets go of the chosen widget.
	if (editMode && event->button() == Qt::LeftButton)
		select(nullptr);
	QWidget::mousePressEvent(event);
}

// The page grows with its widgets (the scroll area shows the rest).
void Canvas::fitSize()
{
	QRect all(0, 0, 800, 500);
	for (const auto &w : widgets)
		if (w)
			all |= w->geometry();
	setMinimumSize(all.right() + GridStep * 4, all.bottom() + GridStep * 4);
	update();
}

void Canvas::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.fillRect(rect(), QColor(0x23, 0x26, 0x2E));
	bool empty = true;
	for (const auto &w : widgets)
		empty = empty && !w;
	if (empty) {
		p.setPen(QColor(0x7A, 0x82, 0x92));
		p.drawText(rect().adjusted(0, 0, 0, -rect().height() / 3), Qt::AlignCenter,
			   tr("An empty page.\n\nAdd Widget puts a button, a title text, a score, a timer, a list,\n"
			      "a volume or a T-Bar here; Edit moves them around."));
	}
	if (!editMode)
		return;
	p.setPen(QColor(0x3A, 0x40, 0x50));
	for (int y = GridStep * 2; y < height(); y += GridStep * 2)
		for (int x = GridStep * 2; x < width(); x += GridStep * 2)
			p.drawPoint(x, y);
}

QJsonArray Canvas::deckWidgets() const
{
	QJsonArray list;
	for (const auto &w : widgets) {
		if (!w)
			continue;
		const QVector<ControlWidget::DeckAction> actions = w->deckActions();
		if (actions.isEmpty())
			continue;
		QJsonArray a;
		for (const auto &x : actions)
			a.append(QJsonObject{{QStringLiteral("id"), x.id}, {QStringLiteral("name"), x.name}});
		static const char *Tally[] = {"idle", "preview", "program"};
		list.append(QJsonObject{{QStringLiteral("id"), w->id()},
					{QStringLiteral("name"), w->caption()},
					{QStringLiteral("kind"), ControlWidget::kindName(w->kind())},
					{QStringLiteral("tally"), QLatin1String(Tally[std::clamp(w->tallyState(), 0, 2)])},
					{QStringLiteral("actions"), a}});
	}
	return list;
}

void Canvas::deckKeyPressed(const QString &key, const QString &label)
{
	if (const ControlWidget::DeckFinder &find = ControlWidget::deckFinder()) {
		const ControlWidget::DeckFinder taken = find; // the finder clears itself
		taken(key, label);
		return;
	}
	for (const auto &w : widgets)
		if (w && w->deckKey() == key) {
			deckPress(w->id(), QString());
			return;
		}
}

QJsonObject Canvas::deckKeys() const
{
	QJsonObject keys;
	for (const auto &w : widgets)
		if (w && !w->deckKey().isEmpty())
			keys.insert(w->deckKey(), w->id());
	return keys;
}

bool Canvas::deckPress(const QString &id, const QString &action)
{
	for (const auto &w : widgets)
		if (w && w->id() == id) {
			const QVector<ControlWidget::DeckAction> actions = w->deckActions();
			QString chosen = action;
			if (chosen.isEmpty() && !actions.isEmpty())
				chosen = actions.first().id;
			w->deckPress(chosen);
			return true;
		}
	return false;
}
