#pragma once

#include <QDialog>
#include <QHash>
#include <QJsonArray>
#include <QKeySequence>
#include <QObject>
#include <QPointer>
#include <QVector>

class Engine;
class QTreeWidget;

#include "Midi.hpp"

// Shortcuts (docs/27): a key and / or a MIDI controller's button / fader runs any
// control function (the API's: Cut, Fade, OverlayInput1, Play, SetVolume, StartRecording...) with
// an Input and a Value. The list starts empty and the operator assigns each one; it is saved with
// the project. Keys are caught app-wide, except while typing in a text box and in the Title
// Designer.
struct Shortcut {
	QKeySequence key;
	// MIDI: a controller's note (button) or control change (fader / knob / button); kind 0 = none.
	QString midiPort;
	int midiKind = 0; // MidiInput::Message::Kind
	int midiChannel = 0;
	int midiNumber = 0;
	QString function;
	QString input; // the input's key (UUID), "0" = Preview, "-1" = Program, empty = none
	QString value;
	QString description; // optional, the operator's own note ("Lance - leilão")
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
	// Runs one now (the key, or Test in the editor); false + why when the function failed.
	bool run(const Shortcut &shortcut, QString *error = nullptr, bool log = true);
	// The window with the list (one for the whole app).
	void showWindow(QWidget *parent);
	MidiInput *midi() { return &midiInput; }
	// Learn: the next MIDI button / fader moved is handed to `learned` instead of running anything.
	void setLearning(bool on);
	static QString midiText(const Shortcut &s); // "Note 60 ch 1 (X-Touch)"; empty without MIDI

signals:
	void changed();
	void learned(const MidiInput::Message &message);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void onMidi(const MidiInput::Message &m);

	Engine *engine;
	QVector<Shortcut> items;
	MidiInput midiInput;
	bool learning = false;
	QHash<QString, int> lastCc; // "port/channel/number" -> last value (a CC used as a button fires on the way up)
	QPointer<QDialog> window;
	static Shortcuts *current;
};
