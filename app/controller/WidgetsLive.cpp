// Timer / Clock and Text List (Volume and T-Bar: WidgetsMixer.cpp).
#include "Connection.hpp"
#include "Controls.hpp"
#include "Icons.hpp"
#include "PageDialog.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QTreeWidget>
#include <QVBoxLayout>

namespace {

QLabel *bigLabel(QWidget *parent, int points)
{
	auto *l = new QLabel(parent);
	l->setAlignment(Qt::AlignCenter);
	l->setStyleSheet(QStringLiteral("font-family: \"JetBrains Mono\", \"Cascadia Mono\", \"DejaVu Sans Mono\", monospace;"
					" font-size: %1pt; font-weight: 700; color: #FFFFFF;")
				 .arg(points));
	return l;
}

// A title input + text field chosen in a properties page.
struct Target {
	InputRef input;
	QString field;
	bool isSet() const { return !input.isEmpty() && !field.isEmpty(); }
	void write(Connection *c, const QString &text) const
	{
		if (isSet())
			c->send(QStringLiteral("SetText"), {{QStringLiteral("Input"), input.apiValue(c)},
							    {QStringLiteral("SelectedName"), field},
							    {QStringLiteral("Value"), text}});
	}
};

// ---- Timer / Clock: counts here and writes the time on a title once a second (only when it changes).

class TimerWidget : public ControlWidget {
public:
	enum Mode { Countdown, CountUp, Clock };

	TimerWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::Timer, c, parent)
	{
		display = bigLabel(this, 26);
		bodyLayout()->addWidget(display, 1);
		buttons = new QWidget(this);
		auto *row = new QHBoxLayout(buttons);
		row->setContentsMargins(0, 0, 0, 0);
		start = new QPushButton(buttons);
		start->setIcon(Icons::icon(Icons::Glyph::Play));
		auto *reset = new QPushButton(tr("Reset"), buttons);
		resetButton = reset;
		row->addWidget(start, 1);
		row->addWidget(reset, 1);
		bodyLayout()->addWidget(buttons);
		tick = new QTimer(this);
		tick->setInterval(100);
		connect(tick, &QTimer::timeout, this, [this] { updateDisplay(); });
		connect(start, &QPushButton::clicked, this, [this] {
			if (mode == Clock)
				return;
			if (running) {
				doneMs += clock.elapsed();
				running = false;
			}
			else {
				clock.start();
				running = true;
			}
			updateButtons();
			updateDisplay();
		});
		connect(reset, &QPushButton::clicked, this, [this] {
			running = false;
			doneMs = 0;
			ended = false;
			updateButtons();
			updateDisplay();
		});
		tick->start();
		setCaption(tr("Timer"));
		updateDisplay();
	}
	QSize defaultSize() const override { return {240, 140}; }
	QVector<DeckAction> deckActions() const override
	{
		if (mode == Clock)
			return {};
		return {{QStringLiteral("startpause"), tr("Start / Pause")}, {QStringLiteral("reset"), tr("Reset")}};
	}
	void deckPress(const QString &action) override
	{
		(action == QLatin1String("reset") ? resetButton : start)->click();
	}

protected:
	qint64 elapsed() const { return doneMs + (running ? clock.elapsed() : 0); }
	QString format(qint64 ms) const
	{
		const qint64 s = ms / 1000;
		if (hours || s >= 3600)
			return QStringLiteral("%1:%2:%3").arg(s / 3600, 2, 10, QLatin1Char('0')).arg(s / 60 % 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
		return QStringLiteral("%1:%2").arg(s / 60, 2, 10, QLatin1Char('0')).arg(s % 60, 2, 10, QLatin1Char('0'));
	}
	void updateButtons()
	{
		buttons->setVisible(mode != Clock); // the time of day only shows
		start->setIcon(Icons::icon(running ? Icons::Glyph::Pause : Icons::Glyph::Play));
	}
	void updateDisplay()
	{
		QString text;
		if (mode == Clock)
			text = QTime::currentTime().toString(hours ? QStringLiteral("HH:mm:ss") : QStringLiteral("HH:mm"));
		else if (mode == CountUp)
			text = format(elapsed());
		else {
			const qint64 left = std::max<qint64>(0, qint64(seconds) * 1000 - elapsed());
			text = format(left + 999); // 00:01 until the very end, like a clock counting down
			if (left == 0 && running) {
				running = false;
				doneMs = qint64(seconds) * 1000;
				updateButtons();
				if (!ended) {
					ended = true;
					Actions::run(connection, onEnd);
				}
			}
		}
		if (text != shown) {
			shown = text;
			display->setText(text);
			target.write(connection, text);
		}
	}
	void saveOwn(QJsonObject &o) const override
	{
		o[QStringLiteral("mode")] = int(mode);
		o[QStringLiteral("seconds")] = seconds;
		o[QStringLiteral("hours")] = hours;
		o[QStringLiteral("input")] = target.input.save();
		o[QStringLiteral("field")] = target.field;
		o[QStringLiteral("onEnd")] = Actions::save(onEnd);
	}
	void loadOwn(const QJsonObject &o) override
	{
		mode = Mode(std::clamp(o.value(QStringLiteral("mode")).toInt(), 0, 2));
		seconds = o.value(QStringLiteral("seconds")).toInt(300);
		hours = o.value(QStringLiteral("hours")).toBool();
		target.input = InputRef::load(o.value(QStringLiteral("input")));
		target.field = o.value(QStringLiteral("field")).toString();
		onEnd = Actions::load(o.value(QStringLiteral("onEnd")));
		updateButtons();
		shown.clear();
		updateDisplay();
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		auto *modeBox = new QComboBox(page);
		modeBox->addItems({tr("Countdown"), tr("Count up"), tr("Clock (time of day)")});
		modeBox->setCurrentIndex(mode);
		page->addRow(tr("Shows:"), modeBox, true);
		auto *mins = new QSpinBox(page);
		mins->setRange(0, 999);
		mins->setSuffix(tr(" min"));
		mins->setValue(seconds / 60);
		auto *secs = new QSpinBox(page);
		secs->setRange(0, 59);
		secs->setSuffix(tr(" s"));
		secs->setValue(seconds % 60);
		auto *dur = new QHBoxLayout;
		dur->addWidget(mins);
		dur->addWidget(secs);
		dur->addStretch();
		page->addRow(tr("Countdown from:"), dur);
		auto *withHours = new QCheckBox(tr("Show hours / seconds of the clock"), page);
		withHours->setChecked(hours);
		page->addField(withHours);
		page->addSpacing();
		QComboBox *inputBox = Pickers::input(connection, target.input, true, true, page);
		QComboBox *fieldBox = Pickers::field(connection, inputBox, target.field, page);
		page->addRow(tr("Write on title:"), inputBox);
		page->addRow(tr("Field:"), fieldBox);
		FormPage *ends = addPropertiesPage(tr("When it ends"));
		ends->addWide(pageIntro(tr("What obsMix does when the countdown reaches zero, in order."), ends));
		auto read = std::make_shared<std::function<QVector<ControllerAction>()>>();
		ends->addWide(Actions::editor(connection, onEnd, read.get(), ends));
		apply.push_back([this, modeBox, mins, secs, withHours, inputBox, fieldBox, read] {
			mode = Mode(modeBox->currentIndex());
			seconds = mins->value() * 60 + secs->value();
			hours = withHours->isChecked();
			target.input = Pickers::pickedInput(inputBox);
			target.field = target.input.isEmpty() ? QString() : Pickers::pickedField(fieldBox);
			onEnd = (*read)();
			running = false;
			doneMs = 0;
			ended = false;
			updateButtons();
			shown.clear();
			updateDisplay();
		});
	}
	InputRef tallyInput() const override { return target.input; }

private:
	QLabel *display;
	QWidget *buttons;
	QPushButton *start;
	QPushButton *resetButton;
	QTimer *tick;
	QElapsedTimer clock;
	Mode mode = Countdown;
	int seconds = 300;
	bool hours = false;
	bool running = false, ended = false;
	qint64 doneMs = 0;
	QString shown;
	Target target;
	QVector<ControllerAction> onEnd;
};

// ---- Text List: lines (one per lower third, lot, player...) put on a title, columns to fields.
// Looks like obsMix's List: dark rows, the one on the title marked.

class ListWidget : public ControlWidget {
public:
	ListWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::List, c, parent)
	{
		filter = new QLineEdit(this);
		filter->setPlaceholderText(tr("Find"));
		filter->setClearButtonEnabled(true);
		items = new QTreeWidget(this);
		items->setRootIsDecorated(false);
		items->setUniformRowHeights(true);
		items->setStyleSheet(QStringLiteral("QTreeWidget { background: #16181D; border: 1px solid #2A3138; }"
						    "QTreeWidget::item { padding: 3px 0; }"
						    "QTreeWidget::item:selected { background: #4B3A99; }"
						    "QHeaderView::section { background: #23262E; border: none; padding: 3px 6px; }"));
		auto *row = new QHBoxLayout;
		auto *prev = new QPushButton(this);
		prev->setIcon(Icons::icon(Icons::Glyph::Previous));
		auto *next = new QPushButton(this);
		next->setIcon(Icons::icon(Icons::Glyph::Next));
		auto *send = new QPushButton(tr("Send"), this);
		row->addWidget(prev);
		row->addWidget(next);
		row->addWidget(send, 1);
		bodyLayout()->addWidget(filter);
		bodyLayout()->addWidget(items, 1);
		bodyLayout()->addLayout(row);
		connect(filter, &QLineEdit::textChanged, this, [this] { applyFilter(); });
		connect(items, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem *item) { sendRow(items->indexOfTopLevelItem(item)); });
		connect(items, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem *item) {
			if (sendOnClick)
				sendRow(items->indexOfTopLevelItem(item));
		});
		connect(send, &QPushButton::clicked, this, [this] { sendRow(items->indexOfTopLevelItem(items->currentItem())); });
		connect(prev, &QPushButton::clicked, this, [this] { step(-1); });
		connect(next, &QPushButton::clicked, this, [this] { step(1); });
		setCaption(tr("Text List"));
		rebuild();
	}
	QSize defaultSize() const override { return {340, 320}; }
	QVector<DeckAction> deckActions() const override
	{
		return {{QStringLiteral("next"), tr("Next line")},
			{QStringLiteral("previous"), tr("Previous line")},
			{QStringLiteral("send"), tr("Send the chosen line")}};
	}
	void deckPress(const QString &action) override
	{
		if (action == QLatin1String("next"))
			step(1);
		else if (action == QLatin1String("previous"))
			step(-1);
		else
			sendRow(items->indexOfTopLevelItem(items->currentItem()));
	}

protected:
	QStringList columns(const QString &line) const
	{
		const QChar sep = line.contains(QLatin1Char('\t')) ? QLatin1Char('\t') : QLatin1Char(';');
		QStringList parts = line.split(sep);
		for (QString &p : parts)
			p = p.trimmed();
		return parts;
	}
	void rebuild()
	{
		items->clear();
		int most = 1;
		for (const QString &line : lines) {
			const QStringList parts = columns(line);
			most = std::max<int>(most, int(parts.size()));
			auto *item = new QTreeWidgetItem(items, parts);
			(void)item;
		}
		items->setColumnCount(most);
		QStringList heads;
		for (int i = 0; i < most; i++)
			heads << (i < fields.size() && !fields[i].isEmpty() ? QString(fields[i]).remove(QLatin1String(".Text"))
									    : QStringLiteral("%1").arg(i + 1));
		items->setHeaderLabels(heads);
		items->header()->setVisible(most > 1);
		items->header()->setStretchLastSection(true);
		markSent();
		applyFilter();
	}
	void applyFilter()
	{
		const QString t = filter->text().trimmed();
		for (int i = 0; i < items->topLevelItemCount(); i++) {
			QTreeWidgetItem *row = items->topLevelItem(i);
			bool match = t.isEmpty();
			for (int c = 0; !match && c < row->columnCount(); c++)
				match = row->text(c).contains(t, Qt::CaseInsensitive);
			row->setHidden(!match);
		}
	}
	// The row on the title: bold and green, like the item playing in obsMix's List.
	void markSent()
	{
		for (int i = 0; i < items->topLevelItemCount(); i++) {
			QTreeWidgetItem *row = items->topLevelItem(i);
			for (int c = 0; c < row->columnCount(); c++) {
				QFont f = row->font(c);
				f.setBold(i == sent);
				row->setFont(c, f);
				row->setForeground(c, i == sent ? QColor(0x4A, 0xDE, 0x80) : QColor(0xE7, 0xEA, 0xF0));
			}
		}
	}
	void sendRow(int index)
	{
		if (index < 0 || index >= lines.size() || input.isEmpty())
			return;
		const QStringList parts = columns(lines[index]);
		for (int c = 0; c < fields.size(); c++)
			if (!fields[c].isEmpty())
				connection->send(QStringLiteral("SetText"), {{QStringLiteral("Input"), input.apiValue(connection)},
									  {QStringLiteral("SelectedName"), fields[c]},
									  {QStringLiteral("Value"), parts.value(c)}});
		sent = index;
		items->setCurrentItem(items->topLevelItem(index));
		markSent();
		emit changed();
	}
	void step(int by)
	{
		int at = items->indexOfTopLevelItem(items->currentItem());
		at = at < 0 ? (by > 0 ? 0 : int(lines.size()) - 1) : at + by;
		while (at >= 0 && at < items->topLevelItemCount() && items->topLevelItem(at)->isHidden())
			at += by;
		if (at >= 0 && at < items->topLevelItemCount())
			sendRow(at);
	}
	void saveOwn(QJsonObject &o) const override
	{
		o[QStringLiteral("input")] = input.save();
		o[QStringLiteral("fields")] = QJsonArray::fromStringList(fields);
		o[QStringLiteral("lines")] = QJsonArray::fromStringList(lines);
		o[QStringLiteral("sendOnClick")] = sendOnClick;
		o[QStringLiteral("sent")] = sent;
	}
	void loadOwn(const QJsonObject &o) override
	{
		input = InputRef::load(o.value(QStringLiteral("input")));
		fields.clear();
		for (const QJsonValue &v : o.value(QStringLiteral("fields")).toArray())
			fields << v.toString();
		lines.clear();
		for (const QJsonValue &v : o.value(QStringLiteral("lines")).toArray())
			lines << v.toString();
		sendOnClick = o.value(QStringLiteral("sendOnClick")).toBool();
		sent = o.value(QStringLiteral("sent")).toInt(-1);
		rebuild();
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		QComboBox *inputBox = Pickers::input(connection, input, true, false, page);
		page->addRow(tr("Title:"), inputBox, true);
		auto *fieldsEdit = new QLineEdit(fields.join(QStringLiteral(", ")), page);
		auto *useAll = new QPushButton(tr("Use the title's fields"), page);
		auto *fl = new QHBoxLayout;
		fl->addWidget(fieldsEdit, 1);
		fl->addWidget(useAll);
		page->addRow(tr("Fields:"), fl);
		page->addNote(tr("Column 1 goes to the first field, column 2 to the second... (comma between them)."));
		connect(useAll, &QPushButton::clicked, page, [this, inputBox, fieldsEdit] {
			QStringList names;
			if (const ControllerInput *in = Pickers::pickedInput(inputBox).resolve(connection))
				for (const auto &[name, value] : in->texts)
					names << name;
			fieldsEdit->setText(names.join(QStringLiteral(", ")));
		});
		auto *text = new QPlainTextEdit(lines.join(QLatin1Char('\n')), page);
		text->setMinimumHeight(180);
		text->setStyleSheet(QStringLiteral("QPlainTextEdit { background: #1B1D23; border: 1px solid #4A5163; border-radius: 6px; }"));
		page->addRow(tr("Lines:"), text);
		page->addNote(tr("One line per item; columns split by Tab or \";\" (paste from a spreadsheet)."));
		auto *load = new QPushButton(tr("Load a text / CSV file..."), page);
		connect(load, &QPushButton::clicked, page, [page, text] {
			const QString path = QFileDialog::getOpenFileName(page, tr("Load lines"), QString(), tr("Text (*.txt *.csv *.tsv);;All (*)"));
			QFile f(path);
			if (!path.isEmpty() && f.open(QIODevice::ReadOnly))
				text->setPlainText(QString::fromUtf8(f.readAll()));
		});
		page->addField(load);
		auto *click = new QCheckBox(tr("Send with one click (otherwise double click, Send or the arrows)"), page);
		click->setChecked(sendOnClick);
		page->addField(click);
		apply.push_back([this, inputBox, fieldsEdit, text, click] {
			input = Pickers::pickedInput(inputBox);
			fields.clear();
			for (const QString &f : fieldsEdit->text().split(QLatin1Char(',')))
				fields << f.trimmed();
			while (!fields.isEmpty() && fields.last().isEmpty())
				fields.removeLast();
			lines.clear();
			for (const QString &l : text->toPlainText().split(QLatin1Char('\n')))
				if (!l.trimmed().isEmpty())
					lines << l;
			sendOnClick = click->isChecked();
			if (sent >= lines.size())
				sent = -1;
			rebuild();
		});
	}
	InputRef tallyInput() const override { return input; }

private:
	QLineEdit *filter;
	QTreeWidget *items;
	InputRef input;
	QStringList fields, lines;
	bool sendOnClick = false;
	int sent = -1;
};

} // namespace

ControlWidget *makeTimerWidget(Connection *c, QWidget *parent)
{
	return new TimerWidget(c, parent);
}
ControlWidget *makeListWidget(Connection *c, QWidget *parent)
{
	return new ListWidget(c, parent);
}

ControlWidget *ControlWidget::create(Kind kind, Connection *c, QWidget *parent)
{
	switch (kind) {
	case Kind::Button:
		return makeButtonWidget(c, parent);
	case Kind::Text:
		return makeTextWidget(c, parent);
	case Kind::Label:
		return makeLabelWidget(c, parent);
	case Kind::Score:
		return makeScoreWidget(c, parent);
	case Kind::Timer:
		return makeTimerWidget(c, parent);
	case Kind::Volume:
		return makeVolumeWidget(c, parent);
	case Kind::TBar:
		return makeTBarWidget(c, parent);
	case Kind::List:
		return makeListWidget(c, parent);
	case Kind::Inputs:
		return makeInputsWidget(c, parent);
	case Kind::MediaList:
		return makeMediaListWidget(c, parent);
	case Kind::Return:
		return makeReturnWidget(c, parent);
	}
	return nullptr;
}
