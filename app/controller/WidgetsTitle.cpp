// Button, Text Field, Label and Score: the widgets that run functions or write a title's text.
#include "Connection.hpp"
#include "Controls.hpp"
#include "PageDialog.hpp"
#include "Theme.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace {

// Where a widget writes: a title input and one of its text fields.
struct TitleTarget {
	InputRef input;
	QString field;

	bool isSet() const { return !input.isEmpty() && !field.isEmpty(); }
	void save(QJsonObject &o) const
	{
		o[QStringLiteral("input")] = input.save();
		o[QStringLiteral("field")] = field;
	}
	void load(const QJsonObject &o)
	{
		input = InputRef::load(o.value(QStringLiteral("input")));
		field = o.value(QStringLiteral("field")).toString();
	}
	QString now(const Connection *c) const
	{
		const ControllerInput *in = input.resolve(c);
		return in ? in->text(field) : QString();
	}
	void write(Connection *c, const QString &text) const
	{
		if (!isSet())
			return;
		c->send(QStringLiteral("SetText"),
			{{QStringLiteral("Input"), input.apiValue(c)}, {QStringLiteral("SelectedName"), field}, {QStringLiteral("Value"), text}});
	}
	// Two rows (title, field) in a properties page; read back on OK.
	void addProperties(Connection *c, FormPage *page, ApplyList &apply, bool optional)
	{
		QComboBox *inputBox = Pickers::input(c, input, true, optional, page);
		QComboBox *fieldBox = Pickers::field(c, inputBox, field, page);
		page->addRow(QObject::tr("Title:"), inputBox, true);
		page->addRow(QObject::tr("Field:"), fieldBox);
		apply.push_back([this, inputBox, fieldBox] {
			input = Pickers::pickedInput(inputBox);
			field = input.isEmpty() ? QString() : Pickers::pickedField(fieldBox);
		});
	}
};

QLabel *bigLabel(QWidget *parent, int points)
{
	auto *l = new QLabel(parent);
	l->setAlignment(Qt::AlignCenter);
	l->setWordWrap(true);
	l->setStyleSheet(QStringLiteral("font-size: %1pt; font-weight: 700; color: #FFFFFF;").arg(points));
	return l;
}

// ---- Button: runs its actions in order. Lit while its input is in Preview (green) / on air (red), or only one
// of the two (a switcher's Program and Preview rows), or red while obsMix records / streams / is in black / full screen.

class ButtonWidget : public ControlWidget {
public:
	ButtonWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::Button, c, parent)
	{
		button = new QPushButton(this);
		button->setObjectName(QStringLiteral("bigButton"));
		button->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
		bodyLayout()->setContentsMargins(4, 4, 4, 4);
		bodyLayout()->addWidget(button);
		connect(button, &QPushButton::clicked, this, [this] { Actions::run(connection, actions); });
		setHeaderShown(false);
		setCaption(tr("Cut"));
		actions = {{QStringLiteral("Cut"), {}, {}, {}, 0}};
		tallyChanged();
	}
	QSize defaultSize() const override { return {140, 80}; }
	bool offersNameBar() const override { return false; }
	QVector<DeckAction> deckActions() const override { return {{QStringLiteral("press"), tr("Press")}}; }
	void deckPress(const QString &) override { Actions::run(connection, actions); }

protected:
	void saveOwn(QJsonObject &o) const override
	{
		o[QStringLiteral("actions")] = Actions::save(actions);
		if (!tally.isEmpty())
			o[QStringLiteral("tally")] = tally.save();
		if (lightWhen != LightWhen::Both)
			o[QStringLiteral("lightWhen")] = lightWhen == LightWhen::OnAir ? QStringLiteral("onAir") : QStringLiteral("preview");
		if (!lightState.isEmpty())
			o[QStringLiteral("lightState")] = lightState;
	}
	void loadOwn(const QJsonObject &o) override
	{
		actions = Actions::load(o.value(QStringLiteral("actions")));
		tally = InputRef::load(o.value(QStringLiteral("tally")));
		const QString when = o.value(QStringLiteral("lightWhen")).toString();
		lightWhen = when == QLatin1String("onAir") ? LightWhen::OnAir : when == QLatin1String("preview") ? LightWhen::Preview : LightWhen::Both;
		lightState = o.value(QStringLiteral("lightState")).toString();
		tallyChanged();
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		QComboBox *tallyBox = Pickers::input(connection, tally, false, true, page);
		page->addRow(tr("Light with:"), tallyBox);
		auto *whenBox = new QComboBox(page);
		whenBox->addItem(tr("In Preview (green) and on air (red)"));
		whenBox->addItem(tr("Only on air (red)"));
		whenBox->addItem(tr("Only in Preview (green)"));
		whenBox->setCurrentIndex(int(lightWhen));
		page->addRow(tr("Lights:"), whenBox);
		page->addNote(tr("\"Number 1\"... follows whatever input has that number: a switcher's Program row (Only on air) and "
				 "Preview row (Only in Preview)."));
		auto *stateBox = new QComboBox(page);
		const QVector<QPair<QString, QString>> states = {{QString(), tr("(nothing)")},
								 {QStringLiteral("recording"), tr("Recording")},
								 {QStringLiteral("streaming"), tr("Streaming")},
								 {QStringLiteral("fadeToBlack"), tr("Fade to black")},
								 {QStringLiteral("fullscreen"), tr("Full screen")}};
		for (const auto &[id, text] : states)
			stateBox->addItem(text, id);
		stateBox->setCurrentIndex(std::max(0, stateBox->findData(lightState)));
		page->addRow(tr("Red while:"), stateBox);
		FormPage *pressed = addPropertiesPage(tr("When pressed"));
		pressed->addWide(pageIntro(tr("What obsMix does when this button is pressed, in order (a wait counts from the action before)."), pressed));
		auto read = std::make_shared<std::function<QVector<ControllerAction>()>>();
		pressed->addWide(Actions::editor(connection, actions, read.get(), pressed));
		apply.push_back([this, tallyBox, whenBox, stateBox, read] {
			tally = Pickers::pickedInput(tallyBox);
			lightWhen = LightWhen(whenBox->currentIndex());
			lightState = stateBox->currentData().toString();
			actions = (*read)();
		});
	}
	InputRef tallyInput() const override { return tally; }
	int litTally(int t) const override
	{
		return (lightWhen == LightWhen::OnAir && t != 2) || (lightWhen == LightWhen::Preview && t != 1) ? 0 : t;
	}
	void refresh() override
	{
		const bool on = stateOn();
		if (on != stateLit) {
			stateLit = on;
			tallyChanged();
		}
	}
	bool stateOn() const
	{
		const ControllerState &s = connection->state();
		return lightState == QLatin1String("recording")	? s.recording
		       : lightState == QLatin1String("streaming")	? s.streaming
		       : lightState == QLatin1String("fadeToBlack") ? s.fadeToBlack
		       : lightState == QLatin1String("fullscreen")	? s.fullscreen
								: false;
	}
	void tallyChanged() override
	{
		if (!button)
			return;
		button->setText(caption());
		const int t = tallyNow();
		// Red state, then on air / Preview; else the colour chosen in Properties; else the default slate.
		const QColor own = customColour();
		const QColor bg = stateLit ? QColor(0xE0, 0x24, 0x2B)
				  : t == 2 ? Theme::ProgramGreen
				  : t == 1 ? Theme::PreviewOrange
				  : own.isValid() ? own
						  : QColor(0x3F, 0x45, 0x53);
		const QString text = bg.lightnessF() > 0.62 ? QStringLiteral("#15171C") : QStringLiteral("#FFFFFF"); // readable on light colours
		button->setStyleSheet(QStringLiteral("QPushButton#bigButton { background: %1; color: %2; border: none; border-radius: 6px;"
						     " font-size: 12pt; font-weight: 700; }"
						     "QPushButton#bigButton:hover { border: 2px solid #8B6CFF; }"
						     "QPushButton#bigButton:pressed { background: #8B6CFF; color: #FFFFFF; }")
					      .arg(bg.name(), text));
	}

private:
	QPushButton *button = nullptr;
	QVector<ControllerAction> actions;
	InputRef tally;
	enum class LightWhen { Both, OnAir, Preview } lightWhen = LightWhen::Both;
	QString lightState; // "recording", "streaming", "fadeToBlack", "fullscreen"; empty = none
	bool stateLit = false;
};

// ---- Text Field: types a title's text; Enter (or Send) puts it on the title.

class TextWidget : public ControlWidget {
public:
	TextWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::Text, c, parent)
	{
		edit = new QLineEdit(this);
		edit->setPlaceholderText(tr("Type and press Enter"));
		auto *send = new QPushButton(tr("Send"), this);
		auto *clear = new QPushButton(tr("Clear"), this);
		auto *row = new QHBoxLayout;
		row->addWidget(send, 1);
		row->addWidget(clear);
		bodyLayout()->addWidget(edit);
		bodyLayout()->addLayout(row);
		bodyLayout()->addStretch();
		live = new QTimer(this);
		live->setSingleShot(true);
		live->setInterval(200);
		connect(live, &QTimer::timeout, this, [this] { target.write(connection, edit->text()); });
		connect(edit, &QLineEdit::returnPressed, this, [this] { commit(); });
		connect(send, &QPushButton::clicked, this, [this] { commit(); });
		connect(clear, &QPushButton::clicked, this, [this] {
			edit->clear();
			commit();
		});
		connect(edit, &QLineEdit::textEdited, this, [this] {
			typed = true;
			if (whileTyping)
				live->start();
		});
	}
	QSize defaultSize() const override { return {300, 110}; }
	QVector<DeckAction> deckActions() const override
	{
		return {{QStringLiteral("send"), tr("Send the text")}, {QStringLiteral("clear"), tr("Clear")}};
	}
	void deckPress(const QString &action) override
	{
		if (action == QLatin1String("clear"))
			edit->clear();
		commit();
	}

protected:
	void commit()
	{
		live->stop();
		target.write(connection, edit->text());
		typed = false;
	}
	void refresh() override
	{
		// What the title shows now, unless the operator is typing something else.
		if (!typed && !edit->hasFocus() && target.isSet()) {
			const QString now = target.now(connection);
			if (edit->text() != now)
				edit->setText(now);
		}
	}
	void saveOwn(QJsonObject &o) const override
	{
		target.save(o);
		o[QStringLiteral("whileTyping")] = whileTyping;
	}
	void loadOwn(const QJsonObject &o) override
	{
		target.load(o);
		whileTyping = o.value(QStringLiteral("whileTyping")).toBool();
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		target.addProperties(connection, page, apply, false);
		auto *typing = new QCheckBox(tr("Send while typing"), page);
		typing->setChecked(whileTyping);
		page->addField(typing);
		apply.push_back([this, typing] {
			whileTyping = typing->isChecked();
			typed = false;
		});
	}
	InputRef tallyInput() const override { return target.input; }

private:
	QLineEdit *edit;
	QTimer *live;
	TitleTarget target;
	bool whileTyping = false;
	bool typed = false;
};

// ---- Label: shows a title's text as it is now (or a fixed text).

class LabelWidget : public ControlWidget {
public:
	LabelWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::Label, c, parent)
	{
		label = bigLabel(this, points);
		bodyLayout()->addWidget(label, 1);
	}

protected:
	void refresh() override { label->setText(target.isSet() ? target.now(connection) : fixed); }
	void saveOwn(QJsonObject &o) const override
	{
		target.save(o);
		o[QStringLiteral("text")] = fixed;
		o[QStringLiteral("size")] = points;
	}
	void loadOwn(const QJsonObject &o) override
	{
		target.load(o);
		fixed = o.value(QStringLiteral("text")).toString();
		points = o.value(QStringLiteral("size")).toInt(18);
		label->setStyleSheet(QStringLiteral("font-size: %1pt; font-weight: 700; color: #FFFFFF;").arg(points));
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		target.addProperties(connection, page, apply, true);
		auto *text = new QLineEdit(fixed, page);
		page->addRow(tr("Or this text:"), text);
		page->addNote(tr("Shown when no title is chosen (a note for the operator)."));
		auto *size = new QSpinBox(page);
		size->setRange(8, 120);
		size->setSuffix(tr(" pt"));
		size->setValue(points);
		page->addRow(tr("Text size:"), size);
		apply.push_back([this, text, size] {
			fixed = text->text();
			points = size->value();
			label->setStyleSheet(QStringLiteral("font-size: %1pt; font-weight: 700; color: #FFFFFF;").arg(points));
		});
	}
	InputRef tallyInput() const override { return target.input; }

private:
	QLabel *label;
	TitleTarget target;
	QString fixed;
	int points = 18;
};

// ---- Score: a number on a title, with + / - steps.

class ScoreWidget : public ControlWidget {
public:
	ScoreWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::Score, c, parent)
	{
		number = bigLabel(this, 28);
		bodyLayout()->addWidget(number, 1);
		buttons = new QHBoxLayout;
		bodyLayout()->addLayout(buttons);
		rebuildButtons();
		setCaption(tr("Score"));
	}
	QSize defaultSize() const override { return {240, 150}; }
	QVector<DeckAction> deckActions() const override
	{
		QVector<DeckAction> a;
		for (int s : steps)
			a.append({QStringLiteral("+%1").arg(s), QStringLiteral("+%1").arg(s)});
		a.append({QStringLiteral("-%1").arg(steps.value(0, 1)), QStringLiteral("-%1").arg(steps.value(0, 1))});
		a.append({QStringLiteral("reset"), tr("Reset")});
		return a;
	}
	void deckPress(const QString &action) override
	{
		if (action == QLatin1String("reset"))
			set(0);
		else
			set(value + action.toInt()); // "+2", "-1"
	}

protected:
	void set(int v)
	{
		value = v;
		number->setText(QString::number(v));
		target.write(connection, QString::number(v));
	}
	void rebuildButtons()
	{
		while (QLayoutItem *item = buttons->takeAt(0)) {
			delete item->widget();
			delete item;
		}
		auto add = [this](const QString &text, std::function<void()> f) {
			auto *b = new QPushButton(text, this);
			connect(b, &QPushButton::clicked, this, f);
			buttons->addWidget(b);
		};
		add(QStringLiteral("-%1").arg(steps.value(0, 1)), [this] { set(value - steps.value(0, 1)); });
		for (int s : steps)
			add(QStringLiteral("+%1").arg(s), [this, s] { set(value + s); });
		add(tr("Reset"), [this] { set(0); });
	}
	void refresh() override
	{
		if (!target.isSet())
			return;
		bool ok = false;
		const int now = target.now(connection).trimmed().toInt(&ok);
		if (ok)
			value = now;
		number->setText(QString::number(value));
	}
	void saveOwn(QJsonObject &o) const override
	{
		target.save(o);
		QJsonArray a;
		for (int s : steps)
			a.append(s);
		o[QStringLiteral("steps")] = a;
		o[QStringLiteral("value")] = value;
	}
	void loadOwn(const QJsonObject &o) override
	{
		target.load(o);
		steps.clear();
		for (const QJsonValue &v : o.value(QStringLiteral("steps")).toArray())
			if (v.toInt() > 0)
				steps.append(v.toInt());
		if (steps.isEmpty())
			steps = {1};
		value = o.value(QStringLiteral("value")).toInt();
		number->setText(QString::number(value));
		rebuildButtons();
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		target.addProperties(connection, page, apply, true);
		QStringList now;
		for (int s : steps)
			now << QString::number(s);
		auto *stepsEdit = new QLineEdit(now.join(QStringLiteral(", ")), page);
		page->addRow(tr("Steps:"), stepsEdit);
		page->addNote(tr("One + button per step, e.g. \"1, 2, 3\" (basketball)."));
		apply.push_back([this, stepsEdit] {
			steps.clear();
			for (const QString &part : stepsEdit->text().split(QLatin1Char(','), Qt::SkipEmptyParts))
				if (part.trimmed().toInt() > 0)
					steps.append(part.trimmed().toInt());
			if (steps.isEmpty())
				steps = {1};
			rebuildButtons();
		});
	}
	InputRef tallyInput() const override { return target.input; }

private:
	QLabel *number;
	QHBoxLayout *buttons;
	TitleTarget target;
	QVector<int> steps{1};
	int value = 0;
};

} // namespace

ControlWidget *makeButtonWidget(Connection *c, QWidget *parent)
{
	return new ButtonWidget(c, parent);
}
ControlWidget *makeTextWidget(Connection *c, QWidget *parent)
{
	return new TextWidget(c, parent);
}
ControlWidget *makeLabelWidget(Connection *c, QWidget *parent)
{
	return new LabelWidget(c, parent);
}
ControlWidget *makeScoreWidget(Connection *c, QWidget *parent)
{
	return new ScoreWidget(c, parent);
}
