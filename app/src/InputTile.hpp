#pragma once

#include <QColor>
#include <QFrame>

#include <array>
#include <memory>

class Engine;
class ObsDisplay;
class QDragEnterEvent;
class QDragLeaveEvent;
class QDropEvent;
class QLabel;
class QMimeData;
class QPushButton;
class QSlider;
class QTimer;
struct Input;

// One block of the input bar: coloured header, live thumbnail and the two button rows
// (overlays 1-4, GO, Cut, Loop, Play / overlays 5-8, Audio, big preview, settings).
// Dragging the title moves the input to where it is dropped (another tile's number); a
// right-click on the title minimizes it to a narrow strip (number and name), and on the strip
// restores it.
class LevelMeter;
class VolMeterTap;

class InputTile : public QFrame {
	Q_OBJECT

public:
	InputTile(Engine *engine, Input *input, QWidget *parent = nullptr);
	~InputTile() override;
	static constexpr const char *Mime = "application/x-obsmix-input"; // a dragged input (its id)

	Input *input() const { return in; }
	void refresh();
	// The lock (bottom right): no close button, no moving by dragging.
	void setLocked(bool on);

signals:
	void contextMenuRequested(Input *input, const QPoint &globalPos);
	void bigPreviewRequested(Input *input);
	void settingsRequested(Input *input); // the cog: Input Settings
	void closeRequested(Input *input); // the window asks for confirmation

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dragLeaveEvent(QDragLeaveEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private:
	Input *draggedInput(const QMimeData *mime) const;
	void startDrag();
	void showDropMark(bool on);
	QPushButton *makeButton(const QString &text);
	QWidget *makeSpeedPanel();
	void showSpeedValue(int percent);

	Engine *engine;
	Input *in;
	QWidget *body = nullptr;  // the full tile
	QWidget *strip = nullptr; // the minimized tile
	QWidget *header = nullptr;
	QPoint pressPos;
	bool pressed = false;
	bool minimizedShown = false;
	bool dropMark = false;
	QColor headerColour;
	void applyLook(); // the card's style sheet: tally, drop mark
	QLabel *numberLabel = nullptr;
	QLabel *nameLabel = nullptr;
	QPushButton *closeButton = nullptr;
	bool locked = false;
	ObsDisplay *thumbnail = nullptr;
	// Beside the picture of an input with sound: its level (thin stereo meter, grey while muted).
	LevelMeter *meter = nullptr;
	std::unique_ptr<VolMeterTap> tap;
	std::array<QPushButton *, 8> overlayButtons{};
	QPushButton *loopButton = nullptr;
	QPushButton *playButton = nullptr;
	QPushButton *audioButton = nullptr;
	bool showsPause = false;
	// "Show/Hide PlayBack Speed": a vertical slider and a % button (presets) at the right.
	QWidget *speedPanel = nullptr;
	QSlider *speedSlider = nullptr;
	QPushButton *speedButton = nullptr;
	QTimer *speedApply = nullptr; // wheel / keys: applied once they stop (each change reopens the file)
	bool speedShown = false;
};
