// Input Settings > Triggers (docs/35): when this input goes to / leaves the Output or an Overlay, or
// its video ends, an API function runs (with an Input, a Value and an optional delay).
#include "InputSettingsDialog.hpp"

#include "ApiFunctions.hpp"
#include "FunctionPicker.hpp"
#include "Engine.hpp"
#include "InputTriggers.hpp"
#include "Theme.hpp"
#include "Widgets.hpp"

#include <QComboBox>
#include <QDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QStandardItemModel>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

QString inputText(Engine *engine, const QString &key)
{
	if (key.isEmpty())
		return QObject::tr("(this input)");
	if (key == QLatin1String("0"))
		return QObject::tr("Preview");
	if (key == QLatin1String("-1"))
		return QObject::tr("Output");
	for (const auto &in : engine->inputs())
		if (in->key == key)
			return QStringLiteral("%1  %2").arg(engine->numberText(in.get())).arg(in->name);
	return QObject::tr("(input removed)");
}

// Add / edit one trigger.
bool editTrigger(QWidget *parent, Engine *engine, const Input *owner, InputTrigger *t)
{
	QDialog d(parent);
	d.setWindowTitle(QObject::tr("Trigger"));
	d.setStyleSheet(Theme::styleSheet());
	auto *l = new QVBoxLayout(&d);
	auto *form = new QFormLayout;
	auto *event = new QComboBox(&d);
	for (const QString &e : InputTriggers::events())
		event->addItem(QStringLiteral("%1  (%2)").arg(e, InputTriggers::eventText(e)), e);
	event->setCurrentIndex(std::max(0, event->findData(t->event)));
	form->addRow(QObject::tr("When"), event);
	auto *function = new FunctionPicker(t->function, &d);
	form->addRow(QObject::tr("Function"), function);
	auto *does = new QLabel(&d);
	does->setWordWrap(true);
	does->setStyleSheet(QStringLiteral("color: #B9A8FF;"));
	form->addRow(QString(), does);
	auto *input = new QComboBox(&d);
	input->addItem(QObject::tr("(this input)"), QString());
	input->addItem(QObject::tr("Preview"), QStringLiteral("0"));
	input->addItem(QObject::tr("Output"), QStringLiteral("-1"));
	for (const auto &in : engine->inputs())
		input->addItem(QStringLiteral("%1  %2").arg(engine->numberText(in.get())).arg(in->name), in->key);
	input->setCurrentIndex(std::max(0, input->findData(t->input)));
	form->addRow(QObject::tr("Input"), input);
	auto *value = new ValueEdit(t->value, &d);
	form->addRow(QObject::tr("Value"), value);
	// Input and Value only when the function uses them (a bus function has no input).
	auto showUsage = [form, function, input, value, does] {
		const ApiFunctions::Usage u = ApiFunctions::usage(function->function());
		does->setText(function->function().isEmpty() ? QObject::tr("Choose a function in the list.") : u.text);
		form->setRowVisible(input, u.input != ApiFunctions::Usage::InputUse::None);
		input->setItemText(0, u.anyInput ? QObject::tr("(whatever is on it)") : QObject::tr("(this input)"));
		form->setRowVisible(value, !u.value.isEmpty());
		value->setUsage(u);
	};
	showUsage();
	QObject::connect(function, &FunctionPicker::changed, &d, showUsage);
	auto *delay = new QSpinBox(&d);
	delay->setRange(0, 3600000);
	delay->setSingleStep(100);
	delay->setSuffix(QObject::tr(" ms"));
	delay->setValue(t->delayMs);
	form->addRow(QObject::tr("Delay"), delay);
	l->addLayout(form);
	auto read = [&] {
		InputTrigger r;
		r.event = event->currentData().toString();
		r.function = function->function();
		const ApiFunctions::Usage u = ApiFunctions::usage(r.function);
		r.input = u.input == ApiFunctions::Usage::InputUse::None ? QString() : input->currentData().toString();
		r.value = u.value.isEmpty() ? QString() : value->value();
		r.delayMs = delay->value();
		return r;
	};
	auto *buttons = new QHBoxLayout;
	auto *test = new QPushButton(QObject::tr("Test"), &d);
	buttons->addWidget(test);
	buttons->addStretch();
	auto *ok = new QPushButton(QObject::tr("OK"), &d);
	auto *cancel = new QPushButton(QObject::tr("Cancel"), &d);
	buttons->addWidget(ok);
	buttons->addWidget(cancel);
	l->addLayout(buttons);
	QObject::connect(test, &QPushButton::clicked, &d, [&] {
		QString error;
		if (InputTriggers *runner = InputTriggers::instance(); runner && !runner->run(owner, read(), &error))
			showMessage(&d, d.windowTitle(), error);
	});
	QObject::connect(ok, &QPushButton::clicked, &d, [&] {
		if (function->function().isEmpty()) {
			showMessage(&d, d.windowTitle(), QObject::tr("Choose a function in the list."));
			return;
		}
		d.accept();
	});
	QObject::connect(cancel, &QPushButton::clicked, &d, &QDialog::reject);
	d.resize(760, 640);
	d.setWindowModality(Qt::WindowModal); // only Input Settings waits for it, not the main window
	if (d.exec() != QDialog::Accepted)
		return false;
	*t = read();
	return true;
}

} // namespace

QWidget *InputSettingsDialog::triggersPage()
{
	auto *page = new QWidget;
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(24, 18, 24, 18);
	auto *about = new QLabel(tr("Run a function when this input goes to the Output or an Overlay, leaves it, or its "
				    "video ends."),
				 page);
	about->setWordWrap(true);
	l->addWidget(about);
	auto *tree = new QTreeWidget(page);
	tree->setColumnCount(5);
	tree->setHeaderLabels({tr("When"), tr("Function"), tr("Input"), tr("Value"), tr("Delay")});
	tree->setRootIsDecorated(false);
	tree->header()->setSectionResizeMode(QHeaderView::Stretch);
	l->addWidget(tree, 1);
	auto *buttons = new QHBoxLayout;
	auto *add = new QPushButton(tr("Add"), page);
	auto *edit = new QPushButton(tr("Edit"), page);
	auto *remove = new QPushButton(tr("Remove"), page);
	buttons->addWidget(add);
	buttons->addWidget(edit);
	buttons->addWidget(remove);
	buttons->addStretch();
	l->addLayout(buttons);

	auto refresh = [this, tree] {
		const int row = tree->indexOfTopLevelItem(tree->currentItem());
		tree->clear();
		for (const InputTrigger &t : input->triggers)
			tree->addTopLevelItem(new QTreeWidgetItem({t.event, t.function,
								  ApiFunctions::usage(t.function).input == ApiFunctions::Usage::InputUse::None
									  ? QString()
									  : inputText(engine, t.input),
								  t.value,
								  t.delayMs ? tr("%1 ms").arg(t.delayMs) : QString()}));
		if (tree->topLevelItemCount())
			tree->setCurrentItem(tree->topLevelItem(std::clamp(row, 0, tree->topLevelItemCount() - 1)));
	};
	auto editRow = [this, tree, refresh](int row) {
		QVector<InputTrigger> list = input->triggers;
		if (row >= list.size())
			return;
		InputTrigger t = row >= 0 ? list[row] : InputTrigger{QStringLiteral("OnTransitionIn"), QString(), QString(), QString(), 0};
		if (!editTrigger(this, engine, input, &t))
			return;
		if (row >= 0)
			list[row] = t;
		else
			list.push_back(t);
		engine->setTriggers(input, list);
		refresh();
		if (row < 0 && tree->topLevelItemCount())
			tree->setCurrentItem(tree->topLevelItem(tree->topLevelItemCount() - 1));
	};
	connect(add, &QPushButton::clicked, page, [editRow] { editRow(-1); });
	connect(edit, &QPushButton::clicked, page, [tree, editRow] { editRow(tree->indexOfTopLevelItem(tree->currentItem())); });
	connect(tree, &QTreeWidget::itemDoubleClicked, page,
		[tree, editRow](QTreeWidgetItem *item) { editRow(tree->indexOfTopLevelItem(item)); });
	connect(remove, &QPushButton::clicked, page, [this, tree, refresh] {
		const int row = tree->indexOfTopLevelItem(tree->currentItem());
		if (row < 0)
			return;
		QVector<InputTrigger> list = input->triggers;
		list.removeAt(row);
		engine->setTriggers(input, list);
		refresh();
	});
	refresh();
	return page;
}
