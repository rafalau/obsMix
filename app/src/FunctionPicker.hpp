#pragma once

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

private:
	void filter(const QString &text);
	void select(QTreeWidgetItem *item);

	QLineEdit *search = nullptr;
	QTreeWidget *tree = nullptr;
	QString chosen;
};
