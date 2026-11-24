#pragma once

#include <QDialog>
#include <QJsonObject>

class QLabel;
class QPushButton;
class QTreeWidget;

// "Open Preset": before a preset opens, its inputs are listed (Type, Title, Path)
// with a tick each; inputs whose file is gone are in red with "One or more files are missing".
// Locate File points one to its new place (and fixes the other missing files found in that same
// folder, inputs and List items). Unticked inputs are left out; missing ones are not opened, except
// a List, which opens without the missing files (maybe empty). Open replaces the current inputs,
// Append adds these after them. docs/11.
class OpenPresetDialog : public QDialog {
	Q_OBJECT

public:
	OpenPresetDialog(const QString &path, const QJsonObject &project, QWidget *parent = nullptr);

	QJsonObject project() const { return edited; } // with "skip" and the located paths
	bool append() const { return appendChosen; }

private:
	void fill();
	void locate();
	void updateButtons();

	QJsonObject edited;
	QTreeWidget *list = nullptr;
	QLabel *message = nullptr;
	QPushButton *locateButton = nullptr;
	QPushButton *selectButton = nullptr;
	bool appendChosen = false;
};
