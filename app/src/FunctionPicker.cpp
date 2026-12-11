#include "FunctionPicker.hpp"

#include "ApiFunctions.hpp"
#include "ShortcutHost.hpp"

#include <QApplication>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeyEvent>
#include <QLineEdit>
#include <QScreen>
#include <QSignalBlocker>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>

FunctionPicker::FunctionPicker(const QString &current, QWidget *parent) : QWidget(parent)
{
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(4);
	search = new QLineEdit(this);
	search->setPlaceholderText(tr("Type to search: master, bus, overlay, volume, cut..."));
	search->setClearButtonEnabled(true);
	l->addWidget(search);
	setFocusProxy(search);
	tree = new QTreeWidget(this);
	tree->setColumnCount(2);
	tree->setHeaderLabels({tr("Function"), tr("What it does")});
	tree->setRootIsDecorated(false);
	tree->setIndentation(8);
	tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
	tree->header()->setStretchLastSection(true);
	tree->setMinimumHeight(260);
	l->addWidget(tree, 1);

	QTreeWidgetItem *currentItem = nullptr;
	const ShortcutHost *host = ShortcutHost::current();
	const QList<QPair<QString, QStringList>> groups = host ? host->functionGroups() : QList<QPair<QString, QStringList>>();
	for (const auto &[group, names] : groups) {
		auto *heading = new QTreeWidgetItem(tree, {group});
		heading->setFlags(Qt::ItemIsEnabled);
		QFont bold = heading->font(0);
		bold.setBold(true);
		heading->setFont(0, bold);
		heading->setForeground(0, QColor(0x9A, 0xA5, 0xB1));
		for (const QString &name : names) {
			const ApiFunctions::Usage u = host->usage(name);
			auto *item = new QTreeWidgetItem(heading, {name, u.text});
			item->setData(0, Qt::UserRole, name);
			item->setData(1, Qt::UserRole, QStringLiteral("%1 %2 %3 %4").arg(name, group, u.text, u.value).toLower());
			if (name.compare(current, Qt::CaseInsensitive) == 0)
				currentItem = item;
		}
		heading->setExpanded(true);
	}
	connect(search, &QLineEdit::textChanged, this, &FunctionPicker::filter);
	connect(tree, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) { select(item); });
	connect(tree, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
		if (!item->data(0, Qt::UserRole).toString().isEmpty())
			emit picked(chosen);
	});
	search->installEventFilter(this);
	tree->installEventFilter(this);
	// Enter in the search box takes the function marked, or the first one shown.
	connect(search, &QLineEdit::returnPressed, this, [this] {
		QTreeWidgetItem *marked = tree->currentItem();
		if (marked && marked->parent() && !marked->isHidden()) {
			emit picked(chosen);
			return;
		}
		for (int g = 0; g < tree->topLevelItemCount(); g++)
			for (int i = 0; i < tree->topLevelItem(g)->childCount(); i++)
				if (QTreeWidgetItem *it = tree->topLevelItem(g)->child(i); !it->isHidden()) {
					tree->setCurrentItem(it);
					emit picked(chosen);
					return;
				}
	});
	// Selected once the list is on screen: selecting in a tree not shown yet crashes Qt 6.8's
	// accessibility on Linux (AT-SPI, QAccessibleTableCell::rect on a cell of no view; seen 2026-12-04).
	if (currentItem)
		QTimer::singleShot(0, tree, [tree = tree, currentItem] {
			const QSignalBlocker quiet(tree); // the function chosen is already `chosen`
			tree->setCurrentItem(currentItem);
			tree->scrollToItem(currentItem, QAbstractItemView::PositionAtCenter);
		});
	chosen = currentItem ? currentItem->data(0, Qt::UserRole).toString() : QString();
}

bool FunctionPicker::eventFilter(QObject *watched, QEvent *event)
{
	if (event->type() == QEvent::KeyPress) {
		const int key = static_cast<QKeyEvent *>(event)->key();
		// Down / Up from the search box walk the list.
		if (watched == search && (key == Qt::Key_Down || key == Qt::Key_Up || key == Qt::Key_PageDown || key == Qt::Key_PageUp)) {
			QApplication::sendEvent(tree, event);
			return true;
		}
		if (watched == tree && (key == Qt::Key_Return || key == Qt::Key_Enter) && tree->currentItem() && tree->currentItem()->parent()) {
			emit picked(chosen);
			return true;
		}
	}
	return QWidget::eventFilter(watched, event);
}

void FunctionPicker::filter(const QString &text)
{
	const QStringList words = text.toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
	QTreeWidgetItem *first = nullptr;
	bool currentShown = false;
	for (int g = 0; g < tree->topLevelItemCount(); g++) {
		QTreeWidgetItem *heading = tree->topLevelItem(g);
		bool any = false;
		for (int i = 0; i < heading->childCount(); i++) {
			QTreeWidgetItem *item = heading->child(i);
			const QString hay = item->data(1, Qt::UserRole).toString();
			bool match = true;
			for (const QString &w : words)
				match = match && hay.contains(w);
			item->setHidden(!match);
			if (match) {
				any = true;
				if (!first)
					first = item;
				if (item == tree->currentItem())
					currentShown = true;
			}
		}
		heading->setHidden(!any);
	}
	if (!currentShown && first)
		tree->setCurrentItem(first); // the best match is chosen as one types
}

void FunctionPicker::select(QTreeWidgetItem *item)
{
	const QString name = item ? item->data(0, Qt::UserRole).toString() : QString();
	if (name.isEmpty() || name == chosen)
		return;
	chosen = name;
	emit changed(chosen);
}

void FunctionPicker::setFunction(const QString &name)
{
	search->clear();
	for (int g = 0; g < tree->topLevelItemCount(); g++)
		for (int i = 0; i < tree->topLevelItem(g)->childCount(); i++)
			if (QTreeWidgetItem *it = tree->topLevelItem(g)->child(i); it->data(0, Qt::UserRole).toString() == name) {
				tree->setCurrentItem(it);
				tree->scrollToItem(it, QAbstractItemView::PositionAtCenter);
				return;
			}
}

FunctionSelect::FunctionSelect(const QString &current, QWidget *parent) : SelectBox(parent)
{
	setPlaceholderText(tr("Choose a function"));
	setFunction(current);
}

void FunctionSelect::setFunction(const QString &name)
{
	const bool other = name != chosen;
	chosen = name;
	clear();
	if (!name.isEmpty())
		addItem(name);
	setCurrentIndex(name.isEmpty() ? -1 : 0);
	if (other)
		emit changed(chosen);
}

void FunctionSelect::showPopup()
{
	auto *popup = new QFrame(this, Qt::Popup);
	popup->setObjectName(QStringLiteral("functionPopup"));
	popup->setAttribute(Qt::WA_DeleteOnClose);
	popup->setAttribute(Qt::WA_StyledBackground);
	popup->setStyleSheet(QStringLiteral("QFrame#functionPopup { background: #23262E; border: 1px solid #8B6CFF; }"));
	auto *l = new QVBoxLayout(popup);
	l->setContentsMargins(8, 8, 8, 8);
	auto *picker = new FunctionPicker(chosen, popup);
	l->addWidget(picker);
	connect(picker, &FunctionPicker::picked, this, [this, popup](const QString &name) {
		popup->close();
		setFunction(name);
	});
	// Under the select, or over it when there is no room; inside the screen.
	const QRect area = screen()->availableGeometry();
	const QSize size(std::min(std::max(width(), 640), area.width()), std::min(440, area.height()));
	QPoint at = mapToGlobal(QPoint(0, height() + 2));
	if (at.y() + size.height() > area.bottom())
		at.setY(std::max(area.top(), mapToGlobal(QPoint(0, -2)).y() - size.height()));
	at.setX(std::clamp(at.x(), area.left(), std::max(area.left(), area.right() - size.width())));
	popup->setGeometry(QRect(at, size));
	popup->show();
	picker->setFocus();
}

void SelectBox::wheelEvent(QWheelEvent *e)
{
	e->ignore();
}

ValueEdit::ValueEdit(const QString &value, QWidget *parent) : QWidget(parent)
{
	auto *l = new QHBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 0);
	text = new QLineEdit(value, this);
	scripts = new QComboBox(this);
	const QStringList names = ShortcutHost::current() ? ShortcutHost::current()->scriptNames() : QStringList();
	for (const QString &name : names)
		scripts->addItem(name, name);
	if (names.isEmpty())
		scripts->setPlaceholderText(tr("No scripts yet (Settings > Scripting)"));
	else
		scripts->setPlaceholderText(tr("Choose a script"));
	scripts->setCurrentIndex(scripts->findData(value.trimmed(), Qt::UserRole, Qt::MatchFixedString)); // any case, as ScriptStart
	scripts->hide();
	l->addWidget(text);
	l->addWidget(scripts);
	setFocusProxy(text);
}

void ValueEdit::setUsage(const ApiFunctions::Usage &usage)
{
	text->setPlaceholderText(usage.value);
	// A script renamed or removed since: still shown, so the operator sees what is missing.
	if (usage.script && !script && scripts->currentIndex() < 0 && !started && !text->text().trimmed().isEmpty()) {
		const QString name = text->text().trimmed();
		scripts->addItem(tr("%1 (not found)").arg(name), name);
		scripts->setCurrentIndex(scripts->count() - 1);
	}
	started = true;
	script = usage.script;
	text->setVisible(!script);
	scripts->setVisible(script);
	setFocusProxy(script ? static_cast<QWidget *>(scripts) : text);
}

QString ValueEdit::value() const
{
	return script ? scripts->currentData().toString() : text->text().trimmed();
}
