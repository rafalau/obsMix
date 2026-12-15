#pragma once

#include "TransitionEffects.hpp"

#include <QDialog>

class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class StingerPicture;
class VideoFrames;

// A stinger, of a transition button or of a List: its video and the moment the picture underneath switches, chosen by
// looking at the video (docs/36).
class StingerDialog : public QDialog {
	Q_OBJECT

public:
	StingerDialog(const QString &title, const StingerSettings &settings, QWidget *parent);

	StingerSettings settings() const;  // what OK applies
	bool removed() const { return removing; } // Remove was clicked: the button has no stinger any more

private:
	void openVideo();
	void stepFrame(int direction);
	void showPoint();

	VideoFrames *frames;
	StingerPicture *picture;
	QLineEdit *path;
	QSlider *slider;
	QSpinBox *point;
	QLabel *moment;
	QPushButton *previous, *next;
	qint64 lengthMs = -1;
	double frameMs = 40.0;
	bool removing = false;
};
