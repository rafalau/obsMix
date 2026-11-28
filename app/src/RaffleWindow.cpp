#include "RaffleWindow.hpp"

#include "Engine.hpp"
#include "RaffleSource.hpp"

#include <QButtonGroup>
#include <QCheckBox>
#include <QFrame>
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
RaffleWindow { background: #1F2328; }
QLabel { color: #FFFFFF; background: transparent; }
QWidget#box { background: transparent; }
QLabel#caption { color: #2DD4BF; font-weight: 700; letter-spacing: 1px; }
QLabel#heading { font-size: 22px; font-weight: 800; }
QLabel#section { color: #8B949E; font-weight: 700; letter-spacing: 1px; }
QLabel#field { color: #C8D0D8; font-weight: 600; }
QLabel#hint { color: #8B949E; }
QLabel#value { background: #15191D; border: 1px solid #3A424B; border-radius: 6px; font-size: 64px; font-weight: 900; padding: 6px; }
QLabel#summary { font-size: 15px; font-weight: 700; }
QLabel#drawn { color: #C8D0D8; }
QLabel#message { color: #FB923C; font-weight: 600; }
QFrame#card { background: #262C33; border: 1px solid #333B44; border-radius: 8px; }
QFrame#line { background: #333B44; max-height: 1px; border: none; }
QCheckBox { color: #FFFFFF; spacing: 8px; background: transparent; }
QPushButton#mode { background: #2B3138; color: #C8D0D8; border: 1px solid #3A424B; padding: 7px 22px; font-weight: 700; }
QPushButton#mode:checked { background: #0F766E; color: #FFFFFF; border-color: #0F766E; }
QPushButton#draw { background: #EA580C; color: #FFFFFF; border: none; border-radius: 6px; font-size: 22px; font-weight: 800; min-height: 64px; }
QPushButton#draw:hover { background: #C2410C; }
QPushButton#draw:disabled { background: #5A3A2A; color: #B0A090; }
QPushButton#reset { background: #2B3138; color: #FFFFFF; border: 1px solid #3A424B; border-radius: 6px; font-weight: 700; min-height: 36px; }
QPushButton#reset:hover { background: #353D46; }
QPlainTextEdit { background: #15191D; color: #FFFFFF; border: 1px solid #3A424B; border-radius: 4px; font-size: 15px; padding: 4px; }
QSpinBox { background: #15191D; color: #FFFFFF; border: 1px solid #3A424B; border-radius: 4px; font-size: 20px; font-weight: 700; min-height: 40px; min-width: 130px; padding: 0 6px; }
)";

} // namespace

void RaffleWindow::showFor(Engine *engine, Input *input, QWidget *parent)
{
	if (!input || input->type != InputType::Raffle)
		return;
	for (RaffleWindow *w : parent->findChildren<RaffleWindow *>()) {
		if (w->inputId == input->id) {
			w->show();
			w->raise();
			w->activateWindow();
			return;
		}
	}
	auto *w = new RaffleWindow(engine, input, parent);
	w->show();
}

RaffleWindow::RaffleWindow(Engine *engine_, Input *in, QWidget *parent)
	: QWidget(parent, Qt::Window), engine(engine_), inputId(in->id)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(in->name);
	setStyleSheet(QString::fromLatin1(Style));
	resize(920, 580);

	setMinimumSize(760, 480);

	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(18, 14, 18, 18);
	l->setSpacing(14);
	auto label = [](const QString &text, const char *name, QWidget *parent) {
		auto *lb = new QLabel(text, parent);
		lb->setObjectName(name);
		return lb;
	};
	auto card = [this] {
		auto *f = new QFrame(this);
		f->setObjectName("card");
		return f;
	};

	// Header: what is drawn, Numbers or Names.
	auto *top = new QHBoxLayout;
	auto *titles = new QVBoxLayout;
	titles->setSpacing(0);
	titles->addWidget(label(tr("SET UP THE RAFFLE"), "caption", this));
	heading = label(QString(), "heading", this);
	titles->addWidget(heading);
	top->addLayout(titles);
	top->addStretch(1);
	numbersMode = new QPushButton(tr("Numbers"), this);
	namesMode = new QPushButton(tr("Names"), this);
	auto *modes = new QButtonGroup(this);
	auto *modeRow = new QHBoxLayout;
	modeRow->setSpacing(0);
	for (QPushButton *b : {numbersMode, namesMode}) {
		b->setObjectName("mode");
		b->setCheckable(true);
		b->setCursor(Qt::PointingHandCursor);
		modes->addButton(b);
		modeRow->addWidget(b);
	}
	top->addLayout(modeRow);
	l->addLayout(top);

	auto *body = new QHBoxLayout;
	body->setSpacing(14);
	l->addLayout(body, 1);

	// Left: the set-up (the range or the names, and the options).
	QFrame *setup = card();
	auto *left = new QVBoxLayout(setup);
	left->setContentsMargins(16, 14, 16, 14);
	left->setSpacing(10);
	section = label(QString(), "section", setup);
	left->addWidget(section);

	numbersBox = new QWidget(setup);
	numbersBox->setObjectName("box");
	auto *g = new QGridLayout(numbersBox);
	g->setContentsMargins(0, 0, 0, 0);
	g->setHorizontalSpacing(14);
	g->setVerticalSpacing(4);
	start = new QSpinBox(numbersBox);
	end = new QSpinBox(numbersBox);
	for (QSpinBox *box : {start, end}) {
		box->setRange(0, RaffleSettings::MaxNumber);
		box->setAlignment(Qt::AlignCenter);
	}
	g->addWidget(label(tr("Start"), "field", numbersBox), 0, 0);
	g->addWidget(label(tr("End"), "field", numbersBox), 0, 1);
	g->addWidget(start, 1, 0);
	g->addWidget(end, 1, 1);
	g->setColumnStretch(2, 1);
	pad = new QCheckBox(tr("Show with two digits (07)"), numbersBox);
	g->addWidget(pad, 2, 0, 1, 3);
	g->setRowMinimumHeight(2, 36);
	left->addWidget(numbersBox);

	namesBox = new QWidget(setup);
	namesBox->setObjectName("box");
	auto *n = new QVBoxLayout(namesBox);
	n->setContentsMargins(0, 0, 0, 0);
	n->setSpacing(6);
	names = new QPlainTextEdit(namesBox);
	names->setPlaceholderText(tr("One name per line"));
	n->addWidget(names, 1);
	n->addWidget(label(tr("Upper case on its own. With \"Don't repeat\", a drawn name leaves the list."), "hint", namesBox));
	left->addWidget(namesBox, 1);
	left->addStretch(0);

	auto *line = new QFrame(setup);
	line->setObjectName("line");
	left->addWidget(line);
	noRepeat = new QCheckBox(tr("Don't repeat what was drawn"), setup);
	left->addWidget(noRepeat);
	body->addWidget(setup, 3);

	// Right: what is on screen, how many are left, Draw / Reset.
	QFrame *air = card();
	air->setMinimumWidth(300);
	auto *right = new QVBoxLayout(air);
	right->setContentsMargins(16, 14, 16, 16);
	right->setSpacing(8);
	right->addWidget(label(tr("ON SCREEN"), "section", air));
	onScreen = label(QString(), "value", air);
	onScreen->setAlignment(Qt::AlignCenter);
	onScreen->setMinimumHeight(110);
	onScreen->setWordWrap(true);
	right->addWidget(onScreen);
	summary = label(QString(), "summary", air);
	summary->setAlignment(Qt::AlignCenter);
	summary->setWordWrap(true);
	right->addWidget(summary);
	drawn = label(QString(), "drawn", air);
	drawn->setAlignment(Qt::AlignCenter);
	drawn->setWordWrap(true);
	right->addWidget(drawn);
	message = label(QString(), "message", air);
	message->setAlignment(Qt::AlignCenter);
	message->setWordWrap(true);
	right->addWidget(message);
	message->hide();
	right->addStretch(1);
	drawButton = new QPushButton(tr("Draw"), air);
	drawButton->setObjectName("draw");
	drawButton->setCursor(Qt::PointingHandCursor);
	resetButton = new QPushButton(tr("Reset"), air);
	resetButton->setObjectName("reset");
	resetButton->setCursor(Qt::PointingHandCursor);
	right->addWidget(drawButton);
	right->addWidget(resetButton);
	body->addWidget(air, 2);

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
	heading->setText(namesShown ? tr("Names") : tr("Numbers"));
	section->setText(namesShown ? tr("NAMES") : tr("RANGE"));
	numbersBox->setVisible(!namesShown);
	namesBox->setVisible(namesShown);
	noRepeat->setChecked(s.noRepeat);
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
	if (s.mode == RaffleSettings::Mode::Names) {
		summary->setText(tr("%n name(s)", nullptr, int(s.names.size())));
	} else if (left < 0) {
		summary->setText(tr("Check the range: Start must not be after End."));
	} else {
		QString text = tr("Range: %1 to %2").arg(s.format(s.min), s.format(s.max));
		if (s.noRepeat)
			text += QStringLiteral("  ·  ") + tr("%n left", nullptr, left);
		summary->setText(text);
	}
	const bool running = engine->raffleDrawing(in);
	onScreen->setText(running ? QStringLiteral("…") : s.result.isEmpty() ? QStringLiteral("--") : s.result);
	// Long names in a smaller size, so they fit the box.
	const int length = int(onScreen->text().size());
	onScreen->setStyleSheet(length > 14 ? QStringLiteral("QLabel#value { font-size: 26px; }")
			     : length > 6 ? QStringLiteral("QLabel#value { font-size: 40px; }")
					  : QString());
	QStringList numbers;
	if (s.mode == RaffleSettings::Mode::Numbers)
		for (int number : s.history)
			numbers << s.format(number);
	if (running && !numbers.isEmpty())
		numbers.removeLast(); // the winner shows here when the screen lands on it, not before
	drawn->setVisible(!numbers.isEmpty());
	drawn->setText(tr("Drawn: %1").arg(numbers.join(QStringLiteral(" · "))));
	drawButton->setEnabled(!running);
	if (running) {
		drawTimer->start(RaffleSource::DrawMs + 100);
	} else if (message->text() == tr("Drawing...")) {
		showMessage(tr("Winner: %1").arg(s.result));
	}
}
