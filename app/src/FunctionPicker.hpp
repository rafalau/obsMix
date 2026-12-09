#pragma once

#include "ApiFunctions.hpp"

#include <QComboBox>
#include <QString>
#include <QWidget>

class QLineEdit;
class QTreeWidget;
class QTreeWidgetItem;

// Choosing an API function by typing (Shortcuts, Triggers): a search box over the functions by group,
// each with what it does (ApiFunctions::usage). Every word typed must appear in the name, the group or
// the description ("master bus", "volume", "overlay 2").
class FunctionPicker : public QWidget {
	Q_OBJECT

public:
	explicit FunctionPicker(const QString &current, QWidget *parent = nullptr);
	QString function() const { return chosen; }
	// Chooses a function by its name (the quick buttons); the search is cleared to show it.
	void setFunction(const QString &name);

signals:
	void changed(const QString &function);
	void picked(const QString &function); // clicked, or Enter

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void filter(const QString &text);
	void select(QTreeWidgetItem *item);

	QLineEdit *search = nullptr;
	QTreeWidget *tree = nullptr;
	QString chosen;
};

// A select the mouse wheel does not change: over it, the window scrolls.
class SelectBox : public QComboBox {
public:
	using QComboBox::QComboBox;

protected:
	void wheelEvent(QWheelEvent *e) override;
};

// The functions as a select: it opens the functions under it, with the search box ready to type in.
class FunctionSelect : public SelectBox {
	Q_OBJECT

public:
	explicit FunctionSelect(const QString &current, QWidget *parent = nullptr);
	QString function() const { return chosen; }
	void setFunction(const QString &name);
	void showPopup() override;

signals:
	void changed(const QString &function);

private:
	QString chosen;
};

// The Value of a function: a text box, or the list of the project's scripts for ScriptStart / ScriptStop.
class ValueEdit : public QWidget {
	Q_OBJECT

public:
	explicit ValueEdit(const QString &value, QWidget *parent = nullptr);
	void setUsage(const ApiFunctions::Usage &usage);
	QString value() const;

private:
	QLineEdit *text = nullptr;
	QComboBox *scripts = nullptr;
	bool script = false;
	bool started = false; // the first usage is the saved function's
};
