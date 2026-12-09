#pragma once

// What a shortcut does (docs/27): one function with its Input and Value, or several that run in order with the
// same key. The steps 2 and 3 of the shortcut's editor.

#include "Shortcuts.hpp"

#include <QVector>
#include <QWidget>

#include <functional>

class Engine;
class ActionForm;
class QLabel;
class QPushButton;
class QVBoxLayout;

class ShortcutActions : public QWidget {
public:
	ShortcutActions(Engine *engine, const QVector<ShortcutAction> &start, QWidget *parent);

	QVector<ShortcutAction> actions() const; // the ones with a function, in order
	QString problem(); // why it cannot be saved (that action is shown); empty: nothing is missing

	std::function<void()> onChange;
	std::function<void()> onAdded; // a new, empty action is shown: the window scrolls to it

private:
	// One action: its line in the list (shown when there is more than one) and the form that edits it.
	struct Item {
		QWidget *line;
		QPushButton *card;
		QLabel *number, *function, *detail;
		QPushButton *up, *down, *remove;
		ActionForm *form;
	};

	void add(const ShortcutAction &action);
	void moveAction(QWidget *line, int by);
	int indexOf(QWidget *line) const;
	void showAction(int index);
	void refresh();

	Engine *engine;
	QVector<Item> items;
	int current = 0;
	QWidget *list = nullptr;
	QVBoxLayout *lines = nullptr, *forms = nullptr;
	QPushButton *another = nullptr;
};
