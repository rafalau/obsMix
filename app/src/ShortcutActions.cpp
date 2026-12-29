#include "ShortcutActions.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"
#include "FunctionPicker.hpp"
#include "PtzManager.hpp"
#include "ShortcutsLook.hpp"

#include <QComboBox>
#include <QCompleter>
#include <QSignalBlocker>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>

using namespace ShortcutsLook;

namespace {

// The width comes from the line, not from the text; `keep`: hidden, its place stays empty.
void setWidthOfLine(QWidget *w, bool keep = false)
{
	QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Fixed);
	policy.setRetainSizeWhenHidden(keep);
	w->setSizePolicy(policy);
}

} // namespace

ShortcutActions::ShortcutActions(Engine *engine, const QVector<ShortcutAction> &start, QWidget *parent) : QWidget(parent), engine(engine)
{
	setObjectName(QStringLiteral("row"));
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(10);
	l->addWidget(stepHeading(2, tr("obsMix does"), this));
	lines = new QVBoxLayout;
	lines->setSpacing(10);
	l->addLayout(lines);
	another = button(QStringLiteral("+  ") + tr("Add another action"), "chip", this);
	l->addWidget(another, 0, Qt::AlignLeft);
	connect(another, &QPushButton::clicked, this, [this] {
		add({});
		refresh();
		if (onAdded)
			onAdded();
	});
	for (const ShortcutAction &a : start)
		add(a);
	if (items.isEmpty())
		add({});
	refresh();
	connect(engine->ptz(), &PtzManager::positionsChanged, this, [this] { fillVirtualPositions(); });
}

void ShortcutActions::add(const ShortcutAction &action)
{
	Line it;
	it.widget = new QWidget(this);
	it.widget->setObjectName(QStringLiteral("row"));
	auto *column = new QVBoxLayout(it.widget);
	column->setContentsMargins(0, 0, 0, 0);
	column->setSpacing(3);
	auto *l = new QHBoxLayout;
	l->setSpacing(8);
	it.number = new QLabel(it.widget);
	it.number->setObjectName(QStringLiteral("hint"));
	it.number->setFixedWidth(16);
	l->addWidget(it.number);
	it.function = new FunctionSelect(action.function, it.widget);
	setWidthOfLine(it.function);
	l->addWidget(it.function, 4);
	it.input = new SelectBox(it.widget);
	it.input->addItem(tr("(no input)"), QString());
	it.input->addItem(tr("Preview"), QStringLiteral("0"));
	it.input->addItem(tr("Output"), QStringLiteral("-1"));
	for (const auto &in : engine->inputs())
		it.input->addItem(QStringLiteral("%1 · %2").arg(engine->numberText(in.get())).arg(in->name), in->key);
	it.input->setCurrentIndex(std::max(0, it.input->findData(action.input)));
	setWidthOfLine(it.input);
	l->addWidget(it.input, 4);
	it.value = new ValueEdit(action.value, it.widget);
	setWidthOfLine(it.value);
	l->addWidget(it.value, 3);
	// PTZMoveToVirtualInputPosition: one box with every saved position (camera · name), typed to find it.
	it.virtualPosition = new SelectBox(it.widget);
	it.virtualPosition->setEditable(true);
	it.virtualPosition->setInsertPolicy(QComboBox::NoInsert);
	it.virtualPosition->setPlaceholderText(tr("Find a camera or position..."));
	it.virtualPosition->completer()->setFilterMode(Qt::MatchContains);
	it.virtualPosition->completer()->setCompletionMode(QCompleter::PopupCompletion);
	it.virtualPosition->setProperty("cameraKey", action.input);
	it.virtualPosition->setProperty("positionValue", action.value);
	setWidthOfLine(it.virtualPosition);
	l->addWidget(it.virtualPosition, 7);
	it.up = button(tr("Up"), "rowButton", it.widget);
	it.down = button(tr("Down"), "rowButton", it.widget);
	it.remove = button(tr("Remove"), "rowButton", it.widget);
	for (QPushButton *b : {it.up, it.down, it.remove})
		l->addWidget(b);
	column->addLayout(l);
	it.does = new QLabel(it.widget);
	it.does->setObjectName(QStringLiteral("hint"));
	it.does->setContentsMargins(26, 0, 0, 0);
	column->addWidget(it.does);
	lines->addWidget(it.widget);
	items.push_back(it);
	fillVirtualPositions();

	QWidget *widget = it.widget;
	connect(it.function, &FunctionSelect::changed, this, [this] { refresh(); });
	connect(it.input, &QComboBox::currentIndexChanged, this, [this] { refresh(); });
	connect(it.virtualPosition, &QComboBox::currentIndexChanged, this, [this] {
		if (onChange) {
			onChange();
		}
	});
	connect(it.up, &QPushButton::clicked, this, [this, widget] { moveLine(widget, -1); });
	connect(it.down, &QPushButton::clicked, this, [this, widget] { moveLine(widget, 1); });
	connect(it.remove, &QPushButton::clicked, this, [this, widget] {
		const int i = indexOf(widget);
		if (i < 0 || items.size() < 2)
			return;
		items.removeAt(i);
		widget->hide();
		widget->deleteLater(); // still in its button's click
		refresh();
	});
}

void ShortcutActions::fillVirtualPositions()
{
	for (const Line &line : items) {
		auto *box = line.virtualPosition;
		const QString camera = box->currentIndex() >= 0 ? box->currentData().toString()
								: box->property("cameraKey").toString();
		const QString value = box->currentIndex() >= 0 ? box->currentData(Qt::UserRole + 1).toString()
							       : box->property("positionValue").toString();
		const QSignalBlocker blocker(box);
		box->clear();
		int selected = -1;
		for (const auto &input : engine->inputs()) {
			const QString id = engine->ptz()->findPosition(input.get(), value);
			for (const auto &position : engine->ptz()->positions(input.get())) {
				box->addItem(QStringLiteral("%1 · %2 — %3")
						     .arg(engine->numberText(input.get()), input->name, position.name),
					     input->key);
				box->setItemData(box->count() - 1, position.id, Qt::UserRole + 1);
				if (input->key == camera && position.id == id) {
					selected = box->count() - 1;
				}
			}
		}
		if (selected < 0 && !camera.isEmpty() && !value.isEmpty()) {
			box->addItem(tr("%1 — %2 (position not found)").arg(inputLabel(engine, camera), value), camera);
			selected = box->count() - 1;
			box->setItemData(selected, value, Qt::UserRole + 1);
		}
		box->setCurrentIndex(selected);
		if (selected < 0) {
			box->setEditText(QString());
		}
	}
}

int ShortcutActions::indexOf(QWidget *widget) const
{
	for (int i = 0; i < items.size(); i++)
		if (items[i].widget == widget)
			return i;
	return -1;
}

void ShortcutActions::moveLine(QWidget *widget, int by)
{
	const int from = indexOf(widget), to = from + by;
	if (from < 0 || to < 0 || to >= items.size())
		return;
	items.move(from, to);
	lines->removeWidget(widget);
	lines->insertWidget(to, widget);
	refresh();
}

// Each line shows only the fields its function uses, and what the function does.
void ShortcutActions::refresh()
{
	const bool several = items.size() > 1;
	for (int i = 0; i < items.size(); i++) {
		const Line &it = items[i];
		const QString name = it.function->function();
		const ApiFunctions::Usage u = ApiFunctions::usage(name);
		it.number->setText(QString::number(i + 1));
		it.number->setVisible(several);
		const bool usesInput = !name.isEmpty() && u.input != ApiFunctions::Usage::InputUse::None;
		const bool usesValue = !name.isEmpty() && !u.value.isEmpty();
		const bool virtualPosition =
			name.compare(QStringLiteral("PTZMoveToVirtualInputPosition"), Qt::CaseInsensitive) == 0;
		setWidthOfLine(it.input, !usesInput && !usesValue); // the function keeps its width with nothing beside it
		it.input->setVisible(usesInput && !virtualPosition);
		it.value->setVisible(usesValue && !virtualPosition);
		it.virtualPosition->setVisible(virtualPosition);
		it.value->setUsage(u);
		it.does->setText(u.text);
		it.does->setVisible(!name.isEmpty() && !u.text.isEmpty());
		it.does->setContentsMargins(several ? 26 : 2, 0, 0, 0);
		for (QPushButton *b : {it.up, it.down, it.remove})
			b->setVisible(several);
		it.up->setEnabled(i > 0);
		it.down->setEnabled(i < items.size() - 1);
	}
	// One empty line at a time.
	another->setVisible(std::none_of(items.begin(), items.end(), [](const Line &it) { return it.function->function().isEmpty(); }));
	if (onChange)
		onChange();
}

ShortcutAction ShortcutActions::actionOf(const Line &line)
{
	ShortcutAction a;
	a.function = line.function->function();
	const ApiFunctions::Usage u = ApiFunctions::usage(a.function);
	a.input = u.input == ApiFunctions::Usage::InputUse::None ? QString() : line.input->currentData().toString();
	a.value = u.value.isEmpty() ? QString() : line.value->value();
	if (a.function.compare(QStringLiteral("PTZMoveToVirtualInputPosition"), Qt::CaseInsensitive) == 0) {
		a.input = line.virtualPosition->currentData().toString();
		a.value = line.virtualPosition->currentData(Qt::UserRole + 1).toString();
	}
	return a;
}

QVector<ShortcutAction> ShortcutActions::actions() const
{
	QVector<ShortcutAction> all;
	for (const Line &it : items)
		if (const ShortcutAction a = actionOf(it); !a.function.isEmpty())
			all.push_back(a);
	return all;
}

QString ShortcutActions::problem() const
{
	const QVector<ShortcutAction> all = actions();
	if (all.isEmpty())
		return tr("Choose what obsMix does (step 2).");
	for (const Line &line : items) {
		if (line.function->function().compare(QStringLiteral("PTZMoveToVirtualInputPosition"),
						      Qt::CaseInsensitive) != 0) {
			continue;
		}
		auto *box = line.virtualPosition;
		Input *camera = nullptr;
		for (const auto &in : engine->inputs()) {
			if (in->key == box->currentData().toString()) {
				camera = in.get();
			}
		}
		if (box->currentIndex() < 0 || box->currentText() != box->itemText(box->currentIndex()) ||
		    engine->ptz()->findPosition(camera, box->currentData(Qt::UserRole + 1).toString()).isEmpty()) {
			return tr("Choose a saved position from the list (step 2).");
		}
	}
	for (const ShortcutAction &a : all)
		if (ApiFunctions::usage(a.function).script && a.value.isEmpty())
			return tr("Choose the script of %1 (step 2).").arg(a.function);
	return QString();
}
