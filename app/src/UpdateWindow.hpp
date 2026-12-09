#pragma once

#include <QWidget>

#include <functional>

class QLabel;
class QProgressBar;
class QPushButton;
class QTextBrowser;
class Updater;

// The update window (UPDATE on top, or ? > Check for Updates, docs/43): the new version and what changed since
// this one, Download, then Install now (obsMix closes, the installer runs and opens obsMix again). Never on air:
// while recording or streaming Install waits.
class UpdateWindow : public QWidget {
	Q_OBJECT

public:
	// `onAir`: recording or streaming now. `closeApp`: closes obsMix without asking (the installer is running).
	static void showWindow(QWidget *parent, Updater *updater, std::function<bool()> onAir, std::function<void()> closeApp,
			       bool checkNow);

private:
	UpdateWindow(QWidget *parent, Updater *updater);
	void refresh();

	Updater *updater;
	std::function<bool()> onAir;
	std::function<void()> closeApp;
	bool checking = false;
	QLabel *title, *subtitle, *status;
	QTextBrowser *notes;
	QProgressBar *bar;
	QPushButton *action;
};
