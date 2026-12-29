#pragma once

#include <QDialog>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QKeySequence>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QVector>

class Engine;
class QTreeWidget;

#include "DeckPictures.hpp"
#include "Midi.hpp"

// Shortcuts (docs/27): a key and / or a MIDI controller's button / fader runs any
// control function (the API's: Cut, Fade, OverlayInput1, Play, SetVolume, StartRecording...) with
// an Input and a Value. The list starts empty and the operator assigns each one; it is saved with
// the project. Keys are caught app-wide, except while typing in a text box and in the Title
// Designer.
// What sets a shortcut off: one key, one MIDI control or one Stream Deck key.
struct ShortcutTrigger {
	QKeySequence key;
	// MIDI: a controller's note (button) or control change (fader / knob / button); kind 0 = none.
	QString midiPort;
	int midiKind = 0; // MidiInput::Message::Kind
	int midiChannel = 0;
	int midiNumber = 0;
	// Stream Deck: a key with the obsMix plugin's "Shortcut" action (found with Find, as the
	// program of reference does: what it runs is set here, not in the Stream Deck app).
	QString deckKey;   // "<device id>:<column>,<row>" (from the plugin); empty = none
	QString deckLabel; // "Key 5 (Stream Deck)"

	bool empty() const { return key.isEmpty() && !midiKind && deckKey.isEmpty(); }
	bool sameAs(const ShortcutTrigger &o) const; // the same key / control / Stream Deck key
};

// What it does: a function with its Input and Value.
struct ShortcutAction {
	QString function;
	QString input; // the input's key (UUID), "0" = Preview, "-1" = Program, empty = none
	QString value;
};

struct Shortcut : ShortcutTrigger, ShortcutAction {
	bool enabled = true;
	// More keys that do the same (a Stream Deck key and one of the keyboard...). Press / release is the shortcut's.
	QVector<ShortcutTrigger> also;
	QVector<ShortcutTrigger> triggers() const; // the first one and `also`, none empty
	void setTriggers(const QVector<ShortcutTrigger> &all);
	// More functions that run after the first one, in order, with the same key (cut, bus to the Master, mute).
	QVector<ShortcutAction> then;
	QVector<ShortcutAction> actions() const; // the first one and `then`
	void setActions(const QVector<ShortcutAction> &all);
	QString functionText() const; // "Cut + AudioOff"
	QString description; // optional, the operator's own note ("Lance - leilão")
	// Runs when the key / button is let go instead of when it is pressed (hold to talk: AudioOn on
	// press and AudioOff on release, two shortcuts on the same key).
	bool onRelease = false;
	// The Stream Deck key shows the input's live picture (with the tally as a border) instead of a title.
	bool deckPicture = false;
};

// Another list of shortcuts that gets its keys from here: a plugin's own (PluginShortcuts). A key of obsMix's
// shortcuts stays obsMix's: a guest only sees the others.
class ShortcutGuest {
public:
	virtual ~ShortcutGuest() = default;
	virtual QString usedFor(const ShortcutTrigger &key) const = 0; // "Cattle auction (Bid +10)"; empty = not its key
	virtual bool press(const ShortcutTrigger &key) = 0;            // false: not its key
	virtual void deckKeys(QJsonObject &keys) const = 0;           // what its Stream Deck keys show (deckState)
	virtual QSet<QString> midiPorts() const = 0;
};

class Shortcuts : public QObject {
	Q_OBJECT

public:
	explicit Shortcuts(Engine *engine, QObject *parent = nullptr);
	~Shortcuts() override;
	static Shortcuts *instance() { return current; }

	const QVector<Shortcut> &list() const { return items; }
	void setList(const QVector<Shortcut> &list);
	QJsonArray toJson() const;
	void fromJson(const QJsonArray &array);
	// Runs all its actions now (the key, or Test in the editor); one that fails does not stop the others: false + why.
	bool run(const Shortcut &shortcut, QString *error = nullptr);
	MidiInput *midi() { return &midiInput; }
	// Learn: the next MIDI button / fader moved is handed to `learned` instead of running anything.
	void setLearning(bool on);
	static QString midiText(const ShortcutTrigger &s); // "Note 60 ch 1 (X-Touch)"; empty without MIDI
	static QString stateText(const Shortcut &s); // "Press" / "Release"
	static QString keyText(const ShortcutTrigger &t);  // "F9", "Note 60 ch 1 (X-Touch)", "Key 2 (Stream Deck Original)"
	static QString triggerText(const Shortcut &s); // all its keys: "F9 Press", "Key 2 (Stream Deck Original) Release"
	// Learn: a MIDI message is a press or a release (note off / velocity 0, a control under 64).
	static bool isRelease(const MidiInput::Message &m) { return m.value == 0 || (m.kind == MidiInput::Message::Control && m.value < 64); }
	// Stream Deck (the plugin, through the API: /api/streamdeck). A key pressed runs its shortcuts,
	// or is handed to `deckFound` while Find waits. deckState: what each key shows (JSON).
	void deckPressed(const QString &key, const QString &label, bool released = false);
	void setDeckFinding(bool on) { deckFinding = on; }
	QByteArray deckState() const;
	// Lists apart from this one.
	void addGuest(ShortcutGuest *guest);
	void removeGuest(ShortcutGuest *guest);
	void guestsChanged() { openMidi(); } // a guest has other keys now
	QString ownUse(const ShortcutTrigger &key) const;   // "obsMix (Cut)": the shortcut of this list with the key
	QString guestUse(const ShortcutTrigger &key) const; // the guest's
	QString usedFor(const ShortcutTrigger &key) const;  // either
	static QJsonObject triggerToJson(const ShortcutTrigger &key);
	static QVector<ShortcutTrigger> triggersFromJson(const QJsonObject &o);

signals:
	void changed();
	void learned(const MidiInput::Message &message);
	void deckFound(const QString &key, const QString &label, bool released);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void onMidi(const MidiInput::Message &m);
	void openMidi(); // only the controllers used
	bool pressGuests(const ShortcutTrigger &key);
	bool runAction(const QString &trigger, const ShortcutAction &action, QString *error = nullptr, bool log = true);

	Engine *engine;
	std::unique_ptr<DeckPictures> pictures = std::make_unique<DeckPictures>();
	QVector<Shortcut> items;
	QVector<ShortcutGuest *> guests;
	MidiInput midiInput;
	bool learning = false;
	// Keyboard keys held whose press was a shortcut's: key -> the combination pressed (modifiers may be
	// let go first), so the release runs that combination's "Released" shortcuts.
	QHash<int, int> keysDown;
	bool deckFinding = false;
	QHash<QString, int> lastCc; // "port/channel/number" -> last value (a CC used as a button fires on the way up)
	static Shortcuts *current;
};
