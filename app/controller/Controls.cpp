#include "Controls.hpp"

#include "Connection.hpp"
#include "Icons.hpp"

#include <QComboBox>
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

// ---- Pickers

namespace Pickers {

static constexpr int KeyRole = Qt::UserRole;
static constexpr int TitleRole = Qt::UserRole + 1;

// Fills the inputs box; kept in step with obsMix while it is open (an input added, removed or renamed
// shows at once), the chosen one kept.
static void fillInputs(Connection *c, QComboBox *box, const InputRef &current, bool titlesOnly, bool allowNone)
{
	const QSignalBlocker block(box);
	box->clear();
	if (allowNone)
		box->addItem(QObject::tr("(none)"));
	bool found = false;
	for (const ControllerInput &in : c->state().inputs) {
		if (titlesOnly && !in.type.contains(QLatin1String("Title"), Qt::CaseInsensitive) && in.texts.isEmpty())
			continue;
		box->addItem(in.label(), in.key);
		box->setItemData(box->count() - 1, in.title, TitleRole);
		if (!current.isEmpty() && (in.key == current.key || !found && current.key.isEmpty() && in.title == current.title)) {
			box->setCurrentIndex(box->count() - 1);
			found = true;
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
	QComboBox *function, *input, *field;
	QLineEdit *value;
	QSpinBox *delay;
};

} // namespace

QWidget *editor(Connection *c, const QVector<ControllerAction> &actions, std::function<QVector<ControllerAction>()> *read, QWidget *parent)
{
	auto *box = new QWidget(parent);
	auto *v = new QVBoxLayout(box);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(8);
	auto rows = std::make_shared<std::vector<Row>>();
	auto *list = new QVBoxLayout;
	list->setSpacing(8);
	v->addLayout(list);

	auto addRow = [c, box, list, rows](const ControllerAction &a) {
		Row r;
		r.widget = new QWidget(box);
		r.widget->setObjectName(QStringLiteral("actionRow"));
		r.widget->setStyleSheet(QStringLiteral("QWidget#actionRow { background: #2C3039; border-radius: 8px; }"));
		auto *g = new QVBoxLayout(r.widget);
		g->setContentsMargins(10, 8, 10, 8);
		auto *top = new QHBoxLayout;
		r.function = Pickers::function(c, a.function, r.widget);
		r.input = Pickers::input(c, a.input, false, true, r.widget);
		auto *remove = new QPushButton(r.widget);
		remove->setIcon(Icons::icon(Icons::Glyph::Trash));
		remove->setFixedWidth(34);
		top->addWidget(new QLabel(QObject::tr("Function"), r.widget));
		top->addWidget(r.function, 1);
		top->addWidget(new QLabel(QObject::tr("Input"), r.widget));
		top->addWidget(r.input, 1);
		top->addWidget(remove);
		auto *bottom = new QHBoxLayout;
		r.value = new QLineEdit(a.value, r.widget);
		r.field = Pickers::field(c, r.input, a.field, r.widget);
		r.field->setMinimumWidth(140);
		r.delay = new QSpinBox(r.widget);
		r.delay->setRange(0, 600000);
		r.delay->setSingleStep(100);
		r.delay->setSuffix(QObject::tr(" ms"));
		r.delay->setValue(a.delayMs);
		bottom->addWidget(new QLabel(QObject::tr("Value"), r.widget));
		bottom->addWidget(r.value, 1);
		bottom->addWidget(new QLabel(QObject::tr("Field"), r.widget));
		bottom->addWidget(r.field, 1);
		bottom->addWidget(new QLabel(QObject::tr("Wait before"), r.widget));
		bottom->addWidget(r.delay);
		g->addLayout(top);
		g->addLayout(bottom);
		// What the function needs, in one line (from obsMix).
		auto *hint = new QLabel(r.widget);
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
		QWidget *rowWidget = r.widget;
		QObject::connect(remove, &QPushButton::clicked, box, [rows, rowWidget] {
			for (auto it = rows->begin(); it != rows->end(); ++it)
				if (it->widget == rowWidget) {
					rows->erase(it);
					break;
				}
			rowWidget->deleteLater();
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
