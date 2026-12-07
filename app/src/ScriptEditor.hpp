#pragma once

#include "ScriptComplete.hpp"

#include <QPlainTextEdit>

class QCompleter;
class QStandardItemModel;

// The code of a script (Settings > Scripting, docs/40): colours, line numbers in its left margin, the line of an
// error in red, and suggestions as it is typed (ScriptComplete): Enter or Tab takes one, Ctrl+Space asks for them.
class ScriptEditor : public QPlainTextEdit {
	Q_OBJECT

public:
	ScriptEditor(const QString &font, QWidget *parent);
	void setErrorLine(int line); // 0: none
	void setWords(const ScriptComplete::Words &w) { words = w; }
	void suggest(bool asked); // asked: also with nothing typed

protected:
	void changeEvent(QEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void keyPressEvent(QKeyEvent *event) override;

private:
	struct Numbers;
	int numbersWidth() const;
	void paintNumbers(QWidget *on);
	void take(const QString &insert);

	Numbers *numbers;
	int errorLine = 0;
	ScriptComplete::Words words;
	QCompleter *completer;
	QStandardItemModel *model;
};
