#include "RaffleWindow.hpp"

#include "Engine.hpp"
#include "RaffleSource.hpp"

#include <QButtonGroup>
#include <QCheckBox>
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
QLabel { color: #FFFFFF; }
QLabel#caption { color: #2DD4BF; font-weight: 700; }
QLabel#heading { font-size: 22px; font-weight: 800; }
QLabel#summary { font-size: 15px; font-weight: 700; }
QLabel#message { color: #FB923C; font-weight: 600; }
QLabel#onScreen { color: #C8D0D8; }
QCheckBox { color: #FFFFFF; }
QPushButton#mode { background: #2B3138; color: #C8D0D8; border: 1px solid #3A424B; padding: 6px 18px; font-weight: 700; }
QPushButton#mode:checked { background: #0F766E; color: #FFFFFF; border-color: #0F766E; }
QPushButton#draw { background: #EA580C; color: #FFFFFF; border: none; border-radius: 4px; font-size: 20px; font-weight: 800; min-height: 52px; }
QPushButton#draw:hover { background: #C2410C; }
QPushButton#draw:disabled { background: #5A3A2A; color: #B0A090; }
QPlainTextEdit { background: #15191D; color: #FFFFFF; border: 1px solid #3A424B; font-size: 14px; }
QSpinBox { min-width: 110px; }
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
	resize(900, 560);

	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(16, 14, 16, 14);
	l->setSpacing(10);

	// What is drawn: Numbers or Names.
	auto *top = new QHBoxLayout;
	auto *titles = new QVBoxLayout;
	titles->setSpacing(0);
	auto *caption = new QLabel(tr("SET UP THE RAFFLE"), this);
	caption->setObjectName("caption");
	heading = new QLabel(this);
	heading->setObjectName("heading");
	titles->addWidget(caption);
	titles->addWidget(heading);
	top->addLayout(titles);
	top->addStretch(1);
	numbersMode = new QPushButton(tr("Numbers"), this);
	namesMode = new QPushButton(tr("Names"), this);
	auto *modes = new QButtonGroup(this);
	for (QPushButton *b : {numbersMode, namesMode}) {
		b->setObjectName("mode");
		b->setCheckable(true);
		modes->addButton(b);
		top->addWidget(b);
	}
	top->setSpacing(0);
	l->addLayout(top);

	// Draw / Reset, and what happened.
	drawButton = new QPushButton(tr("Draw"), this);
	drawButton->setObjectName("draw");
	resetButton = new QPushButton(tr("Reset"), this);
	auto *buttons = new QHBoxLayout;
	buttons->addWidget(drawButton, 1);
	buttons->addWidget(resetButton);
	l->addLayout(buttons);
	summary = new QLabel(this);
	summary->setObjectName("summary");
	onScreen = new QLabel(this);
	onScreen->setObjectName("onScreen");
	message = new QLabel(this);
	message->setObjectName("message");
	message->setWordWrap(true);
	l->addWidget(summary);
	l->addWidget(onScreen);
	l->addWidget(message);

	noRepeat = new QCheckBox(tr("Don't repeat what was drawn"), this);
	l->addWidget(noRepeat);

	// Numbers: the range.
	numbersBox = new QWidget(this);
	auto *g = new QGridLayout(numbersBox);
	g->setContentsMargins(0, 4, 0, 0);
	start = new QSpinBox(numbersBox);
	end = new QSpinBox(numbersBox);
	for (QSpinBox *box : {start, end})
		box->setRange(0, RaffleSettings::MaxNumber);
	pad = new QCheckBox(tr("Show with two digits (07)"), numbersBox);
	g->addWidget(new QLabel(tr("Start"), numbersBox), 0, 0);
	g->addWidget(start, 0, 1);
	g->addWidget(new QLabel(tr("End"), numbersBox), 0, 2);
	g->addWidget(end, 0, 3);
	g->addWidget(pad, 1, 0, 1, 4);
	g->setColumnStretch(4, 1);
	l->addWidget(numbersBox);

	// Names: one per line.
	namesBox = new QWidget(this);
	auto *n = new QVBoxLayout(namesBox);
	n->setContentsMargins(0, 4, 0, 0);
	n->addWidget(new QLabel(tr("Names (one per line; drawn names leave the list when they don't repeat)"), namesBox));
	names = new QPlainTextEdit(namesBox);
	names->setPlaceholderText(tr("One name per line"));
	n->addWidget(names, 1);
	l->addWidget(namesBox, 1);
	l->addStretch(0);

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
	message->clear();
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
	onScreen->setText(running ? tr("On screen: drawing...")
				  : tr("On screen: %1").arg(s.result.isEmpty() ? QStringLiteral("--") : s.result));
	drawButton->setEnabled(!running);
	if (running) {
		drawTimer->start(RaffleSource::DrawMs + 100);
	} else if (message->text() == tr("Drawing...")) {
		message->setText(tr("Drawn: %1").arg(s.result));
	}
}
