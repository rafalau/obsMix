#pragma once

#include "Engine.hpp"

#include <QDialog>

class QComboBox;
class QLabel;
class QPushButton;
class QSpinBox;

// How a List goes from one item to the next (List panel > Transition; docs/07): Cut, Fade and its duration, or
// a Stinger with its video and cut point.
class ListTransitionDialog : public QDialog {
	Q_OBJECT

public:
	// `suggested`: the stinger to start from while the List has none (a transition button's).
	ListTransitionDialog(const Input *input, const StingerSettings &suggested, QWidget *parent,
			     Engine *engine = nullptr);

	// What OK applies.
	ListTransition transition() const;
	int fadeMs() const;
	StingerSettings stinger() const { return chosen; }

private:
	void editStinger();
	void showOptions();

	Engine *engine;
	StingerSettings chosen, suggested;
	QComboBox *mode;
	QLabel *durationLabel, *videoLabel, *videoName;
	QSpinBox *duration;
	QPushButton *video;
};
