#pragma once

#include "Engine.hpp"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QLineEdit;
class QPlainTextEdit;

// "Data Source" (Title Editor): binds a title field to a data source — Data Source, Manage,
// Table, Column (Auto = the column named like the field), Row (Selected or a fixed row), Format
// ("{0}" = the value), a live Preview and "Apply to all Fields in this Title". docs/14.
class DataBindingDialog : public QDialog {
	Q_OBJECT

public:
	DataBindingDialog(Engine *engine, Input *input, const QString &field, QWidget *parent = nullptr,
			  const TitleBinding *initial = nullptr);

	TitleBinding binding() const;
	bool applyToAll() const;

private:
	void fillSources();
	void fillColumns();
	void updatePreview();

	Engine *engine;
	Input *input;
	QString field;
	QComboBox *source = nullptr;
	QComboBox *table = nullptr;
	QComboBox *column = nullptr;
	QComboBox *row = nullptr;
	QLineEdit *format = nullptr;
	QPlainTextEdit *preview = nullptr;
	QCheckBox *all = nullptr;
};
