#pragma once

#include "Title.hpp"

#include <QDialog>
#include <QHash>
#include <QVector>

class Engine;
struct Input;
class QAction;
class QLabel;
class QLineEdit;
class QFontComboBox;
class QDoubleSpinBox;
class QButtonGroup;
class QComboBox;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QStackedWidget;

// "Title Editor" (right-click a Title input): the title's fields on the left (text and
// images), the selected field's editor on the right, Live (typing goes on air at once) and
// presets (the values of every field; a click recalls one, Save Preset keeps what was edited in it). Non-modal, one per input. docs/14.
class TitleEditor : public QDialog {
	Q_OBJECT

public:
	TitleEditor(Engine *engine, Input *input, QWidget *parent = nullptr);

protected:
	void closeEvent(QCloseEvent *event) override;

private:
	void loadFields();
	void selectField(int row);
	void applyPending();
	QString styleKey() const;
	void showTextStyle();
	void changeTextStyle(const QString &property, const QJsonValue &value);
	QString currentValue(const Title::Field &field) const;
	void refreshPresets(int select = -1); // select: the preset the fields show afterwards (-1 = none)
	QHash<QString, QString> editedPreset() const; // the open preset with what the fields show now
	void updateSavePreset();
	QString presetText(const QHash<QString, QString> &values) const;
	void editBinding();
	void editTimeBinding(bool countdown); // Date / Time or Countdown for the current field

	Engine *engine;
	Input *input;
	QVector<Title::Field> fields;
	int current = -1;
	bool pending = false; // typed with Live off, not applied yet
	bool loading = false;
	bool stylePending = false;
	QJsonObject queuedStyle;
	QWidget *styleRow = nullptr;
	QFontComboBox *fontFamily = nullptr;
	QDoubleSpinBox *fontSize = nullptr;
	QToolButton *fontBold = nullptr, *fontItalic = nullptr, *fontColor = nullptr;
	QButtonGroup *fontAlign = nullptr; // left / centre / right / justify (the id is the Qt alignment)

	QListWidget *fieldList = nullptr;
	QPushButton *live = nullptr;
	QLabel *heading = nullptr;
	QLabel *boundNote = nullptr;
	QPushButton *dataButton = nullptr;
	QAction *unlinkAction = nullptr;
	QWidget *countdownRow = nullptr; // Start / Pause / Reset of a countdown field
	int shownRow = -1;
	QStackedWidget *editors = nullptr;
	QPlainTextEdit *textEdit = nullptr;
	QLineEdit *imagePath = nullptr;
	QListWidget *presetList = nullptr;
	QPushButton *savePreset = nullptr;
	int openPreset = -1; // the preset clicked (or just added): the one Save Preset writes
	class QTimer *typingTimer = nullptr;
	static constexpr int TypingPauseMs = 600; // Live + change animation: sent after this pause in typing
};
