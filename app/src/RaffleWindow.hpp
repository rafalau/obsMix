#pragma once

#include <QWidget>

class Engine;
struct Input;
class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QTimer;
class QWidget;

// The Raffle window of a Raffle input (docs/32): Numbers or Names, the range or the names, "Don't
// repeat", Draw and Reset. Not modal: it stays open on another screen while the show runs; a draw
// from the API or a shortcut shows here too.
class RaffleWindow : public QWidget {
	Q_OBJECT

public:
	// Opens the input's window, or brings it to the front if it is already open.
	static void showFor(Engine *engine, Input *input, QWidget *parent);

private:
	RaffleWindow(Engine *engine, Input *input, QWidget *parent);
	Input *input() const;
	void load();          // the input's settings → the controls
	void apply(bool reset); // the controls → the input's settings (reset: history and screen too)
	void saveNames();     // the names typed so far (also right before a draw)
	void draw();
	void showMessage(const QString &text);
	void refreshState();  // summary, Draw enabled

	Engine *engine;
	int inputId;
	bool updating = false;
	QPushButton *numbersMode = nullptr, *namesMode = nullptr, *drawButton = nullptr, *resetButton = nullptr;
	QLabel *heading = nullptr, *section = nullptr, *summary = nullptr, *message = nullptr;
	QLabel *onScreen = nullptr; // the value on screen, big
	QLabel *drawn = nullptr;    // the numbers drawn so far
	QCheckBox *noRepeat = nullptr, *pad = nullptr;
	QSpinBox *start = nullptr, *end = nullptr;
	QWidget *numbersBox = nullptr, *namesBox = nullptr;
	QPlainTextEdit *names = nullptr;
	QTimer *namesTimer = nullptr; // typing saves a moment after the last key
	QTimer *drawTimer = nullptr;  // Draw comes back when the shuffle lands
};
