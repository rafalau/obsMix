#pragma once

#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>

#include <memory>
#include <vector>

// MIDI controllers for Shortcuts (docs/27), through RtMidi (WinMM / ALSA / CoreMIDI).
//
// On Windows a MIDI input can be open in one program at a time: only the controllers some
// shortcut uses are opened (setWanted), so the others stay free for other apps; Learn
// listens to all of them for that moment (setListenAll). Controllers plugged in later are found
// (looked for every 3 s). Messages come on RtMidi's thread and are handed to the UI thread.
class MidiInput : public QObject {
	Q_OBJECT

public:
	explicit MidiInput(QObject *parent = nullptr);
	~MidiInput() override;

	QStringList ports() const; // the MIDI inputs on this machine now
	void setWanted(const QSet<QString> &ports);
	void setListenAll(bool all);

	// A note on (velocity > 0) or a control change, from `port`.
	struct Message {
		QString port;
		enum Kind { Note = 1, Control = 2 } kind;
		int channel; // 1-16
		int number;  // note / controller 0-127
		int value;   // velocity / controller value 0-127
	};

	struct Port; // one open input (Midi.cpp)

signals:
	void message(const MidiInput::Message &message);

private:
	void sync(); // open what is wanted and present, close the rest
	QSet<QString> busy; // in another program: said once in the log

	std::vector<std::unique_ptr<Port>> open;
	QSet<QString> wanted;
	bool listenAll = false;
	QTimer timer;
};

Q_DECLARE_METATYPE(MidiInput::Message)
