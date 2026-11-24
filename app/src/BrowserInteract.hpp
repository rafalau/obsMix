#pragma once

#include <QDialog>

class Engine;
class ObsDisplay;
class QLineEdit;
struct Input;

// Web Browser input: a window where the operator uses the page with the mouse and keyboard
// (click, scroll, type, log in...), with an address bar and Reload. What is done here is what
// goes on air. docs/12.
class BrowserInteract : public QDialog {
	Q_OBJECT

public:
	BrowserInteract(Engine *engine, Input *input, QWidget *parent = nullptr);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	bool toPage(QPointF pos, int &x, int &y) const;
	void navigate();
	void reload();

	Input *input;
	ObsDisplay *view = nullptr;
	QLineEdit *address = nullptr;
};
