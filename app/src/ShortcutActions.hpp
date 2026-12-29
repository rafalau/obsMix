#pragma once

// What a shortcut does (docs/27): a line for each action, with its function, Input and Value side by side. They
// run in order with the same key. Step 2 of the shortcut's editor.

#include "Shortcuts.hpp"

#include <QVector>
#include <QWidget>

#include <functional>

class Engine;
class FunctionSelect;
class QComboBox;
class QLabel;
class QPushButton;
class QVBoxLayout;
class ValueEdit;

class ShortcutActions : public QWidget {
public:
	ShortcutActions(Engine *engine, const QVector<ShortcutAction> &start, QWidget *parent);

	QVector<ShortcutAction> actions() const; // the ones with a function, in order
	QString problem() const; // why it cannot be saved; empty: nothing is missing

	std::function<void()> onChange;
	std::function<void()> onAdded; // a line more: the window scrolls to it

private:
	struct Line {
		QWidget *widget;
		QLabel *number;
		FunctionSelect *function;
		QComboBox *input;
		QComboBox *virtualPosition;
		ValueEdit *value;
		QLabel *does;
		QPushButton *up, *down, *remove;
	};

	static ShortcutAction actionOf(const Line &line);
	void add(const ShortcutAction &action);
	void moveLine(QWidget *widget, int by);
	int indexOf(QWidget *widget) const;
	void refresh();
	void fillVirtualPositions();

	Engine *engine;
	QVector<Line> items;
	QVBoxLayout *lines = nullptr;
	QPushButton *another = nullptr;
};
