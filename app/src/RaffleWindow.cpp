#include "RaffleWindow.hpp"
#include "AppWindow.hpp"

#include "Engine.hpp"
#include "RaffleSource.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QVBoxLayout>

namespace {

const char *Style = R"(
RaffleWindow { background: #23262E; }
QLabel { color: #FFFFFF; background: transparent; }
QWidget#box { background: transparent; }
QLabel#hint { color: #8B949E; }
QLabel#summary { color: #C8D0D8; }
QLabel#message { color: #FB923C; font-weight: 600; }
QCheckBox { color: #FFFFFF; background: transparent; }
QPushButton#mode { background: #2B3138; color: #C8D0D8; border: 1px solid #4A5163; padding: 5px 0; font-weight: 700; }
QPushButton#mode:checked { background: #0F766E; color: #FFFFFF; border-color: #0F766E; }
QPushButton#draw { background: #EA580C; color: #FFFFFF; border: none; border-radius: 4px; font-size: 17px; font-weight: 800; min-height: 40px; }
QPushButton#draw:hover { background: #C2410C; }
QPushButton#draw:disabled { background: #5A3A2A; color: #B0A090; }
QPushButton#reset { background: #991B1B; color: #FFFFFF; border: none; border-radius: 4px; font-weight: 700; min-height: 40px; padding: 0 14px; }
QPushButton#reset:hover { background: #7F1D1D; }
QPlainTextEdit { background: #15191D; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 4px; }
QSpinBox { background: #15191D; color: #FFFFFF; border: 1px solid #4A5163; border-radius: 4px; min-height: 26px; min-width: 80px; }
)";

} // namespace

void RaffleWindow::showFor(Engine *engine, Input *input, QWidget *parent)
{
	if (!input || input->type != InputType::Raffle)
		return;
	for (RaffleWindow *w : parent->findChildren<RaffleWindow *>()) {
		if (w->inputId == input->id) {
			AppWindow::show(w);
			return;
		}
	}
	auto *w = new RaffleWindow(engine, input, parent);
	AppWindow::show(w);
}

RaffleWindow::RaffleWindow(Engine *engine_, Input *in, QWidget *parent)
	: QWidget(parent, Qt::Window), engine(engine_), inputId(in->id)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(in->name);
	setStyleSheet(QString::fromLatin1(Style));

	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(10, 10, 10, 10);
	l->setSpacing(8);
	l->setSizeConstraint(QLayout::SetMinimumSize);

	// Numbers or Names.
	numbersMode = new QPushButton(tr("Numbers"), this);
	namesMode = new QPushButton(tr("Names"), this);
	auto *modes = new QButtonGroup(this);
	auto *modeRow = new QHBoxLayout;
	modeRow->setSpacing(0);
	for (QPushButton *b : {numbersMode, namesMode}) {
		b->setObjectName("mode");
		b->setCheckable(true);
		modes->addButton(b);
		modeRow->addWidget(b, 1);
	}
	l->addLayout(modeRow);

	// How it shows: the value shuffling, or a wheel (and how long it spins).
	shuffleStyle = new QPushButton(tr("Shuffle"), this);
	wheelStyle = new QPushButton(tr("Wheel"), this);
	auto *styles = new QButtonGroup(this);
	auto *styleRow = new QHBoxLayout;
	styleRow->setSpacing(0);
	for (QPushButton *b : {shuffleStyle, wheelStyle}) {
		b->setObjectName("mode");
		b->setCheckable(true);
		styles->addButton(b);
		styleRow->addWidget(b, 1);
	}
	spin = new QComboBox(this);
	for (int seconds : {5, 8, 12})
		spin->addItem(tr("Spin %1 s").arg(seconds), seconds);
	styleRow->addSpacing(6);
	styleRow->addWidget(spin);
	l->addLayout(styleRow);

	// The range...
	numbersBox = new QWidget(this);
	numbersBox->setObjectName("box");
	auto *g = new QHBoxLayout(numbersBox);
	g->setContentsMargins(0, 0, 0, 0);
	g->setSpacing(6);
	start = new QSpinBox(numbersBox);
	end = new QSpinBox(numbersBox);
	for (QSpinBox *box : {start, end})
		box->setRange(0, RaffleSettings::MaxNumber);
	pad = new QCheckBox(tr("2 digits"), numbersBox);
	g->addWidget(new QLabel(tr("From"), numbersBox));
	g->addWidget(start, 1);
	g->addWidget(new QLabel(tr("to"), numbersBox));
	g->addWidget(end, 1);
	g->addSpacing(4);
	g->addWidget(pad);
	l->addWidget(numbersBox);

	// ...or the names, one per line (upper case on their own).
	namesBox = new QWidget(this);
	namesBox->setObjectName("box");
	auto *n = new QVBoxLayout(namesBox);
	n->setContentsMargins(0, 0, 0, 0);
	names = new QPlainTextEdit(namesBox);
	names->setPlaceholderText(tr("One name per line"));
	names->setMinimumHeight(140);
	n->addWidget(names, 1);
	l->addWidget(namesBox, 1);

	noRepeat = new QCheckBox(tr("Don't repeat what was drawn"), this);
	l->addWidget(noRepeat);

	// How many are left and the numbers drawn; what happened.
	summary = new QLabel(this);
	summary->setObjectName("summary");
	summary->setWordWrap(true);
	l->addWidget(summary);
	message = new QLabel(this);
	message->setObjectName("message");
	message->setWordWrap(true);
	message->hide();
	l->addWidget(message);

	drawButton = new QPushButton(tr("Draw"), this);
	drawButton->setObjectName("draw");
	resetButton = new QPushButton(tr("Reset"), this);
	resetButton->setObjectName("reset");
	auto *buttons = new QHBoxLayout;
	buttons->setSpacing(6);
	buttons->addWidget(drawButton, 1);
	buttons->addWidget(resetButton);
	l->addLayout(buttons);
	setFixedWidth(360);

	namesTimer = new QTimer(this);
	namesTimer->setSingleShot(true);
	namesTimer->setInterval(400);
	drawTimer = new QTimer(this);
	drawTimer->setSingleShot(true);
	connect(namesTimer, &QTimer::timeout, this, &RaffleWindow::saveNames);
	connect(drawTimer, &QTimer::timeout, this, &RaffleWindow::refreshState);

	// Another mode starts over (only when it really changes).
	auto modeClicked = [this](RaffleSettings::Mode mode) {
		Input *in = input();
		if (!in || engine->raffle(in).mode == mode)
			return;
		apply(true);
		if (mode == RaffleSettings::Mode::Names)
			names->setFocus();
	};
	connect(numbersMode, &QPushButton::clicked, this, [modeClicked] { modeClicked(RaffleSettings::Mode::Numbers); });
	connect(namesMode, &QPushButton::clicked, this, [modeClicked] { modeClicked(RaffleSettings::Mode::Names); });
	connect(drawButton, &QPushButton::clicked, this, &RaffleWindow::draw);
	connect(resetButton, &QPushButton::clicked, this, [this] {
		if (Input *in = input()) {
			engine->raffleReset(in);
			showMessage(tr("The raffle screen was reset."));
		}
	});
	// A new range starts over (what was drawn belonged to the old one).
	for (QSpinBox *box : {start, end})
		connect(box, &QSpinBox::valueChanged, this, [this] { apply(true); });
	connect(pad, &QCheckBox::toggled, this, [this] { apply(false); });
	connect(noRepeat, &QCheckBox::toggled, this, [this] { apply(false); });
	connect(shuffleStyle, &QPushButton::clicked, this, [this] { apply(false); });
	connect(wheelStyle, &QPushButton::clicked, this, [this] { apply(false); });
	connect(spin, &QComboBox::currentIndexChanged, this, [this] { apply(false); });
	connect(names, &QPlainTextEdit::textChanged, this, [this] {
		if (updating)
			return;
		// Upper case as it is typed, the cursor where it was.
		const QString text = names->toPlainText();
		const QString upper = text.toUpper();
		if (upper != text) {
			QTextCursor cursor = names->textCursor();
			const int position = cursor.position(), anchor = cursor.anchor();
			updating = true;
			names->setPlainText(upper);
			cursor = names->textCursor();
			cursor.setPosition(anchor);
			cursor.setPosition(position, QTextCursor::KeepAnchor);
			names->setTextCursor(cursor);
			updating = false;
		}
		namesTimer->start();
	});

	connect(engine, &Engine::raffleChanged, this, [this](Input *changed) {
		if (changed && changed->id == inputId && !updating)
			load();
	});
	connect(engine, &Engine::inputAboutToBeRemoved, this, [this](Input *removed) {
		if (removed && removed->id == inputId)
			close();
	});
	load();
}

Input *RaffleWindow::input() const
{
	return engine->findInput(inputId);
}

void RaffleWindow::load()
{
	Input *in = input();
	if (!in)
		return;
	const RaffleSettings s = engine->raffle(in);
	updating = true;
	const bool namesShown = s.mode == RaffleSettings::Mode::Names;
	numbersMode->setChecked(!namesShown);
	namesMode->setChecked(namesShown);
	// Another mode: the window takes the size of what it shows now (only then: a list made taller stays so).
	const bool modeChanged = namesBox->isHidden() == namesShown;
	numbersBox->setVisible(!namesShown);
	namesBox->setVisible(namesShown);
	if (modeChanged)
		QTimer::singleShot(0, this, [this] { resize(width(), minimumSizeHint().height()); });
	noRepeat->setChecked(s.noRepeat);
	const bool wheel = s.style == RaffleSettings::Style::Wheel;
	shuffleStyle->setChecked(!wheel);
	wheelStyle->setChecked(wheel);
	spin->setVisible(wheel);
	const int spinIndex = spin->findData(s.spinSeconds);
	spin->setCurrentIndex(spinIndex >= 0 ? spinIndex : 1);
	start->setValue(s.min);
	end->setValue(s.max);
	pad->setChecked(s.pad);
	// The text being typed stays as it is (only a draw or another window changes the list).
	const QString text = s.names.join(QLatin1Char('\n'));
	if (Raffle::namesFromText(names->toPlainText()) != s.names && !namesTimer->isActive())
		names->setPlainText(text);
	updating = false;
	refreshState();
}

void RaffleWindow::apply(bool reset)
{
	Input *in = input();
	if (!in || updating)
		return;
	namesTimer->stop();
	RaffleSettings s = engine->raffle(in);
	s.mode = namesMode->isChecked() ? RaffleSettings::Mode::Names : RaffleSettings::Mode::Numbers;
	s.noRepeat = noRepeat->isChecked();
	s.style = wheelStyle->isChecked() ? RaffleSettings::Style::Wheel : RaffleSettings::Style::Shuffle;
	s.spinSeconds = spin->currentData().toInt();
	s.min = start->value();
	s.max = end->value();
	s.pad = pad->isChecked();
	s.names = Raffle::namesFromText(names->toPlainText());
	updating = true;
	if (reset) {
		s.reset();
		RaffleSource::stop(in->source);
	}
	engine->setRaffle(in, s);
	updating = false;
	showMessage(QString());
	load();
}

void RaffleWindow::saveNames()
{
	Input *in = input();
	if (!in)
		return;
	namesTimer->stop();
	RaffleSettings s = engine->raffle(in);
	const QStringList typed = Raffle::namesFromText(names->toPlainText());
	if (typed == s.names)
		return;
	s.names = typed;
	updating = true;
	engine->setRaffle(in, s);
	updating = false;
	refreshState();
}

void RaffleWindow::draw()
{
	Input *in = input();
	if (!in)
		return;
	if (namesTimer->isActive())
		saveNames();
	QString problem;
	if (engine->raffleDraw(in, &problem))
		showMessage(tr("Drawing..."));
	else
		showMessage(problem);
	load(); // a drawn name leaves the list
}

void RaffleWindow::showMessage(const QString &text)
{
	message->setText(text);
	message->setVisible(!text.isEmpty());
}

void RaffleWindow::refreshState()
{
	Input *in = input();
	if (!in)
		return;
	const RaffleSettings s = engine->raffle(in);
	const int left = s.available();
	const bool running = engine->raffleDrawing(in);
	QString text;
	if (s.mode == RaffleSettings::Mode::Names) {
		text = tr("%n name(s)", nullptr, int(s.names.size()));
	} else if (left < 0) {
		text = tr("Check the range: From must not be after To.");
	} else {
		text = s.noRepeat ? tr("%n left", nullptr, left) : tr("%n number(s)", nullptr, s.max - s.min + 1);
		QStringList numbers;
		for (int number : s.history)
			numbers << s.format(number);
		if (running && !numbers.isEmpty())
			numbers.removeLast(); // the winner shows here when the screen lands on it, not before
		if (!numbers.isEmpty())
			text += QStringLiteral(" · ") + tr("Drawn: %1").arg(numbers.join(QLatin1Char(' ')));
	}
	if (s.style == RaffleSettings::Style::Wheel && left > RaffleSettings::MaxWheel)
		text += QStringLiteral(" · ") + tr("the wheel takes up to %1").arg(RaffleSettings::MaxWheel);
	summary->setText(text);
	drawButton->setEnabled(!running);
	if (running) {
		drawTimer->start(RaffleSource::DrawMs + 100);
	} else if (message->text() == tr("Drawing...")) {
		showMessage(tr("Winner: %1").arg(s.result));
	}
}
