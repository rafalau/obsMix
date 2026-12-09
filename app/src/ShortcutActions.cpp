#include "ShortcutActions.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"
#include "FunctionPicker.hpp"
#include "ShortcutsLook.hpp"

#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace ShortcutsLook;

// One action: the function (quick ones, search), its Input and its Value.
class ActionForm : public QWidget {
public:
	std::function<void()> onChange;

	ActionForm(Engine *engine, const ShortcutAction &start, QWidget *parent) : QWidget(parent)
	{
		setObjectName(QStringLiteral("row"));
		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 0);
		l->setSpacing(10);
		auto *chips = new QHBoxLayout;
		chips->setSpacing(8);
		for (const char *name : {"Cut", "Fade", "PreviewInput", "OverlayInput1", "AudioOn", "AudioOff", "StartStopRecording"}) {
			auto *chip = button(QLatin1String(name), "chip", this);
			chip->setCheckable(true);
			chips->addWidget(chip);
			quick.push_back(chip);
			connect(chip, &QPushButton::clicked, this, [this, chip] {
				function->setFunction(chip->text());
				sync(); // the one already chosen stays lit
			});
		}
		chips->addStretch();
		l->addLayout(chips);
		function = new FunctionPicker(start.function, this);
		function->setMinimumHeight(180);
		function->setMaximumHeight(210);
		l->addWidget(function);
		does = new QLabel(this);
		does->setObjectName(QStringLiteral("does"));
		does->setWordWrap(true);
		does->setTextFormat(Qt::RichText);
		l->addWidget(does);

		on = new QWidget(this);
		on->setObjectName(QStringLiteral("row"));
		auto *ol = new QVBoxLayout(on);
		ol->setContentsMargins(0, 14, 0, 0);
		ol->setSpacing(10);
		ol->addWidget(stepHeading(3, tr("On"), on));
		grid = new QGridLayout;
		grid->setHorizontalSpacing(12);
		grid->setVerticalSpacing(4);
		inputLabelWidget = fieldLabel(tr("Input"), on);
		grid->addWidget(inputLabelWidget, 0, 0);
		input = new QComboBox(on);
		input->addItem(tr("(none)"), QString());
		input->addItem(tr("Preview"), QStringLiteral("0"));
		input->addItem(tr("Output"), QStringLiteral("-1"));
		for (const auto &in : engine->inputs())
			input->addItem(QStringLiteral("%1 · %2").arg(engine->numberText(in.get())).arg(in->name), in->key);
		input->setCurrentIndex(std::max(0, input->findData(start.input)));
		grid->addWidget(input, 1, 0);
		valueLabel = fieldLabel(tr("Value"), on);
		grid->addWidget(valueLabel, 0, 1);
		value = new ValueEdit(start.value, on);
		grid->addWidget(value, 1, 1);
		ol->addLayout(grid);
		l->addWidget(on);

		connect(function, &FunctionPicker::changed, this, [this] { changed(); });
		connect(input, &QComboBox::currentIndexChanged, this, [this] { changed(); });
		sync();
	}

	ShortcutAction action() const
	{
		ShortcutAction a;
		a.function = function->function();
		const ApiFunctions::Usage u = ApiFunctions::usage(a.function);
		a.input = u.input == ApiFunctions::Usage::InputUse::None ? QString() : input->currentData().toString();
		a.value = u.value.isEmpty() ? QString() : value->value();
		return a;
	}

	void focusSearch() { function->setFocus(); }

private:
	void changed()
	{
		sync();
		if (onChange)
			onChange();
	}

	// The function's words, and only the fields it uses.
	void sync()
	{
		const QString name = function->function();
		const ApiFunctions::Usage u = ApiFunctions::usage(name);
		does->setText(name.isEmpty() ? tr("Search above or pick one of the common ones.")
					     : QStringLiteral("<span style='color:#FFFFFF; font-weight:600'>%1</span>&nbsp;&nbsp;%2")
						       .arg(name.toHtmlEscaped(), u.text.toHtmlEscaped()));
		for (QPushButton *chip : quick)
			chip->setChecked(chip->text() == name);
		const bool usesInput = u.input != ApiFunctions::Usage::InputUse::None;
		inputLabelWidget->setVisible(usesInput);
		input->setVisible(usesInput);
		valueLabel->setVisible(!u.value.isEmpty());
		value->setVisible(!u.value.isEmpty());
		value->setUsage(u);
		valueLabel->setText((u.script ? tr("Script") : tr("Value")).toUpper());
		grid->setColumnStretch(0, usesInput ? 3 : 0); // no gap where a hidden field was
		grid->setColumnStretch(1, u.value.isEmpty() ? 0 : 2);
		on->setVisible(usesInput || !u.value.isEmpty());
	}

	QVector<QPushButton *> quick;
	FunctionPicker *function = nullptr;
	QLabel *does = nullptr;
	QWidget *on = nullptr;
	QGridLayout *grid = nullptr;
	QLabel *inputLabelWidget = nullptr, *valueLabel = nullptr;
	QComboBox *input = nullptr;
	ValueEdit *value = nullptr;
};

ShortcutActions::ShortcutActions(Engine *engine, const QVector<ShortcutAction> &start, QWidget *parent) : QWidget(parent), engine(engine)
{
	setObjectName(QStringLiteral("row"));
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(10);
	l->addWidget(stepHeading(2, tr("obsMix does"), this));
	list = new QWidget(this);
	list->setObjectName(QStringLiteral("row"));
	lines = new QVBoxLayout(list);
	lines->setContentsMargins(0, 0, 0, 4);
	lines->setSpacing(6);
	l->addWidget(list);
	forms = new QVBoxLayout;
	l->addLayout(forms);
	another = button(QStringLiteral("+  ") + tr("Add another action"), "chip", this);
	l->addWidget(another, 0, Qt::AlignLeft);
	connect(another, &QPushButton::clicked, this, [this] {
		add({});
		showAction(int(items.size()) - 1);
		items.last().form->focusSearch();
		if (onAdded)
			onAdded();
	});
	for (const ShortcutAction &a : start)
		add(a);
	if (items.isEmpty())
		add({});
	showAction(0);
}

void ShortcutActions::add(const ShortcutAction &action)
{
	Item it;
	it.line = new QWidget(list);
	it.line->setObjectName(QStringLiteral("row"));
	auto *l = new QHBoxLayout(it.line);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(6);
	it.card = button(QString(), "option", it.line);
	it.card->setCheckable(true);
	it.card->setMinimumHeight(40);
	auto *cl = new QHBoxLayout(it.card);
	cl->setContentsMargins(12, 4, 12, 4);
	cl->setSpacing(12);
	it.number = transparentLabel(QString(), "optionDetail", it.card);
	it.function = transparentLabel(QString(), "optionTitle", it.card);
	it.detail = transparentLabel(QString(), "optionDetail", it.card);
	cl->addWidget(it.number);
	cl->addWidget(it.function);
	cl->addWidget(it.detail, 1);
	l->addWidget(it.card, 1);
	it.up = button(tr("Up"), "rowButton", it.line);
	it.down = button(tr("Down"), "rowButton", it.line);
	it.remove = button(tr("Remove"), "rowButton", it.line);
	for (QPushButton *b : {it.up, it.down, it.remove})
		l->addWidget(b);
	lines->addWidget(it.line);
	it.form = new ActionForm(engine, action, this);
	it.form->hide();
	forms->addWidget(it.form);
	it.form->onChange = [this] { refresh(); };
	items.push_back(it);

	QWidget *line = it.line;
	connect(it.card, &QPushButton::clicked, this, [this, line] { showAction(indexOf(line)); });
	connect(it.up, &QPushButton::clicked, this, [this, line] { moveAction(line, -1); });
	connect(it.down, &QPushButton::clicked, this, [this, line] { moveAction(line, 1); });
	connect(it.remove, &QPushButton::clicked, this, [this, line] {
		const int i = indexOf(line);
		if (i < 0 || items.size() < 2)
			return;
		const Item gone = items.takeAt(i);
		for (QWidget *w : {gone.line, static_cast<QWidget *>(gone.form)}) {
			w->hide();
			w->deleteLater(); // still in its button's click
		}
		showAction(std::min(current > i ? current - 1 : current, int(items.size()) - 1));
	});
}

int ShortcutActions::indexOf(QWidget *line) const
{
	for (int i = 0; i < items.size(); i++)
		if (items[i].line == line)
			return i;
	return -1;
}

void ShortcutActions::moveAction(QWidget *line, int by)
{
	const int from = indexOf(line), to = from + by;
	if (from < 0 || to < 0 || to >= items.size())
		return;
	items.move(from, to);
	lines->removeWidget(line);
	lines->insertWidget(to, line);
	showAction(to);
}

void ShortcutActions::showAction(int index)
{
	current = std::max(0, index);
	for (int i = 0; i < items.size(); i++)
		if (i != current)
			items[i].form->hide(); // first, so the window does not grow for a moment
	items[current].form->show();
	refresh();
}

void ShortcutActions::refresh()
{
	list->setVisible(items.size() > 1);
	for (int i = 0; i < items.size(); i++) {
		const Item &it = items[i];
		const ShortcutAction a = it.form->action();
		it.number->setText(QString::number(i + 1));
		it.function->setText(a.function.isEmpty() ? tr("Choose below") : a.function);
		const QString in = inputLabel(engine, a.input);
		it.detail->setText(in.isEmpty() || a.value.isEmpty() ? in + a.value : in + QStringLiteral(" · ") + a.value);
		it.card->setChecked(i == current);
		it.up->setEnabled(i > 0);
		it.down->setEnabled(i < items.size() - 1);
	}
	// One empty action at a time.
	another->setVisible(std::none_of(items.begin(), items.end(), [](const Item &it) { return it.form->action().function.isEmpty(); }));
	if (onChange)
		onChange();
}

QVector<ShortcutAction> ShortcutActions::actions() const
{
	QVector<ShortcutAction> all;
	for (const Item &it : items)
		if (const ShortcutAction a = it.form->action(); !a.function.isEmpty())
			all.push_back(a);
	return all;
}

QString ShortcutActions::problem()
{
	if (actions().isEmpty())
		return tr("Choose what obsMix does (step 2).");
	for (int i = 0; i < items.size(); i++) {
		const ShortcutAction a = items[i].form->action();
		if (!a.function.isEmpty() && ApiFunctions::usage(a.function).script && a.value.isEmpty()) {
			showAction(i);
			return tr("Choose the script (step 3).");
		}
	}
	return QString();
}
