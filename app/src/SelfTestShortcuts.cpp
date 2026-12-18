// --selftest: Shortcuts (docs/27): a key runs its function; typing in a text box does not.

#include "SelfTest.hpp"

#include "ApiFunctions.hpp"
#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "FunctionPicker.hpp"
#include "PluginShortcuts.hpp"
#include "ShortcutEditor.hpp"
#include "Shortcuts.hpp"
#include "ShortcutsWindow.hpp"

#include <RtMidi.h>

#include <QApplication>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include <QWidget>

#include <functional>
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

		// Pressed and released (hold to talk): a Stream Deck key and a keyboard key, each with one
		// shortcut on its press and one on its release; Find takes the press only.
		Shortcut deckDown;
		deckDown.deckKey = QStringLiteral("selftest:1,0");
		deckDown.deckLabel = QStringLiteral("Key 2 (selftest)");
		deckDown.function = QStringLiteral("PreviewInput");
		deckDown.input = b->key;
		Shortcut deckUp = deckDown;
		deckUp.onRelease = true;
		deckUp.input = a->key;
		Shortcut keyDown = f9, keyUp = f9;
		keyDown.input = b->key;
		keyUp.onRelease = true;
		keyUp.input = a->key;
		shortcuts->setList({deckDown, deckUp, keyDown, keyUp});
		engine->setPreview(a);
		shortcuts->deckPressed(deckDown.deckKey, deckDown.deckLabel);
		const bool deckPress = engine->preview() == b;
		const bool deckTitle = shortcuts->deckState().contains("PreviewInput\\nselftest key B");
		shortcuts->deckPressed(deckDown.deckKey, deckDown.deckLabel, true);
		const bool deckRelease = engine->preview() == a;
		QString found;
		auto finding = connect(shortcuts, &Shortcuts::deckFound, shortcuts, [&found](const QString &k, const QString &, bool released) {
			found += k + (released ? QStringLiteral(" release;") : QStringLiteral(" press;"));
		});
		shortcuts->setDeckFinding(true);
		shortcuts->deckPressed(QStringLiteral("selftest:2,0"), QString());
		shortcuts->deckPressed(QStringLiteral("selftest:2,0"), QString(), true);
		shortcuts->setDeckFinding(false);
		disconnect(finding);
		const bool findBoth = found == QStringLiteral("selftest:2,0 press;selftest:2,0 release;");
		const bool midiStates = !Shortcuts::isRelease({QString(), MidiInput::Message::Note, 1, 60, 100}) &&
					Shortcuts::isRelease({QString(), MidiInput::Message::Note, 1, 60, 0}) &&
					!Shortcuts::isRelease({QString(), MidiInput::Message::Control, 1, 20, 127}) &&
					Shortcuts::isRelease({QString(), MidiInput::Message::Control, 1, 20, 0});
		window->activateWindow();
		window->setFocus();
		QWidget *target = QApplication::focusWidget() ? QApplication::focusWidget() : window;
		QKeyEvent down(QEvent::KeyPress, Qt::Key_F9, Qt::NoModifier);
		QApplication::sendEvent(target, &down);
		const bool keyPress = engine->preview() == b;
		QKeyEvent up(QEvent::KeyRelease, Qt::Key_F9, Qt::NoModifier);
		QApplication::sendEvent(QApplication::focusWidget() ? QApplication::focusWidget() : window, &up);
		const bool keyRelease = engine->preview() == a;
		const QJsonArray both = shortcuts->toJson();
		shortcuts->fromJson(both);
		const bool keptRelease = shortcuts->list().size() == 4 && !shortcuts->list()[0].onRelease && shortcuts->list()[1].onRelease;
		check(QStringLiteral("atalhos: apertar e soltar (Stream Deck, tecla, MIDI), Find/Learn reconhecem Press e Release"),
		      deckPress && deckRelease && deckTitle && findBoth && midiStates && keyPress && keyRelease && keptRelease,
		      QStringLiteral("deck press %1 release %2 title %3; Find %4 MIDI states %8; key press %5 release %6; read back %7")
			      .arg(deckPress)
			      .arg(deckRelease)
			      .arg(deckTitle)
			      .arg(found)
			      .arg(keyPress)
			      .arg(keyRelease)
			      .arg(keptRelease)
			      .arg(midiStates));

		// The editor's own field: the Stream Deck key held shows On press, let go shows On release.
		QString editor = QStringLiteral("not open");
		QTimer::singleShot(400, shortcuts, [shortcuts, &editor] {
			QWidget *dialog = QApplication::activeModalWidget();
			if (!dialog)
				return;
			QPushButton *release = nullptr;
			for (QPushButton *button : dialog->findChildren<QPushButton *>())
				if (button->text() == QLatin1String("On release"))
					release = button;
			auto *field = dialog->findChild<QPushButton *>(QStringLiteral("trigger"));
			if (field)
				field->setChecked(true); // listening, even if another window took the focus
			shortcuts->deckPressed(QStringLiteral("selftest:3,0"), QStringLiteral("Key 4 (selftest)"));
			editor = release && !release->isChecked() ? QStringLiteral("press;") : QStringLiteral("wrong on press;");
			shortcuts->deckPressed(QStringLiteral("selftest:3,0"), QStringLiteral("Key 4 (selftest)"), true);
			editor += release && release->isChecked() ? QStringLiteral("release") : QStringLiteral("still press when let go");
			dialog->close();
		});
		Shortcut blank;
		editShortcut(engine, shortcuts, blank, true, window);
		check(QStringLiteral("atalhos: o editor reconhece a tecla do Stream Deck solta (On release)"),
		      editor == QLatin1String("press;release"), editor);

		// Several keys on one shortcut: a Stream Deck key, F9 and F10 do the same; they come back with the project,
		// and an older project (a key and a Stream Deck key in one object) opens as two.
		Shortcut many = deckDown;
		ShortcutTrigger second, third;
		second.key = QKeySequence(Qt::Key_F9);
		third.deckKey = QStringLiteral("selftest:3,0");
		third.deckLabel = QStringLiteral("Key 4 (selftest)");
		many.also = {second, third};
		shortcuts->setList({many});
		shortcuts->fromJson(shortcuts->toJson());
		QString did;
		auto tryIt = [&](const std::function<void()> &press) {
			engine->setPreview(a);
			press();
			did += engine->preview() == b ? QLatin1Char('1') : QLatin1Char('0');
		};
		tryIt([&] { shortcuts->deckPressed(deckDown.deckKey, QString()); });
		tryIt([&] { pressF9(QApplication::focusWidget() ? QApplication::focusWidget() : window); });
		tryIt([&] { shortcuts->deckPressed(third.deckKey, QString()); });
		const QJsonObject shown = QJsonDocument::fromJson(shortcuts->deckState())["keys"].toObject();
		const bool bothShown = shown.contains(deckDown.deckKey) && shown.contains(third.deckKey);
		shortcuts->fromJson({QJsonObject{{"key", "F9"},
						 {"function", "Cut"},
						 {"streamDeck", QJsonObject{{"key", "x:0,0"}, {"label", "Key 1"}, {"picture", true}}}}});
		const bool old = shortcuts->list().size() == 1 && shortcuts->list()[0].triggers().size() == 2 && shortcuts->list()[0].deckPicture;
		check(QStringLiteral("atalhos: varias teclas no mesmo atalho"), did == QLatin1String("111") && bothShown && old,
		      QStringLiteral("deck, F9, other deck key: %1; both keys show it %2; older project %3").arg(did).arg(bothShown).arg(old));

		// A plugin's shortcuts (PluginShortcuts): a list apart. Its keys run only its actions, a key obsMix has stays
		// obsMix's, F9 runs in a text box too, and nothing of it goes into the preset. (Actions run a moment later.)
		{
			QTemporaryDir dir;
			QStringList ran;
			PluginShortcuts plugin(QStringLiteral("selftest plugin"), dir.filePath(QStringLiteral("shortcuts.json")),
					       {{QStringLiteral("bid"), QStringLiteral("Bids"), QStringLiteral("Bid"), true},
						{QStringLiteral("zero"), QStringLiteral("Bids"), QStringLiteral("Zero")}},
					       [&ran](const QString &id, int number) { ran << id + QString::number(number); },
					       [](const QString &id, int number) { return obsmix::KeyFace{id + QString::number(number), false}; });
			ShortcutTrigger pluginKey, pluginF9;
			pluginKey.deckKey = QStringLiteral("selftest:4,0");
			pluginKey.deckLabel = QStringLiteral("Key 5 (selftest)");
			pluginF9.key = QKeySequence(Qt::Key_F9);
			const QVector<PluginShortcuts::Binding> given{{pluginKey, QStringLiteral("bid"), 5}, {pluginF9, QStringLiteral("zero")}};
			plugin.setBindings(given);
			shortcuts->setList({deckDown});
			auto settle = [&plugin] { QCoreApplication::sendPostedEvents(&plugin, QEvent::MetaCall); };
			engine->setPreview(a);
			shortcuts->deckPressed(pluginKey.deckKey, pluginKey.deckLabel);
			shortcuts->deckPressed(pluginKey.deckKey, pluginKey.deckLabel, true);
			settle();
			const bool itsKey = ran == QStringList{QStringLiteral("bid5")} && engine->preview() == a;
			QLineEdit box(window);
			box.show();
			window->activateWindow();
			box.setFocus();
			pressF9(QApplication::focusWidget() ? QApplication::focusWidget() : &box);
			settle();
			const bool inText = ran.size() == 2 && ran.last() == QLatin1String("zero0");
			const QJsonObject faces = QJsonDocument::fromJson(shortcuts->deckState())["keys"].toObject();
			const bool shows = faces[pluginKey.deckKey]["title"].toString() == QLatin1String("bid5") && faces.contains(deckDown.deckKey);
			const bool apart = !QJsonDocument(shortcuts->toJson()).toJson().contains("bid") &&
					   shortcuts->guestUse(pluginKey).contains(QLatin1String("Bid +5")) && shortcuts->ownUse(pluginKey).isEmpty();
			plugin.setBindings({{deckDown, QStringLiteral("bid"), 5}}); // obsMix has this one
			shortcuts->deckPressed(deckDown.deckKey, deckDown.deckLabel);
			settle();
			const bool ownWins = ran.size() == 2 && engine->preview() == b;
			const QVector<PluginShortcuts::Binding> back = PluginShortcuts::fromJson(PluginShortcuts::toJson(given));
			const bool kept = back.size() == 2 && back[0].key.sameAs(pluginKey) && back[0].action == given[0].action && back[0].number == 5 && back[1].key.sameAs(pluginF9);
			check(QStringLiteral("atalhos: os de um plugin ficam a parte"), itsKey && inText && shows && apart && ownWins && kept,
			      QStringLiteral("its key %1; F9 in a text box %2; deck shows it %3; not in the preset %4; obsMix's key stays %5; file %6")
				      .arg(itsKey).arg(inText).arg(shows).arg(apart).arg(ownWins).arg(kept));
		}

		// Several actions on one key: a preview, the Bus B to the Master and its volume; one that fails in the middle
		// does not stop the others. Back with the project, and the editor gives them back as they were, in order,
		// after one more is added in it.
		const AudioEngine::Bus bus = engine->audio()->bus(1);
		engine->audio()->setBusToMaster(1, false);
		Shortcut several = deckDown;
		several.then = {{QStringLiteral("PreviewInput"), QStringLiteral("selftest no such input"), QString()},
				{QStringLiteral("BusXSendToMasterOn"), QString(), QStringLiteral("B")},
				{QStringLiteral("SetBusBVolume"), QString(), QStringLiteral("37")}};
		shortcuts->setList({several});
		shortcuts->fromJson(shortcuts->toJson());
		const bool readBack = shortcuts->list().size() == 1 && shortcuts->list()[0].functionText() == several.functionText();
		engine->setPreview(a);
		shortcuts->deckPressed(deckDown.deckKey, QString());
		const bool allRan = engine->preview() == b && engine->audio()->bus(1).toMaster && std::abs(engine->audio()->bus(1).fader - 0.37f) < 0.01f;
		const bool counted = shortcuts->deckState().contains("selftest key B\\n+3");
		engine->audio()->setBusToMaster(1, bus.toMaster);
		engine->audio()->setBusFader(1, bus.fader);
		Shortcut edited = shortcuts->list().value(0);
		edited.then.removeFirst();
		QTimer::singleShot(400, shortcuts, [] {
			QWidget *dialog = QApplication::activeModalWidget();
			auto click = [dialog](const QString &text) {
				for (QPushButton *button : dialog ? dialog->findChildren<QPushButton *>() : QList<QPushButton *>())
					if (button->text() == text && button->isVisible()) {
						button->click();
						return;
					}
			};
			click(QStringLiteral("+  Add another action"));
			const QList<FunctionSelect *> selects = dialog ? dialog->findChildren<FunctionSelect *>() : QList<FunctionSelect *>();
			if (!selects.isEmpty()) {
				// As the operator does: opens the select, types, Enter.
				selects.last()->showPopup();
				auto *search = selects.last()->findChild<QLineEdit *>();
				if (search) {
					search->setText(QStringLiteral("audiooff"));
					QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
					QApplication::sendEvent(search, &enter);
				}
			}
			click(QStringLiteral("Save"));
			if (dialog && dialog->isVisible())
				dialog->close();
		});
		const bool savedInEditor = editShortcut(engine, shortcuts, edited, false, window);
		const bool appended = savedInEditor && edited.input == b->key && edited.then.size() == 3 && edited.then[1].value == QLatin1String("37") &&
				      edited.functionText() == QLatin1String("PreviewInput + BusXSendToMasterOn + SetBusBVolume + AudioOff");
		check(QStringLiteral("atalhos: varias acoes na mesma tecla, em ordem, e mais uma pelo editor"), readBack && allRan && counted && appended,
		      QStringLiteral("read back %1; all ran past the one that fails %2; key title counts them %3; editor: %4")
			      .arg(readBack)
			      .arg(allRan)
			      .arg(counted)
			      .arg(edited.functionText()));

		// Export / Import into another project: there B has another key; it is found by its name, then by its number.
		Shortcut exported = deckDown;
		exported.input = b->key;
		exported.then = {{QStringLiteral("SetBusBVolume"), QString(), QStringLiteral("37")},
				 {QStringLiteral("CutDirect"), a->key, QString()}};
		shortcuts->setList({exported});
		QByteArray file = exportShortcuts(engine, shortcuts);
		file.replace(b->key.toUtf8(), "selftest other project key");
		const QJsonArray byName = importShortcuts(engine, file);
		file.replace("selftest key B", "selftest renamed");
		const QJsonArray byNumber = importShortcuts(engine, file);
		shortcuts->fromJson(byNumber);
		auto is = [](const QJsonArray &list, const QString &key) { return list.size() == 1 && list[0]["input"].toString() == key; };
		const bool imported = is(byName, b->key) && is(byNumber, b->key) && byNumber[0]["then"][1]["input"].toString() == a->key &&
				   shortcuts->list().size() == 1 && shortcuts->list()[0].then.size() == 2 &&
				   shortcuts->list()[0].triggers().size() == exported.triggers().size();
		const bool refused = importShortcuts(engine, QByteArray("{\"inputs\": {}}")).isEmpty() &&
				     importShortcuts(engine, QByteArray("not json")).isEmpty();
		check(QStringLiteral("atalhos: exportar e importar em outro projeto acha o input pelo nome ou numero"), imported && refused,
		      QStringLiteral("by name %1, by number %2 (B is %3), other files refused %4")
			      .arg(is(byName, b->key))
			      .arg(is(byNumber, b->key))
			      .arg(engine->numberText(b))
			      .arg(refused));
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

	// Stream Deck key with the input's live picture: a JPEG of the input comes in a few times a second,
	// the tally is its border, and the program loses no frame while it is made.
	struct Deck {
		QVector<Shortcut> saved;
		Input *in = nullptr;
		Input *before = nullptr;
		uint32_t lag = 0;
		quint64 made = 0;
	};
	auto deck = std::make_shared<Deck>();
	add(0, [this, deck] {
		Shortcuts *shortcuts = Shortcuts::instance();
		deck->in = engine->addColourInput(QColor(0, 60, 230), QStringLiteral("selftest deck picture"));
		deck->before = engine->program();
		if (!shortcuts || !deck->in)
			return;
		deck->saved = shortcuts->list();
		Shortcut s;
		s.deckKey = QStringLiteral("selftest:0,0");
		s.deckLabel = QStringLiteral("Key 1 (selftest)");
		s.function = QStringLiteral("Cut");
		s.input = deck->in->key;
		s.deckPicture = true;
		shortcuts->setList({s});
		shortcuts->deckState(); // the plugin's first read: the picture starts
		deck->lag = engine->frameStats().renderLagged;
	});
	for (int i = 0; i < 6; i++) // the plugin reads every 300 ms
		add(300, [] {
			if (Shortcuts *shortcuts = Shortcuts::instance())
				shortcuts->deckState();
		});
	auto picture = [](QImage *img) {
		const QJsonObject key = QJsonDocument::fromJson(Shortcuts::instance()->deckState())["keys"]["selftest:0,0"].toObject();
		*img = QImage::fromData(QByteArray::fromBase64(key["picture"].toString().toLatin1()), "JPG");
		return key["pictureId"].toString();
	};
	add(300, [this, deck, picture] {
		QImage img;
		const QString id = picture(&img);
		const QColor centre = img.isNull() ? QColor() : img.pixelColor(img.width() / 2, img.height() / 2);
		const QColor edge = img.isNull() ? QColor() : img.pixelColor(3, img.height() / 2);
		// Near the top, inside the border: the picture fills the key (it had black bars, being 16:9).
		const QColor top = img.isNull() ? QColor() : img.pixelColor(img.width() / 2, 18);
		// Its edge: green in Preview (a new input goes there), else the picture itself.
		const bool inPreview = engine->preview() == deck->in;
		const bool edgeOk = inPreview ? edge.green() > 150 && edge.blue() < 100 : edge.blue() > 180;
		const bool ok = !id.isEmpty() && img.width() == DeckPictures::Size && centre.blue() > 180 && centre.red() < 60 && top.blue() > 180 && edgeOk;
		check(QStringLiteral("stream deck: tecla mostra a imagem do input"), ok,
		      QStringLiteral("picture %1x%2 id %3, centre %4, top %5, edge %6 (in Preview %7)")
			      .arg(img.width())
			      .arg(img.height())
			      .arg(id, centre.name(), top.name(), edge.name())
			      .arg(inPreview));
		if (deck->in)
			engine->cutDirect(deck->in);
	});
	for (int i = 0; i < 3; i++)
		add(300, [] {
			if (Shortcuts *shortcuts = Shortcuts::instance())
				shortcuts->deckState();
		});
	add(300, [this, deck, picture] {
		QImage img;
		picture(&img);
		const QColor edge = img.isNull() ? QColor() : img.pixelColor(3, img.height() / 2);
		const QColor centre = img.isNull() ? QColor() : img.pixelColor(img.width() / 2, img.height() / 2);
		const uint32_t lagged = engine->frameStats().renderLagged - deck->lag;
		check(QStringLiteral("stream deck: tally como borda da imagem, sem perder quadros"),
		      edge.red() > 180 && edge.blue() < 80 && centre.blue() > 180 && lagged == 0,
		      QStringLiteral("on air: edge %1, centre %2; %3 frames lost").arg(edge.name(), centre.name()).arg(lagged));
		if (deck->before)
			engine->cutDirect(deck->before);
		if (Shortcuts *shortcuts = Shortcuts::instance())
			shortcuts->setList(deck->saved);
		if (deck->in)
			engine->removeInput(deck->in);
	});
}

// Triggers (docs/35): cutting to an input sends Bus B to the Master, cutting away takes it off,
// and an overlay trigger runs after its delay (not before). The buses are put back as they were.
void SelfTest::addTriggerChecks()
{
	struct State {
		Input *a = nullptr, *b = nullptr;
		AudioEngine::Bus savedBus;
		bool afterIn = false, afterOut = false;
		float beforeDelay = -1;
	};
	auto st = std::make_shared<State>();
	add(0, [this, st] {
		st->a = engine->addColourInput(QColor(Qt::red), QStringLiteral("selftest trigger A"));
		st->b = engine->addColourInput(QColor(Qt::blue), QStringLiteral("selftest trigger B"));
		st->savedBus = engine->audio()->bus(1);
		engine->audio()->setBusToMaster(1, false);
		engine->audio()->setBusFader(1, 1.0f);
		engine->setTriggers(st->a, {{QStringLiteral("OnTransitionIn"), QStringLiteral("BusXSendToMasterOn"), QString(), QStringLiteral("B"), 0},
					    {QStringLiteral("OnTransitionOut"), QStringLiteral("BusXSendToMasterOff"), QString(), QStringLiteral("B"), 0},
					    {QStringLiteral("OnOverlay1In"), QStringLiteral("SetBusBVolume"), QString(), QStringLiteral("37"), 400}});
		engine->cutDirect(st->a);
	});
	add(300, [this, st] {
		st->afterIn = engine->audio()->bus(1).toMaster;
		engine->cutDirect(st->b);
	});
	add(300, [this, st] {
		st->afterOut = engine->audio()->bus(1).toMaster;
		check(QStringLiteral("triggers: corte para a entrada manda o Bus B ao Master, sair tira"), st->afterIn && !st->afterOut,
		      QStringLiteral("after the cut in %1, after the cut away %2").arg(st->afterIn).arg(st->afterOut));
		engine->toggleOverlay(0, st->a);
	});
	add(150, [this, st] { st->beforeDelay = engine->audio()->bus(1).fader; });
	add(500, [this, st] {
		const float after = engine->audio()->bus(1).fader;
		check(QStringLiteral("triggers: overlay roda a funcao depois do atraso"), st->beforeDelay > 0.99f && std::abs(after - 0.37f) < 0.01f,
		      QStringLiteral("bus B fader %1 at 150 ms, %2 at 650 ms (delay 400 ms)").arg(st->beforeDelay).arg(after));
		engine->toggleOverlay(0, st->a);
		AudioEngine *a = engine->audio();
		a->setBusToMaster(1, st->savedBus.toMaster);
		a->setBusFader(1, st->savedBus.fader);
	});
	// OverlayInputXOut / Off with an Input: only that input leaves; Off at once (no transition).
	add(800, [this, st] {
		engine->toggleOverlay(2, st->a);
	});
	add(500, [this, st] {
		const auto key = [](Input *in) { return QMap<QString, QString>{{QStringLiteral("Input"), in->key}}; };
		ApiFunctions::run(engine, QStringLiteral("OverlayInput3Out"), key(st->b)); // b is not on it
		const bool stayed = engine->overlay(2) == st->a;
		ApiFunctions::run(engine, QStringLiteral("OverlayInput3Off"), key(st->a));
		obs_source_t *tr = obs_get_output_source(1 + 2); // overlay channels start at 1
		// During a fade out the old input is still the transition's source A; at once it is gone.
		obs_source_t *shown = tr ? obs_transition_get_source(tr, OBS_TRANSITION_SOURCE_A) : nullptr;
		const bool gone = engine->overlay(2) == nullptr && !shown;
		obs_source_release(shown);
		obs_source_release(tr);
		check(QStringLiteral("triggers: OverlayInputXOut/Off com Input so tira aquele input; Off sai na hora"), stayed && gone,
		      QStringLiteral("Out with another input: stayed %1; Off with its input: gone at once %2").arg(stayed).arg(gone));
	});
	add(300, [this, st] {
		engine->removeInput(st->a);
		engine->removeInput(st->b);
	});
	// A Video without Loop on an overlay with OnCompletion -> OverlayInput2 (itself) and Restart: at its
	// end it leaves the overlay and goes back to the start. (obsMix pauses it just before the end, so
	// the player's own "ended" never came and the triggers never ran.)
	if (files.isEmpty())
		return;
	struct Video {
		Input *in = nullptr;
		qint64 duration = 0;
		bool onOverlay = false;
	};
	auto v = std::make_shared<Video>();
	add(0, [this, v] {
		v->in = engine->addFileInput(files[0]);
		if (!v->in)
			return;
		engine->setLooping(v->in, false);
		engine->setTriggers(v->in, {{QStringLiteral("OnCompletion"), QStringLiteral("OverlayInput2"), QString(), QString(), 0},
					    {QStringLiteral("OnCompletion"), QStringLiteral("Restart"), QString(), QString(), 0}});
	});
	add(1500, [this, v] {
		if (!v->in)
			return;
		v->duration = obs_source_media_get_duration(v->in->source);
		engine->toggleOverlay(1, v->in);
		engine->scrubSeek(v->in, std::max<qint64>(0, v->duration - 1500));
		if (!engine->isPlaying(v->in))
			engine->togglePlay(v->in);
	});
	add(300, [this, v] { v->onOverlay = v->in && engine->overlay(1) == v->in; });
	add(3500, [this, v] {
		const bool off = v->in && engine->overlay(1) != v->in;
		const qint64 time = v->in ? obs_source_media_get_time(v->in->source) : -1;
		check(QStringLiteral("triggers: video sem Loop no fim (OnCompletion) sai do overlay e volta ao inicio"),
		      v->onOverlay && off && time >= 0 && time < 1000,
		      QStringLiteral("on overlay 2 while playing %1, off after the end %2; time %3 of %4 ms")
			      .arg(v->onOverlay)
			      .arg(off)
			      .arg(time)
			      .arg(v->duration));
		if (engine->overlay(1) == v->in)
			engine->toggleOverlay(1, v->in);
		if (v->in)
			engine->removeInput(v->in);
	});
}
