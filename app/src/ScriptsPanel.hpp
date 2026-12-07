#pragma once

#include <QWidget>

class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTimer;
class ScriptEditor;
class Scripts;

// Settings > Scripting (docs/40): the scripts on the left, the code of the chosen one (line numbers, the line of
// its last error in red), Start / Stop and the console. Changes are kept as they are typed, not on the OK.
class ScriptsPanel : public QWidget {
	Q_OBJECT

public:
	explicit ScriptsPanel(Scripts *scripts, QWidget *parent = nullptr);

private:
	int row() const;
	void fillList(int select);
	void showScript();
	void addScript();
	void removeScript();
	void rename();
	void showRunning();
	void showConsole();
	void say(const QString &text, bool bad); // next to the buttons under the code

	Scripts *scripts;
	QListWidget *list;
	QLineEdit *name;
	ScriptEditor *editor;
	QPushButton *test, *start, *stop, *remove;
	QLabel *status;
	QPlainTextEdit *console;
	QTimer *consoleTimer;
	bool updating = false;
};
