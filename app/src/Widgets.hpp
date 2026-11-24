#pragma once

#include <QDial>
#include <QElapsedTimer>
#include <QWidget>

// Seek bar: tick marks, grey track, outlined handle, in (green) / out (red) marks.
// Click jumps to that point, drag scrubs (throttled), release seeks to the final position.
class SeekBar : public QWidget {
	Q_OBJECT

public:
	explicit SeekBar(QWidget *parent = nullptr);

	void setPosition(double fraction, bool mediaPlaying = true);
	bool isDragging() const { return dragging; }
	// After a seek the media may keep reporting its old time for a moment (always, while paused);
	// until it catches up the bar holds the requested position, which this returns.
	bool pendingSeek(double *fraction) const;
	void clearPendingSeek() { pendingTarget = -1.0; }
	// In (green) / Out (red) marks as fractions of the length; -1 = not set (drawn at the ends).
	void setMarks(double in, double out);
	QSize sizeHint() const override { return {300, 34}; }

signals:
	void seekRequested(double fraction);
	// Mouse pressed / released on the bar (the media is held paused in between, so the
	// scrubbing seeks show frames without chopping the sound).
	void scrubStarted();
	void scrubFinished();
	void dragStarted(); // the mouse actually moved while pressed (a click only seeks)
	void marksMenuRequested(const QPoint &globalPos);

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;

private:
	QRect track() const;
	double fractionAt(int x) const;
	void scrubTo(int x, bool force);

	double position = 0.0;
	bool dragging = false;
	bool moved = false;
	int pressX = 0;
	QElapsedTimer lastSeek;
	QElapsedTimer pendingTimer;
	double pendingTarget = -1.0;
	double markIn = -1.0;
	double markOut = -1.0;
};

// Round knob: dark disc with a white pointer (270 degrees).
// Dragged relatively, never by the angle clicked (a small dial jumps, and QDial's gap at the bottom
// throws a full knob to zero): up / right raises, down / left lowers, the whole range in DragRange
// pixels; Shift for fine steps. The wheel moves 1 % a notch.
class Knob : public QDial {
	Q_OBJECT

public:
	explicit Knob(QWidget *parent = nullptr);
	static constexpr int DragRange = 200; // pixels for the whole range

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;

private:
	QPointF pressPos;
	double pressValue = 0.0;
};

// Holds one widget (a monitor: header, picture, time, controls) as wide as its picture: the
// picture keeps the output's aspect with no black side bars, and the whole block is centred,
// like the Preview / Program when the window or the splitter makes them smaller.
class AspectBox : public QWidget {
public:
	// fixedHeight: the child's rows that are not the picture (header, time line, controls).
	AspectBox(QWidget *child, int fixedHeight, QWidget *parent = nullptr);
	void setAspect(double widthOverHeight);
	void setCentred(bool on) { centred = on; } // also centred vertically (default: top)

protected:
	void resizeEvent(QResizeEvent *event) override;

private:
	void place();
	QWidget *child;
	int fixedHeight;
	double aspect = 16.0 / 9.0;
	bool centred = false;
};

// Confirmation for an action that closes something (input, preset, obsMix): the action button is
// red and Cancel is the default, so Enter/Space by accident never confirms it.
// A message with an OK button and no icon (the user does not want the ?, !, i icons anywhere).
void showMessage(QWidget *parent, const QString &title, const QString &text);
bool confirmDestructive(QWidget *parent, const QString &title, const QString &text, const QString &action,
			const QString &informative = QString());

class QTimer;

// A small turning arc: something is loading (device lists, a device's modes...). Hidden while still;
// its timer runs only while it shows.
class Spinner : public QWidget {
public:
	explicit Spinner(QWidget *parent = nullptr, int size = 22);
	void start(); // shows and turns
	void stop();  // hides

protected:
	void paintEvent(QPaintEvent *) override;

private:
	QTimer *timer;
	int angle = 0;
};
