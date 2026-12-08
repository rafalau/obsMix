#include "ShortcutEditor.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"
#include "FunctionPicker.hpp"
#include "Shortcuts.hpp"
#include "ShortcutsLook.hpp"
#include "Widgets.hpp"

#include <QButtonGroup>
#include <QComboBox>
#include <QDialog>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <functional>

using namespace ShortcutsLook;

namespace {

class TriggerCard : public QPushButton {
public:
	std::function<void()> onChange; // another key, or it was let go

	TriggerCard(Shortcuts *shortcuts, const ShortcutTrigger &start, QWidget *parent) : QPushButton(parent), shortcuts(shortcuts)
	{
		trigger = start;
		setObjectName(QStringLiteral("trigger"));
		setCheckable(true);
		setFocusPolicy(Qt::StrongFocus);
		setMinimumHeight(84);
		setCursor(Qt::PointingHandCursor);
		auto *l = new QHBoxLayout(this);
		l->setContentsMargins(18, 12, 18, 12);
		l->setSpacing(16);
		icon = transparentLabel(QString(), "triggerIcon", this);
		l->addWidget(icon);
		auto *texts = new QVBoxLayout;
		texts->setSpacing(3);
		title = transparentLabel(QString(), "triggerTitle", this);
		title->setWordWrap(true);
		detail = transparentLabel(QString(), "triggerDetail", this);
		texts->addStretch();
		texts->addWidget(title);
		texts->addWidget(detail);
		texts->addStretch();
		l->addLayout(texts, 1);
		state = transparentLabel(QString(), "triggerState", this);
		state->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
		l->addWidget(state);
		connect(this, &QPushButton::toggled, this, [this](bool on) {
			this->shortcuts->setLearning(on);
			this->shortcuts->setDeckFinding(on);
			refresh();
		});
		connect(shortcuts, &Shortcuts::learned, this, [this](const MidiInput::Message &m) {
			if (!isChecked())
				return;
			clearTrigger();
			trigger.midiPort = m.port;
			trigger.midiKind = m.kind;
			trigger.midiChannel = m.channel;
			trigger.midiNumber = m.number;
			released = Shortcuts::isRelease(m);
			changed();
		});
		connect(shortcuts, &Shortcuts::deckFound, this, [this](const QString &key, const QString &label, bool letGo) {
			if (!isChecked())
				return;
			clearTrigger();
			trigger.deckKey = key;
			trigger.deckLabel = label;
			released = letGo;
			changed();
		});
		refresh();
	}

	~TriggerCard() override { stop(); }

	const ShortcutTrigger &value() const { return trigger; }
	bool wasReleased() const { return released; } // the last thing that came in was its release
	bool empty() const { return trigger.empty(); }
	bool deck() const { return !trigger.deckKey.isEmpty(); }
	void stop() { setChecked(false); }
	void listen()
	{
		setFocus();
		setChecked(true);
	}

protected:
	bool event(QEvent *e) override
	{
		// While listening, every key is the shortcut's: Tab, Enter, Esc and Space too.
		if (isChecked() && (e->type() == QEvent::KeyPress || e->type() == QEvent::KeyRelease)) {
			auto *k = static_cast<QKeyEvent *>(e);
			const int key = k->key();
			const bool modifier = key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt ||
					      key == Qt::Key_Meta || key == Qt::Key_unknown;
			if (!k->isAutoRepeat() && !modifier) {
				if (e->type() == QEvent::KeyPress) {
					clearTrigger();
					trigger.key = QKeySequence(k->keyCombination());
					released = false;
					pressedKey = key;
					changed();
				} else if (key == pressedKey) {
					released = true;
					changed();
				}
			}
			e->accept();
			return true;
		}
		return QPushButton::event(e);
	}

	void focusOutEvent(QFocusEvent *e) override
	{
		stop();
		QPushButton::focusOutEvent(e);
	}

private:
	void clearTrigger() { trigger = ShortcutTrigger(); }

	void changed()
	{
		refresh();
		if (onChange)
			onChange();
	}

	void refresh()
	{
		const Look look = lookOf(trigger);
		const bool listening = isChecked();
		const QColor colour = listening ? QColor(0xB9, 0xA8, 0xFF) : QColor(0xA3, 0xAB, 0xBA);
		if (look.source == Source::None) {
			icon->setPixmap(sourcePixmap({Source::Keyboard, Source::Midi, Source::Deck}, colour));
			title->setText(listening ? tr("Listening... press a key, a MIDI button or a Stream Deck key")
						 : tr("Click here, then press a key, a MIDI button or a Stream Deck key"));
			detail->setText(listening ? tr("Click here again to stop listening.")
						  : tr("Keyboard, MIDI controller or a Stream Deck key with the obsMix Shortcut action."));
			state->clear();
		} else {
			icon->setPixmap(sourcePixmap({look.source}, colour));
			title->setText(look.title);
			detail->setText(look.detail);
			state->setText(listening ? tr("Listening...\npress another to replace it") : tr("Click to change"));
		}
	}

	Shortcuts *shortcuts;
	ShortcutTrigger trigger;
	bool released = false;
	int pressedKey = 0;
	QLabel *icon = nullptr, *title = nullptr, *detail = nullptr, *state = nullptr;
};

// A checkable card: picture on the left, a title and a line under it.
class ShortcutEditor : public QDialog {
public:
	ShortcutEditor(Engine *engine, Shortcuts *shortcuts, const Shortcut &start, bool adding, QWidget *parent)
		: QDialog(parent), shortcuts(shortcuts)
	{
		setWindowTitle(adding ? tr("New shortcut") : tr("Edit shortcut"));
		setStyleSheet(windowStyle());
		auto *root = new QVBoxLayout(this);
		root->setContentsMargins(0, 0, 0, 0);
		root->setSpacing(0);

		auto *header = new QWidget(this);
		header->setObjectName(QStringLiteral("header"));
		header->setAttribute(Qt::WA_StyledBackground);
		auto *hl = new QVBoxLayout(header);
		hl->setContentsMargins(24, 14, 24, 14);
		hl->setSpacing(2);
		auto *heading = new QLabel(windowTitle(), header);
		heading->setObjectName(QStringLiteral("title"));
		hl->addWidget(heading);
		auto *sub = new QLabel(tr("A key, a MIDI button or a Stream Deck key runs a function of obsMix."), header);
		sub->setObjectName(QStringLiteral("subtitle"));
		hl->addWidget(sub);
		root->addWidget(header);

		auto *scroll = new QScrollArea(this);
		scroll->setObjectName(QStringLiteral("scroll"));
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		auto *body = new QWidget(scroll);
		body->setObjectName(QStringLiteral("body"));
		auto *bl = new QVBoxLayout(body);
		bl->setContentsMargins(24, 20, 24, 20);
		bl->setSpacing(10);
		scroll->setWidget(body);
		root->addWidget(scroll, 1);

		// 1 When I use
		bl->addWidget(stepHeading(1, tr("When I use"), body));
		onRelease = start.onRelease;
		cardsLayout = new QVBoxLayout;
		cardsLayout->setSpacing(8);
		bl->addLayout(cardsLayout);
		const QVector<ShortcutTrigger> given = start.triggers();
		addCard(given.value(0), body);
		for (const ShortcutTrigger &t : given.mid(1))
			addCard(t, body);
		another = button(QStringLiteral("+  ") + tr("Add another key"), "chip", body);
		bl->addWidget(another, 0, Qt::AlignLeft);
		connect(another, &QPushButton::clicked, this, [this, body] {
			TriggerCard *card = addCard({}, body);
			sync();
			QTimer::singleShot(0, card, [card] { card->listen(); });
		});
		whenRow = new QWidget(body);
		whenRow->setObjectName(QStringLiteral("row"));
		auto *wl = new QHBoxLayout(whenRow);
		wl->setContentsMargins(0, 2, 0, 0);
		wl->setSpacing(14);
		auto *segments = new QFrame(whenRow);
		segments->setObjectName(QStringLiteral("segments"));
		auto *sl = new QHBoxLayout(segments);
		sl->setContentsMargins(3, 3, 3, 3);
		sl->setSpacing(2);
		press = button(tr("On press"), "segment", segments);
		release = button(tr("On release"), "segment", segments);
		for (QPushButton *b : {press, release}) {
			b->setCheckable(true);
			sl->addWidget(b);
		}
		auto *group = new QButtonGroup(this);
		group->addButton(press);
		group->addButton(release);
		wl->addWidget(segments);
		whenHint = new QLabel(whenRow);
		whenHint->setObjectName(QStringLiteral("hint"));
		whenHint->setWordWrap(true);
		wl->addWidget(whenHint, 1);
		bl->addWidget(whenRow);
		connect(press, &QPushButton::clicked, this, [this] {
			onRelease = false;
			sync();
		});
		connect(release, &QPushButton::clicked, this, [this] {
			onRelease = true;
			sync();
		});

		// 2 obsMix does
		bl->addSpacing(14);
		bl->addWidget(stepHeading(2, tr("obsMix does"), body));
		auto *chips = new QHBoxLayout;
		chips->setSpacing(8);
		for (const char *name : {"Cut", "Fade", "PreviewInput", "OverlayInput1", "AudioOn", "AudioOff", "StartStopRecording"}) {
			auto *chip = button(QLatin1String(name), "chip", body);
			chip->setCheckable(true);
			chips->addWidget(chip);
			quick.push_back(chip);
			connect(chip, &QPushButton::clicked, this, [this, chip] { function->setFunction(chip->text()); });
		}
		chips->addStretch();
		bl->addLayout(chips);
		function = new FunctionPicker(start.function, body);
		function->setMinimumHeight(180);
		function->setMaximumHeight(210);
		bl->addWidget(function);
		does = new QLabel(body);
		does->setObjectName(QStringLiteral("does"));
		does->setWordWrap(true);
		does->setTextFormat(Qt::RichText);
		bl->addWidget(does);

		// 3 On
		bl->addSpacing(14);
		bl->addWidget(stepHeading(3, tr("On"), body));
		grid = new QGridLayout;
		grid->setHorizontalSpacing(12);
		grid->setVerticalSpacing(4);
		inputLabelWidget = fieldLabel(tr("Input"), body);
		grid->addWidget(inputLabelWidget, 0, 0);
		input = new QComboBox(body);
		input->addItem(tr("(none)"), QString());
		input->addItem(tr("Preview"), QStringLiteral("0"));
		input->addItem(tr("Output"), QStringLiteral("-1"));
		for (const auto &in : engine->inputs())
			input->addItem(QStringLiteral("%1 · %2").arg(engine->numberText(in.get())).arg(in->name), in->key);
		input->setCurrentIndex(std::max(0, input->findData(start.input)));
		grid->addWidget(input, 1, 0);
		valueLabel = fieldLabel(tr("Value"), body);
		grid->addWidget(valueLabel, 0, 1);
		value = new ValueEdit(start.value, body);
		grid->addWidget(value, 1, 1);
		grid->addWidget(fieldLabel(tr("Note (optional)"), body), 0, 2);
		description = new QLineEdit(start.description, body);
		description->setPlaceholderText(tr("To find it in the list"));
		grid->addWidget(description, 1, 2);
		grid->setColumnStretch(0, 3);
		grid->setColumnStretch(1, 2);
		grid->setColumnStretch(2, 3);
		bl->addLayout(grid);

		// The Stream Deck key shows
		deckSection = new QWidget(body);
		deckSection->setObjectName(QStringLiteral("row"));
		auto *dl = new QVBoxLayout(deckSection);
		dl->setContentsMargins(0, 14, 0, 0);
		dl->setSpacing(10);
		dl->addWidget(stepHeading(0, tr("The Stream Deck key shows"), deckSection));
		auto *cards = new QHBoxLayout;
		cards->setSpacing(12);
		showName = optionCard(keyPixmap(false), tr("Name and tally"), tr("Red on air, green in Preview"), deckSection);
		showPicture = optionCard(keyPixmap(true), tr("Live picture"), tr("The input itself, the tally as its border"), deckSection);
		auto *shows = new QButtonGroup(this);
		shows->addButton(showName);
		shows->addButton(showPicture);
		(start.deckPicture ? showPicture : showName)->setChecked(true);
		cards->addWidget(showName);
		cards->addWidget(showPicture);
		dl->addLayout(cards);
		pictureHint = new QLabel(tr("Choose an input in step 3 for its picture."), deckSection);
		pictureHint->setObjectName(QStringLiteral("hint"));
		dl->addWidget(pictureHint);
		bl->addWidget(deckSection);
		bl->addStretch();

		auto *footer = new QWidget(this);
		footer->setObjectName(QStringLiteral("footer"));
		footer->setAttribute(Qt::WA_StyledBackground);
		auto *fl = new QHBoxLayout(footer);
		fl->setContentsMargins(24, 12, 24, 12);
		fl->setSpacing(10);
		auto *test = button(QStringLiteral("▶  ") + tr("Try it now"), "secondary", footer);
		fl->addWidget(test);
		fl->addStretch();
		auto *cancel = button(tr("Cancel"), "secondary", footer);
		auto *save = button(tr("Save"), "primary", footer);
		fl->addWidget(cancel);
		fl->addWidget(save);
		root->addWidget(footer);

		connect(test, &QPushButton::clicked, this, [this] {
			QString error;
			if (function->function().isEmpty())
				showMessage(this, windowTitle(), tr("Choose what obsMix does (step 2)."));
			else if (!this->shortcuts->run(result(), &error))
				showMessage(this, windowTitle(), error);
		});
		connect(save, &QPushButton::clicked, this, [this] {
			for (const Row &r : rows)
				r.card->stop();
			if (triggers().isEmpty()) {
				showMessage(this, windowTitle(), tr("Click the box in step 1, then press a key, a MIDI button or a Stream Deck key."));
				return;
			}
			if (function->function().isEmpty()) {
				showMessage(this, windowTitle(), tr("Choose what obsMix does (step 2)."));
				return;
			}
			if (ApiFunctions::usage(function->function()).script && value->value().isEmpty()) {
				showMessage(this, windowTitle(), tr("Choose the script (step 3)."));
				return;
			}
			accept();
		});
		connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
		connect(function, &FunctionPicker::changed, this, [this] { sync(); });
		connect(input, &QComboBox::currentIndexChanged, this, [this] { sync(); });
		connect(showPicture, &QPushButton::toggled, this, [this] { sync(); });
		sync();
		// Tall enough for everything; a Stream Deck key has one section more. Never past the screen.
		const int screenHeight = parent && parent->screen() ? parent->screen()->availableGeometry().height() - 60 : 900;
		const int more = (int(rows.size()) - 1) * 92;
		resize(820, std::min((hasDeck() ? 1020 : 900) + more, screenHeight));
		if (rows[0].card->empty())
			QTimer::singleShot(0, rows[0].card, [card = rows[0].card] { card->listen(); }); // a new shortcut listens at once
	}

	Shortcut result() const
	{
		Shortcut s;
		s.setTriggers(triggers());
		s.onRelease = onRelease;
		s.function = function->function();
		const ApiFunctions::Usage u = ApiFunctions::usage(s.function);
		s.input = u.input == ApiFunctions::Usage::InputUse::None ? QString() : input->currentData().toString();
		s.value = u.value.isEmpty() ? QString() : value->value();
		s.description = description->text().trimmed();
		s.deckPicture = hasDeck() && showPicture->isChecked();
		return s;
	}

private:
	// One key of the shortcut: the box that listens and, when there are more, Remove.
	struct Row {
		QWidget *widget;
		TriggerCard *card;
		QPushButton *remove;
	};

	TriggerCard *addCard(const ShortcutTrigger &start, QWidget *parent)
	{
		auto *w = new QWidget(parent);
		w->setObjectName(QStringLiteral("row"));
		auto *l = new QHBoxLayout(w);
		l->setContentsMargins(0, 0, 0, 0);
		l->setSpacing(10);
		auto *card = new TriggerCard(shortcuts, start, w);
		l->addWidget(card, 1);
		auto *remove = button(tr("Remove"), "rowButton", w);
		l->addWidget(remove);
		cardsLayout->addWidget(w);
		rows.push_back({w, card, remove});
		card->onChange = [this, card] {
			// Press or release as it was used, for the first key; one added later follows the shortcut.
			if (triggers().size() == 1)
				onRelease = card->wasReleased();
			sync();
		};
		connect(remove, &QPushButton::clicked, this, [this, w, card] {
			card->stop();
			rows.removeIf([w](const Row &r) { return r.widget == w; });
			w->hide();
			w->deleteLater(); // still in its button's click
			sync();
		});
		return card;
	}

	// The keys given, each once.
	QVector<ShortcutTrigger> triggers() const
	{
		QVector<ShortcutTrigger> all;
		for (const Row &r : rows) {
			const ShortcutTrigger &t = r.card->value();
			if (!t.empty() && std::none_of(all.begin(), all.end(), [&t](const ShortcutTrigger &a) { return a.sameAs(t); }))
				all.push_back(t);
		}
		return all;
	}

	bool hasDeck() const
	{
		return std::any_of(rows.begin(), rows.end(), [](const Row &r) { return r.card->deck(); });
	}

	// What is shown follows the choices: press / release, the function's words, its Input and Value, the deck.
	void sync()
	{
		const bool has = !triggers().isEmpty();
		whenRow->setVisible(has);
		another->setVisible(std::none_of(rows.begin(), rows.end(), [](const Row &r) { return r.card->empty(); }));
		for (const Row &r : rows)
			r.remove->setVisible(rows.size() > 1);
		press->setChecked(!onRelease);
		release->setChecked(onRelease);
		whenHint->setText(onRelease ? tr("Runs when you let go. Hold to talk: AudioOn on press, AudioOff on release (two shortcuts).")
					    : tr("Runs as soon as you press it."));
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
		deckSection->setVisible(hasDeck());
		const QString in = input->currentData().toString();
		pictureHint->setVisible(showPicture->isChecked() && (!usesInput || in.isEmpty() || in == QLatin1String("0") ||
								     in == QLatin1String("-1")));
	}

	Shortcuts *shortcuts;
	QVector<Row> rows;
	QVBoxLayout *cardsLayout = nullptr;
	QPushButton *another = nullptr;
	bool onRelease = false;
	QWidget *whenRow = nullptr;
	QPushButton *press = nullptr, *release = nullptr;
	QLabel *whenHint = nullptr;
	QVector<QPushButton *> quick;
	FunctionPicker *function = nullptr;
	QLabel *does = nullptr;
	QGridLayout *grid = nullptr;
	QLabel *inputLabelWidget = nullptr, *valueLabel = nullptr;
	QComboBox *input = nullptr;
	ValueEdit *value = nullptr;
	QLineEdit *description = nullptr;
	QWidget *deckSection = nullptr;
	QPushButton *showName = nullptr, *showPicture = nullptr;
	QLabel *pictureHint = nullptr;
};

// The list: When I use (key cap, kind, press / release), obsMix does, On, Note; Edit and Remove on each row.
} // namespace

bool editShortcut(Engine *engine, Shortcuts *shortcuts, Shortcut &shortcut, bool adding, QWidget *parent)
{
	ShortcutEditor editor(engine, shortcuts, shortcut, adding, parent);
	editor.setWindowModality(Qt::WindowModal); // only Settings waits for it, not the main window
	if (editor.exec() != QDialog::Accepted)
		return false;
	shortcut = editor.result();
	return true;
}
