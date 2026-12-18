#pragma once

// The box that listens for a shortcut's key (docs/27): click it, then use a keyboard key, a MIDI button / fader or a
// Stream Deck key. Used by obsMix's editor (ShortcutEditor.cpp) and by the plugins' shortcuts (PluginShortcuts.cpp).
// Its window wears ShortcutsLook::windowStyle().

#include "Shortcuts.hpp"
#include "ShortcutsLook.hpp"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <functional>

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
		icon = ShortcutsLook::transparentLabel(QString(), "triggerIcon", this);
		l->addWidget(icon);
		auto *texts = new QVBoxLayout;
		texts->setSpacing(3);
		title = ShortcutsLook::transparentLabel(QString(), "triggerTitle", this);
		title->setWordWrap(true);
		detail = ShortcutsLook::transparentLabel(QString(), "triggerDetail", this);
		texts->addStretch();
		texts->addWidget(title);
		texts->addWidget(detail);
		texts->addStretch();
		l->addLayout(texts, 1);
		state = ShortcutsLook::transparentLabel(QString(), "triggerState", this);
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
		const ShortcutsLook::Look look = ShortcutsLook::lookOf(trigger);
		const bool listening = isChecked();
		const QColor colour = listening ? QColor(0xB9, 0xA8, 0xFF) : QColor(0xA3, 0xAB, 0xBA);
		if (look.source == ShortcutsLook::Source::None) {
			icon->setPixmap(ShortcutsLook::sourcePixmap({ShortcutsLook::Source::Keyboard, ShortcutsLook::Source::Midi, ShortcutsLook::Source::Deck}, colour));
			title->setText(listening ? tr("Listening... press a key, a MIDI button or a Stream Deck key")
						 : tr("Click here, then press a key, a MIDI button or a Stream Deck key"));
			detail->setText(listening ? tr("Click here again to stop listening.")
						  : tr("Keyboard, MIDI controller or a Stream Deck key with the obsMix Shortcut action."));
			state->clear();
		} else {
			icon->setPixmap(ShortcutsLook::sourcePixmap({look.source}, colour));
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
