// --selftest: Shortcuts (docs/27): a key runs its function; typing in a text box does not.

#include "SelfTest.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "Shortcuts.hpp"

#include <RtMidi.h>

#include <QApplication>
#include <QJsonArray>
#include <QKeyEvent>
#include <QLineEdit>
#include <QTimer>
#include <QWidget>

#include <memory>

namespace {

// F9 pressed as the operator would: delivered to the widget with the focus.
void pressF9(QWidget *target)
{
	QKeyEvent press(QEvent::KeyPress, Qt::Key_F9, Qt::NoModifier);
	QApplication::sendEvent(target, &press);
	QKeyEvent release(QEvent::KeyRelease, Qt::Key_F9, Qt::NoModifier);
	QApplication::sendEvent(target, &release);
}

} // namespace

void SelfTest::addShortcutChecks()
{
	add(0, [this] {
		Shortcuts *shortcuts = Shortcuts::instance();
		auto *window = shortcuts ? qobject_cast<QWidget *>(shortcuts->parent()) : nullptr;
		Input *a = engine->addColourInput(QColor(Qt::red), QStringLiteral("selftest key A"));
		Input *b = engine->addColourInput(QColor(Qt::blue), QStringLiteral("selftest key B"));
		if (!shortcuts || !window || !a || !b) {
			check(QStringLiteral("atalhos: tecla roda a funcao"), false, QStringLiteral("setup failed"));
			return;
		}
		const QVector<Shortcut> saved = shortcuts->list();
		Shortcut f9;
		f9.key = QKeySequence(Qt::Key_F9);
		f9.function = QStringLiteral("PreviewInput");
		f9.input = b->key;
		shortcuts->setList({f9});
		engine->setPreview(a);
		window->activateWindow();
		window->setFocus();
		pressF9(QApplication::focusWidget() ? QApplication::focusWidget() : window);
		const bool ran = engine->preview() == b;
		// Typing in a text box: the key is the text's.
		engine->setPreview(a);
		auto *edit = new QLineEdit(window);
		edit->show();
		edit->setFocus();
		// The text box only gets the focus while obsMix is the active window: someone using another
		// window during the selftest leaves no focus, and the operator's keys would not reach obsMix.
		const bool focused = QApplication::focusWidget() == edit;
		pressF9(edit);
		const bool typed = !focused || engine->preview() == a;
		delete edit;
		// Saved with the project and read back.
		const QJsonArray json = shortcuts->toJson();
		shortcuts->setList({});
		shortcuts->fromJson(json);
		const bool kept = shortcuts->list().size() == 1 && shortcuts->list()[0].key == QKeySequence(Qt::Key_F9) &&
				  shortcuts->list()[0].input == b->key;
		check(QStringLiteral("atalhos: tecla roda a funcao, nao enquanto digita, salvo no projeto"), ran && typed && kept,
		      QStringLiteral("F9 -> PreviewInput %1; while typing ignored %2%3; read back %4")
			      .arg(ran)
			      .arg(typed)
			      .arg(focused ? QString() : QStringLiteral(" (not checked: obsMix was not the active window)"))
			      .arg(kept));
		shortcuts->setList(saved);
		engine->removeInput(a);
		engine->removeInput(b);
	});

	// MIDI: through a loopback port (Windows: "Loopback (A)" out, "(B)" in; Linux: ALSA's "Midi Through",
	// whatever goes out on it comes back in), a note runs its shortcut and a fader on SetMasterVolume
	// sets the volume. Skipped without a loopback.
	struct MidiRun {
		std::unique_ptr<RtMidiOut> out;
		QString inPort;
		Input *a = nullptr, *b = nullptr;
		QVector<Shortcut> saved;
		bool ready = false;
		float master = 1.0f;
	};
	auto midi = std::make_shared<MidiRun>();
	add(0, [this, midi] {
		Shortcuts *shortcuts = Shortcuts::instance();
		if (!shortcuts)
			return;
		const QStringList ins = shortcuts->midi()->ports();
		int outIndex = -1;
		try {
			midi->out = std::make_unique<RtMidiOut>();
			for (unsigned i = 0; i < midi->out->getPortCount(); i++)
				if (QString::fromStdString(midi->out->getPortName(i)).contains(QLatin1String("Loopback (A)")))
					outIndex = int(i);
#if defined(__linux__)
			for (unsigned i = 0; outIndex < 0 && i < midi->out->getPortCount(); i++)
				if (QString::fromStdString(midi->out->getPortName(i)).contains(QLatin1String("Midi Through")))
					outIndex = int(i);
#endif
		} catch (const RtMidiError &) {
			midi->out.reset();
		}
		for (const QString &p : ins)
			if (p.contains(QLatin1String("Loopback (B)")))
				midi->inPort = p;
#if defined(__linux__)
		for (const QString &p : ins)
			if (midi->inPort.isEmpty() && p.contains(QLatin1String("Midi Through")))
				midi->inPort = p;
#endif
		if (!midi->out || outIndex < 0 || midi->inPort.isEmpty()) {
			report << QStringLiteral("SKIP  atalhos MIDI  (no loopback MIDI port; inputs: %1)").arg(ins.join(QStringLiteral(", ")));
			return;
		}
		midi->out->openPort(unsigned(outIndex));
		midi->a = engine->addColourInput(QColor(Qt::red), QStringLiteral("selftest midi A"));
		midi->b = engine->addColourInput(QColor(Qt::blue), QStringLiteral("selftest midi B"));
		midi->saved = shortcuts->list();
		midi->master = engine->audio()->masterFader();
		Shortcut note;
		note.midiPort = midi->inPort;
		note.midiKind = MidiInput::Message::Note;
		note.midiChannel = 1;
		note.midiNumber = 60;
		note.function = QStringLiteral("PreviewInput");
		note.input = midi->b->key;
		Shortcut fader;
		fader.midiPort = midi->inPort;
		fader.midiKind = MidiInput::Message::Control;
		fader.midiChannel = 1;
		fader.midiNumber = 7;
		fader.function = QStringLiteral("SetMasterVolume");
		shortcuts->setList({note, fader});
		engine->setPreview(midi->a);
		midi->ready = true;
	});
	add(500, [midi] {
		if (!midi->ready)
			return;
		const std::vector<unsigned char> noteOn{0x90, 60, 100}, cc{0xB0, 7, 64};
		midi->out->sendMessage(&noteOn);
		midi->out->sendMessage(&cc); // half way: ~50 %
	});
	add(500, [this, midi] {
		if (!midi->ready)
			return;
		const bool ran = engine->preview() == midi->b;
		const double master = engine->audio()->masterFader();
		check(QStringLiteral("atalhos: botao e fader de controlador MIDI"), ran && master > 0.45 && master < 0.56,
		      QStringLiteral("note 60 on '%1' -> PreviewInput %2; CC 7 = 64 -> master %3").arg(midi->inPort).arg(ran).arg(master, 0, 'f', 2));
		Shortcuts::instance()->setList(midi->saved);
		engine->audio()->setMasterFader(midi->master);
		engine->removeInput(midi->a);
		engine->removeInput(midi->b);
		midi->out.reset();
	});
}
