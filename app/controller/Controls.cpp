#include "Controls.hpp"

#include "Connection.hpp"
#include "Icons.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QEvent>
#include <QFocusEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>

// ---- Pickers

namespace Pickers {

static constexpr int KeyRole = Qt::UserRole;
static constexpr int TitleRole = Qt::UserRole + 1;

namespace {
struct SelectAllOnFocus : QObject {
	using QObject::QObject;
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		// The box gets the focus (its text field is its focus proxy), by a click or Tab: select after the click has
		// placed the cursor.
		auto *box = qobject_cast<QComboBox *>(watched);
		if (box && box->lineEdit() && event->type() == QEvent::FocusIn) {
			const Qt::FocusReason why = static_cast<QFocusEvent *>(event)->reason();
			if (why == Qt::MouseFocusReason || why == Qt::TabFocusReason || why == Qt::BacktabFocusReason)
				QTimer::singleShot(0, box->lineEdit(), &QLineEdit::selectAll);
		}
		return false;
	}
};
} // namespace

// Typing in the box filters its list: every item with those letters anywhere (not only at the start), case
// ignored. `role` is what is matched (items without it, like group titles, never show).
static void typeToFilter(QComboBox *box, int role)
{
	auto *completer = new QCompleter(box->model(), box);
	completer->setCompletionRole(role);
	completer->setFilterMode(Qt::MatchContains);
	completer->setCaseSensitivity(Qt::CaseInsensitive);
	completer->setCompletionMode(QCompleter::PopupCompletion);
	completer->setMaxVisibleItems(16);
	box->setCompleter(completer);
	// Clicking in the box selects what is there: typing replaces it (not "(none)lei").
	box->installEventFilter(new SelectAllOnFocus(box));
}

// Fills the inputs box; kept in step with obsMix while it is open (an input added, removed or renamed
// shows at once), the chosen one kept. The Hidden Inputs come after the others (H1, H2...), then by number.
static void fillInputs(Connection *c, QComboBox *box, const InputRef &current, bool titlesOnly, bool allowNone)
{
	const QSignalBlocker block(box);
	box->clear();
	if (allowNone)
		box->addItem(QObject::tr("(none)"));
	bool found = false;
	int shown = 0;
	for (const bool hiddenOnes : {false, true})
		for (const ControllerInput &in : c->state().inputs) {
			if (in.hidden != hiddenOnes)
				continue;
			if (titlesOnly && !in.type.contains(QLatin1String("Title"), Qt::CaseInsensitive) && in.texts.isEmpty())
				continue;
			if (!in.hidden)
				shown++;
			box->addItem(in.label(), in.key);
			box->setItemData(box->count() - 1, in.title, TitleRole);
			if (!current.isEmpty() && (in.key == current.key || (!found && current.key.isEmpty() && in.title == current.title))) {
				box->setCurrentIndex(box->count() - 1);
				found = true;
			}
		}
	// By number: whatever input is there (a switcher's buttons 1-8 keep working when the inputs change).
	if (!titlesOnly) {
		const ControllerState &s = c->state();
		for (int n = 1; n <= std::max(8, shown); n++) {
			const QString key = QStringLiteral("#%1").arg(n);
			const ControllerInput *in = s.find(key);
			box->addItem(QObject::tr("Number %1  (now: %2)").arg(n).arg(in ? in->title : QObject::tr("none")), key);
			box->setItemData(box->count() - 1, QString(), TitleRole);
			if (current.key == key) {
				box->setCurrentIndex(box->count() - 1);
				found = true;
			}
		}
	}
	if (!current.isEmpty() && !found) {
		// Not in obsMix now (closed, another project): kept, so nothing is lost.
		box->addItem(QObject::tr("%1  (not in obsMix now)").arg(current.title.isEmpty() ? current.key : current.title), current.key);
		box->setItemData(box->count() - 1, current.title, TitleRole);
		box->setCurrentIndex(box->count() - 1);
	}
}

QComboBox *input(Connection *c, const InputRef &current, bool titlesOnly, bool allowNone, QWidget *parent)
{
	auto *box = new QComboBox(parent);
	box->setMinimumWidth(260);
	// Type part of a name to find it; what is typed never becomes an input of its own: leaving the box shows the
	// chosen one again.
	box->setEditable(true);
	box->setInsertPolicy(QComboBox::NoInsert);
	typeToFilter(box, Qt::DisplayRole);
	QObject::connect(box->lineEdit(), &QLineEdit::editingFinished, box, [box] {
		if (box->currentIndex() >= 0 && box->currentText() != box->itemText(box->currentIndex()))
			box->setEditText(box->itemText(box->currentIndex()));
	});
	fillInputs(c, box, current, titlesOnly, allowNone);
	auto shown = std::make_shared<QStringList>();
	for (int i = 0; i < box->count(); i++)
		*shown << box->itemText(i);
	QObject::connect(c, &Connection::stateChanged, box, [c, box, titlesOnly, allowNone, shown] {
		const InputRef keep = pickedInput(box);
		QComboBox probe;
		fillInputs(c, &probe, keep, titlesOnly, allowNone);
		QStringList now;
		for (int i = 0; i < probe.count(); i++)
			now << probe.itemText(i);
		if (now == *shown)
			return; // nothing changed: leave the box alone (it may be open)
		*shown = now;
		fillInputs(c, box, keep, titlesOnly, allowNone);
		// Only a different input refills its fields (a rename keeps the field chosen).
		if (pickedInput(box).key != keep.key)
			emit box->currentIndexChanged(box->currentIndex());
	});
	return box;
}

InputRef pickedInput(const QComboBox *box)
{
	if (!box || box->currentIndex() < 0)
		return {};
	return {box->currentData(KeyRole).toString(), box->currentData(TitleRole).toString()};
}

QComboBox *field(Connection *c, QComboBox *inputBox, const QString &current, QWidget *parent)
{
	auto *box = new QComboBox(parent);
	box->setEditable(true);
	box->setMinimumWidth(260);
	auto fill = [c, box, inputBox](const QString &keep) {
		box->clear();
		if (const ControllerInput *in = pickedInput(inputBox).resolve(c))
			for (const auto &[name, value] : in->texts)
				box->addItem(name);
		box->setCurrentText(!keep.isEmpty() ? keep : box->count() ? box->itemText(0) : QString());
	};
	fill(current);
	QObject::connect(inputBox, &QComboBox::currentIndexChanged, box, [fill] { fill(QString()); });
	return box;
}

QString pickedField(const QComboBox *box)
{
	return box ? box->currentText().trimmed() : QString();
}

QComboBox *function(Connection *c, const QString &current, QWidget *parent)
{
	auto *box = new QComboBox(parent);
	box->setEditable(true);
	box->setMaxVisibleItems(24);
	box->setMinimumWidth(220);
	auto *model = qobject_cast<QStandardItemModel *>(box->model());
	QString group;
	for (const ApiFunction &f : c->functions()) {
		if (f.group != group) {
			group = f.group;
			box->addItem(group);
			if (model) {
				QStandardItem *item = model->item(box->count() - 1);
				item->setFlags(Qt::NoItemFlags);
				QFont font = item->font();
				font.setBold(true);
				item->setFont(font);
			}
		}
		box->addItem(QStringLiteral("    ") + f.name, f.name);
	}
	typeToFilter(box, Qt::UserRole); // the function's own name: group titles have none
	box->setCurrentIndex(-1);
	const int at = box->findData(current, Qt::UserRole, Qt::MatchFixedString);
	if (at >= 0)
		box->setCurrentIndex(at);
	else
		box->setEditText(current);
	return box;
}

QString pickedFunction(const QComboBox *box)
{
	if (!box)
		return {};
	const QString data = box->currentData().toString();
	if (!data.isEmpty() && box->currentText().trimmed() == box->itemText(box->currentIndex()).trimmed())
		return data;
	return box->currentText().trimmed();
}

} // namespace Pickers

QLabel *pageIntro(const QString &text, QWidget *parent)
{
	auto *label = new QLabel(text, parent);
	label->setWordWrap(true);
	label->setStyleSheet(QStringLiteral("color: #A3ABBA; padding-bottom: 6px;"));
	return label;
}

// ---- Actions

QJsonObject ControllerAction::save() const
{
	QJsonObject o{{QStringLiteral("function"), function}};
	if (!input.isEmpty())
		o[QStringLiteral("input")] = input.save();
	if (!value.isEmpty())
		o[QStringLiteral("value")] = value;
	if (!field.isEmpty())
		o[QStringLiteral("field")] = field;
	if (delayMs > 0)
		o[QStringLiteral("delay")] = delayMs;
	return o;
}

ControllerAction ControllerAction::load(const QJsonValue &v)
{
	ControllerAction a;
	a.function = v[QStringLiteral("function")].toString();
	a.input = InputRef::load(v[QStringLiteral("input")]);
	a.value = v[QStringLiteral("value")].toString();
	a.field = v[QStringLiteral("field")].toString();
	a.delayMs = v[QStringLiteral("delay")].toInt();
	return a;
}

namespace Actions {

void run(Connection *c, const QVector<ControllerAction> &actions)
{
	// In order: each one after its wait (counted from the previous one).
	int at = 0;
	QPointer<Connection> guard(c);
	for (const ControllerAction &a : actions) {
		at += std::max(0, a.delayMs);
		auto send = [guard, a] {
			if (!guard)
				return;
			QMap<QString, QString> p;
			if (!a.input.isEmpty())
				p.insert(QStringLiteral("Input"), a.input.apiValue(guard));
			p.insert(QStringLiteral("Value"), a.value);
			p.insert(QStringLiteral("SelectedName"), a.field);
			guard->send(a.function, p);
		};
		if (at == 0)
			send();
		else
			QTimer::singleShot(at, c, send);
	}
}

QJsonArray save(const QVector<ControllerAction> &actions)
{
	QJsonArray a;
	for (const ControllerAction &x : actions)
		if (!x.function.isEmpty())
			a.append(x.save());
	return a;
}

QVector<ControllerAction> load(const QJsonValue &v)
{
	QVector<ControllerAction> list;
	for (const QJsonValue &x : v.toArray())
		list.append(ControllerAction::load(x));
	return list;
}

namespace {

struct Row {
	QWidget *widget;
	QLabel *number;
	QComboBox *function, *input, *field;
	QLineEdit *value;
	QSpinBox *delay;
};

// A small grey caption over a field, and the field under it.
QWidget *captioned(const QString &caption, QWidget *field, QWidget *parent)
{
	auto *box = new QWidget(parent);
	// Only the box itself: a style sheet without a selector would reach the field's drop-down list too
	// (it turned white and unreadable).
	box->setObjectName(QStringLiteral("captioned"));
	box->setStyleSheet(QStringLiteral("QWidget#captioned { background: transparent; }"));
	auto *v = new QVBoxLayout(box);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(4);
	auto *label = new QLabel(caption, box);
	label->setStyleSheet(QStringLiteral("color: #A3ABBA; font-size: 9pt; font-weight: 600;"));
	v->addWidget(label);
	v->addWidget(field);
	return box;
}

} // namespace

QWidget *editor(Connection *c, const QVector<ControllerAction> &actions, std::function<QVector<ControllerAction>()> *read, QWidget *parent)
{
	auto *box = new QWidget(parent);
	auto *v = new QVBoxLayout(box);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(10);
	auto rows = std::make_shared<std::vector<Row>>();
	auto *list = new QVBoxLayout;
	list->setSpacing(10);
	v->addLayout(list);
	auto renumber = [rows] {
		for (size_t i = 0; i < rows->size(); i++)
			(*rows)[i].number->setText(QString::number(i + 1));
	};

	// One card per action: number, function and delete on top; Input / Field and Value / Wait in two
	// columns, each with its caption above; what the function does underneath.
	auto addRow = [c, box, list, rows, renumber](const ControllerAction &a) {
		Row r;
		r.widget = new QFrame(box);
		r.widget->setObjectName(QStringLiteral("actionRow"));
		r.widget->setStyleSheet(QStringLiteral("QFrame#actionRow { background: #2C3039; border-radius: 8px; }"
						       "QFrame#actionRow QLabel { background: transparent; }"));
		auto *g = new QVBoxLayout(r.widget);
		g->setContentsMargins(14, 12, 14, 12);
		g->setSpacing(10);

		auto *top = new QHBoxLayout;
		top->setSpacing(10);
		r.number = new QLabel(r.widget);
		r.number->setFixedSize(26, 26);
		r.number->setAlignment(Qt::AlignCenter);
		r.number->setStyleSheet(QStringLiteral("QLabel { background: #8B6CFF; color: #FFFFFF; border-radius: 13px; font-weight: 700; }"));
		r.function = Pickers::function(c, a.function, r.widget);
		r.function->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		r.function->setMinimumWidth(120);
		auto *remove = new QPushButton(r.widget);
		remove->setIcon(Icons::icon(Icons::Glyph::Trash));
		remove->setFixedSize(40, 40);
		remove->setStyleSheet(QStringLiteral("QPushButton { min-width: 0; padding: 0; }"
						     "QPushButton:hover { background: #D93030; }"));
		top->addWidget(r.number, 0, Qt::AlignBottom | Qt::AlignHCenter);
		top->addWidget(captioned(QObject::tr("Function"), r.function, r.widget), 1);
		top->addWidget(remove, 0, Qt::AlignBottom);
		g->addLayout(top);

		r.input = Pickers::input(c, a.input, false, true, r.widget);
		r.field = Pickers::field(c, r.input, a.field, r.widget);
		r.value = new QLineEdit(a.value, r.widget);
		r.delay = new QSpinBox(r.widget);
		r.delay->setRange(0, 600000);
		r.delay->setSingleStep(100);
		r.delay->setSuffix(QObject::tr(" ms"));
		r.delay->setValue(a.delayMs);
		for (QWidget *f : {static_cast<QWidget *>(r.input), static_cast<QWidget *>(r.field), static_cast<QWidget *>(r.value),
				   static_cast<QWidget *>(r.delay)}) {
			f->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
			f->setMinimumWidth(100);
		}
		auto *grid = new QGridLayout;
		grid->setHorizontalSpacing(12);
		grid->setVerticalSpacing(10);
		grid->setContentsMargins(36, 0, 44, 0); // under the function, between the number and the delete button
		grid->addWidget(captioned(QObject::tr("Input"), r.input, r.widget), 0, 0);
		grid->addWidget(captioned(QObject::tr("Title field"), r.field, r.widget), 0, 1);
		grid->addWidget(captioned(QObject::tr("Value"), r.value, r.widget), 1, 0);
		grid->addWidget(captioned(QObject::tr("Wait before"), r.delay, r.widget), 1, 1);
		grid->setColumnStretch(0, 1);
		grid->setColumnStretch(1, 1);
		g->addLayout(grid);

		// What the function needs, from obsMix; wraps instead of widening the window.
		auto *hint = new QLabel(r.widget);
		hint->setWordWrap(true);
		hint->setContentsMargins(36, 0, 0, 0);
		hint->setStyleSheet(QStringLiteral("color: #A3ABBA; font-size: 9pt;"));
		g->addWidget(hint);
		auto explain = [c, hint, fn = r.function] {
			const ApiFunction *f = c->function(Pickers::pickedFunction(fn));
			QString t;
			if (f) {
				t = f->text;
				if (!f->value.isEmpty())
					t += QObject::tr("  ·  Value: %1").arg(f->value);
				if (f->input == QLatin1String("required"))
					t += QObject::tr("  ·  needs an Input");
			}
			hint->setText(t);
			hint->setVisible(!t.isEmpty());
		};
		explain();
		QObject::connect(r.function, &QComboBox::currentTextChanged, hint, explain);
		list->addWidget(r.widget);
		rows->push_back(r);
		renumber();
		QWidget *rowWidget = r.widget;
		QObject::connect(remove, &QPushButton::clicked, box, [rows, rowWidget, renumber] {
			for (auto it = rows->begin(); it != rows->end(); ++it)
				if (it->widget == rowWidget) {
					rows->erase(it);
					break;
				}
			rowWidget->deleteLater();
			renumber();
		});
	};
	for (const ControllerAction &a : actions)
		addRow(a);
	if (actions.isEmpty())
		addRow({});

	auto *add = new QPushButton(QObject::tr("+ Add another action"), box);
	QObject::connect(add, &QPushButton::clicked, box, [addRow] { addRow({}); });
	auto *addLine = new QHBoxLayout;
	addLine->addWidget(add);
	addLine->addStretch();
	v->addLayout(addLine);

	*read = [rows] {
		QVector<ControllerAction> out;
		for (const Row &r : *rows) {
			ControllerAction a;
			a.function = Pickers::pickedFunction(r.function);
			if (a.function.isEmpty())
				continue;
			a.input = Pickers::pickedInput(r.input);
			a.value = r.value->text();
			a.field = Pickers::pickedField(r.field);
			a.delayMs = r.delay->value();
			out.append(a);
		}
		return out;
	};
	return box;
}

} // namespace Actions
