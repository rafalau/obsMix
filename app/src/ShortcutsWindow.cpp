#include "ShortcutsWindow.hpp"

#include "Engine.hpp"
#include "ShortcutEditor.hpp"
#include "Shortcuts.hpp"
#include "ShortcutsLook.hpp"
#include "Widgets.hpp"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QStackedWidget>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>

using namespace ShortcutsLook;

namespace {

class ShortcutsPanel : public QWidget {
public:
	ShortcutsPanel(Engine *engine, Shortcuts *shortcuts, QWidget *parent) : QWidget(parent), engine(engine), shortcuts(shortcuts)
	{
		setObjectName(QStringLiteral("body"));
		setAttribute(Qt::WA_StyledBackground);
		setStyleSheet(windowStyle());
		auto *root = new QVBoxLayout(this);
		root->setContentsMargins(0, 0, 0, 0);
		root->setSpacing(0);

		auto *header = new QWidget(this);
		header->setObjectName(QStringLiteral("header"));
		header->setAttribute(Qt::WA_StyledBackground);
		auto *hl = new QHBoxLayout(header);
		hl->setContentsMargins(24, 14, 24, 14);
		hl->setSpacing(12);
		auto *titles = new QVBoxLayout;
		titles->setSpacing(2);
		auto *heading = new QLabel(tr("Shortcuts"), header);
		heading->setObjectName(QStringLiteral("title"));
		titles->addWidget(heading);
		count = new QLabel(header);
		count->setObjectName(QStringLiteral("subtitle"));
		titles->addWidget(count);
		hl->addLayout(titles);
		hl->addStretch();
		search = new QLineEdit(header);
		search->setPlaceholderText(tr("Find a shortcut"));
		search->setClearButtonEnabled(true);
		search->setFixedWidth(240);
		hl->addWidget(search);
		auto *add = button(QStringLiteral("+  ") + tr("Add shortcut"), "primary", header);
		hl->addWidget(add);
		root->addWidget(header);

		pages = new QStackedWidget(this);
		auto *listPage = new QWidget(pages);
		listPage->setObjectName(QStringLiteral("body"));
		auto *ll = new QVBoxLayout(listPage);
		ll->setContentsMargins(20, 16, 20, 16);
		tree = new QTreeWidget(listPage);
		tree->setColumnCount(5);
		tree->setHeaderLabels({tr("WHEN I USE"), tr("OBSMIX DOES"), tr("ON"), tr("NOTE"), QString()});
		tree->setRootIsDecorated(false);
		tree->setIndentation(0);
		tree->setSelectionMode(QAbstractItemView::SingleSelection);
		tree->header()->setSectionResizeMode(QHeaderView::Interactive);
		tree->header()->setSectionResizeMode(3, QHeaderView::Stretch);
		tree->header()->setStretchLastSection(false);
		tree->setColumnWidth(0, 270);
		tree->setColumnWidth(1, 170);
		tree->setColumnWidth(2, 190);
		tree->setColumnWidth(4, 150);
		ll->addWidget(tree);
		pages->addWidget(listPage);

		auto *emptyPage = new QWidget(pages);
		emptyPage->setObjectName(QStringLiteral("body"));
		auto *el = new QVBoxLayout(emptyPage);
		el->addStretch();
		auto *pic = new QLabel(emptyPage);
		pic->setPixmap(sourcePixmap({Source::Keyboard, Source::Midi, Source::Deck}, QColor(0x6F, 0x7A, 0x85)));
		pic->setAlignment(Qt::AlignCenter);
		el->addWidget(pic);
		el->addSpacing(14);
		emptyTitle = new QLabel(emptyPage);
		emptyTitle->setObjectName(QStringLiteral("emptyTitle"));
		emptyTitle->setAlignment(Qt::AlignCenter);
		el->addWidget(emptyTitle);
		emptyText = new QLabel(emptyPage);
		emptyText->setObjectName(QStringLiteral("subtitle"));
		emptyText->setAlignment(Qt::AlignCenter);
		el->addWidget(emptyText);
		el->addStretch();
		pages->addWidget(emptyPage);
		root->addWidget(pages, 1);

		auto *footer = new QWidget(this);
		footer->setObjectName(QStringLiteral("footer"));
		footer->setAttribute(Qt::WA_StyledBackground);
		auto *fl = new QHBoxLayout(footer);
		fl->setContentsMargins(24, 12, 24, 12);
		auto *hint = new QLabel(tr("Double-click a shortcut to change it. Shortcuts don't run while you type in a text box."), footer);
		hint->setObjectName(QStringLiteral("hint"));
		fl->addWidget(hint, 1);
		root->addWidget(footer);

		connect(add, &QPushButton::clicked, this, [this] { edit(-1); });
		connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) { edit(rowOf(item)); });
		connect(search, &QLineEdit::textChanged, this, &ShortcutsPanel::refresh);
		// Queued: a row's own Edit / Remove button is still in its click when the list changes.
		connect(shortcuts, &Shortcuts::changed, this, &ShortcutsPanel::refresh, Qt::QueuedConnection);
		refresh();
		QTimer::singleShot(0, tree, [t = tree] { t->setFocus(); });
	}

private:
	static constexpr int RowHeight = 52, RowGap = 8;
	static int rowOf(QTreeWidgetItem *item) { return item ? item->data(0, Qt::UserRole).toInt() : -1; }

	// Column 0: a line for each of its keys (the key cap, its kind), press / release under the kind.
	QWidget *triggerCell(const Shortcut &s)
	{
		auto *w = new QWidget;
		w->setAttribute(Qt::WA_TranslucentBackground);
		auto *l = new QGridLayout(w);
		l->setContentsMargins(10, 6, 6, 6);
		l->setHorizontalSpacing(12);
		l->setVerticalSpacing(RowGap);
		l->setColumnStretch(1, 1);
		int line = 0;
		for (const ShortcutTrigger &t : s.triggers()) {
			const Look look = lookOf(t);
			auto *cap = new QLabel(look.cap, w);
			cap->setObjectName(QStringLiteral("keycap"));
			cap->setMinimumWidth(36);
			cap->setAlignment(Qt::AlignCenter);
			l->addWidget(cap, line, 0);
			auto *texts = new QVBoxLayout;
			texts->setSpacing(0);
			auto *kind = new QLabel(look.kind, w);
			kind->setObjectName(QStringLiteral("rowSource"));
			texts->addWidget(kind);
			auto *when = new QLabel(s.onRelease ? tr("On release") : tr("On press"), w);
			when->setStyleSheet(s.onRelease ? QStringLiteral("color: #F0A050; font-size: 8pt;")
							: QStringLiteral("color: #B9A8FF; font-size: 8pt;"));
			texts->addWidget(when);
			l->addLayout(texts, line++, 1);
		}
		return w;
	}

	QWidget *actionsCell(int row)
	{
		auto *w = new QWidget;
		w->setAttribute(Qt::WA_TranslucentBackground);
		auto *l = new QHBoxLayout(w);
		l->setContentsMargins(4, 6, 10, 6);
		l->setSpacing(6);
		l->addStretch();
		auto *edit = button(tr("Edit"), "rowButton", w);
		auto *remove = button(tr("Remove"), "rowButton", w);
		l->addWidget(edit);
		l->addWidget(remove);
		connect(edit, &QPushButton::clicked, this, [this, row] { this->edit(row); });
		connect(remove, &QPushButton::clicked, this, [this, row] {
			QVector<Shortcut> list = shortcuts->list();
			if (row < 0 || row >= list.size())
				return;
			const Shortcut &s = list[row];
			if (!confirmDestructive(this, tr("Shortcuts"),
						tr("Remove %1 (%2)?").arg(Shortcuts::triggerText(s), s.functionText()), tr("Remove")))
				return;
			list.removeAt(row);
			shortcuts->setList(list);
		});
		return w;
	}

	void refresh()
	{
		const int selected = rowOf(tree->currentItem());
		tree->clear();
		const QVector<Shortcut> &list = shortcuts->list();
		const QStringList words = search->text().toLower().split(QLatin1Char(' '), Qt::SkipEmptyParts);
		int shown = 0;
		for (int i = 0; i < list.size(); i++) {
			const Shortcut &s = list[i];
			// A line for each action, the same in the three columns; the note with the first.
			QStringList functions, inputs, notes;
			for (const ShortcutAction &a : s.actions()) {
				functions << a.function;
				inputs << inputLabel(engine, a.input);
				const bool first = notes.isEmpty();
				notes << (!first || s.description.isEmpty() ? a.value
					  : a.value.isEmpty() ? s.description : a.value + QStringLiteral(" · ") + s.description);
			}
			const QString function = functions.join(QLatin1Char('\n')), in = inputs.join(QLatin1Char('\n')),
				      note = notes.join(QLatin1Char('\n'));
			QString keys = Shortcuts::triggerText(s);
			for (const ShortcutTrigger &t : s.triggers())
				keys += QLatin1Char(' ') + lookOf(t).kind;
			const QString hay = (keys + QLatin1Char(' ') + function +
					     QLatin1Char(' ') + in + QLatin1Char(' ') + note)
						    .toLower();
			if (!std::all_of(words.begin(), words.end(), [&](const QString &w) { return hay.contains(w); }))
				continue;
			auto *item = new QTreeWidgetItem(tree, {QString(), function, in, note, QString()});
			item->setData(0, Qt::UserRole, i);
			const int lines = std::max<int>(1, int(s.triggers().size()));
			const int keysHeight = RowHeight + (lines - 1) * (RowHeight - 12 + RowGap);
			const int actionsHeight = int(functions.size()) * tree->fontMetrics().lineSpacing() + 18;
			item->setSizeHint(0, QSize(0, std::max(keysHeight, actionsHeight)));
			QFont bold = item->font(1);
			bold.setBold(true);
			item->setFont(1, bold);
			item->setForeground(1, QColor(Qt::white));
			item->setForeground(2, QColor(0xC8, 0xC8, 0xC8));
			item->setForeground(3, QColor(0xA3, 0xAB, 0xBA));
			tree->setItemWidget(item, 0, triggerCell(s));
			tree->setItemWidget(item, 4, actionsCell(i));
			if (i == selected)
				tree->setCurrentItem(item);
			shown++;
		}
		count->setText(list.isEmpty() ? tr("None in this preset yet")
					      : list.size() == 1 ? tr("1 in this preset") : tr("%1 in this preset").arg(list.size()));
		if (list.isEmpty()) {
			emptyTitle->setText(tr("No shortcuts yet"));
			emptyText->setText(tr("Click + Add shortcut, then press a key, a MIDI button or a Stream Deck key."));
		} else {
			emptyTitle->setText(tr("Nothing found"));
			emptyText->setText(tr("No shortcut has \"%1\".").arg(search->text()));
		}
		pages->setCurrentIndex(shown ? 0 : 1);
	}

	void edit(int row)
	{
		QVector<Shortcut> list = shortcuts->list();
		if (row >= list.size())
			return;
		Shortcut s = row >= 0 ? list[row] : Shortcut();
		// On the window, not on this page: the Settings pages' button sizes would reach the editor (its trigger box
		// shrank to a line and the quick functions ran off the side).
		if (!editShortcut(engine, shortcuts, s, row < 0, window()))
			return;
		// One key, one shortcut for its press and one for its release: it is taken from the other, which goes when
		// it has no key left.
		const QVector<ShortcutTrigger> mine = s.triggers();
		for (int i = 0; i < list.size(); i++) {
			if (i == row || list[i].onRelease != s.onRelease)
				continue;
			QVector<ShortcutTrigger> left;
			QStringList taken;
			for (const ShortcutTrigger &t : list[i].triggers()) {
				if (std::any_of(mine.begin(), mine.end(), [&t](const ShortcutTrigger &m) { return m.sameAs(t); }))
					taken << Shortcuts::keyText(t);
				else
					left.push_back(t);
			}
			if (taken.isEmpty())
				continue;
			if (!confirmDestructive(this, tr("Shortcuts"),
						tr("%1 is already %2. Replace it?").arg(taken.join(QStringLiteral(" / ")), list[i].functionText()), tr("Replace")))
				return;
			if (!left.isEmpty()) {
				list[i].setTriggers(left);
				continue;
			}
			list.removeAt(i);
			if (row > i)
				row--;
			i--;
		}
		if (row >= 0)
			list[row] = s;
		else
			list.push_back(s);
		shortcuts->setList(list);
	}

	Engine *engine;
	Shortcuts *shortcuts;
	QLabel *count = nullptr;
	QLineEdit *search = nullptr;
	QStackedWidget *pages = nullptr;
	QTreeWidget *tree = nullptr;
	QLabel *emptyTitle = nullptr, *emptyText = nullptr;
};

} // namespace

QWidget *createShortcutsPanel(Engine *engine, Shortcuts *shortcuts, QWidget *parent)
{
	return new ShortcutsPanel(engine, shortcuts, parent);
}
