#pragma once

#include <QWidget>

class Engine;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStackedLayout;
class QTreeWidget;
struct Input;

// The "List" editing tab, shown in the right-hand panel next to the Audio Mixer
// (Edit Items in an input's right-click menu). Toggles Auto Next / Auto First / Loop /
// Interlaced, buttons Add, Edit, Remove, Shuffle, Export and ▲▼, a checkbox per item
// (unchecked = skipped), each item's duration and the time left in the whole list.
class ListPanel : public QWidget {
	Q_OBJECT

public:
	explicit ListPanel(Engine *engine, QWidget *parent = nullptr);

	void setInput(Input *input);
	Input *input() const;
	void refresh();
	void setAlwaysOnTop(bool on);

signals:
	// Its Transition button. The window belongs to the main window, not to this panel: floated, the panel is in a
	// window of its own, and one opened from there would outlive obsMix.
	void transitionRequested(Input *input);
	void alwaysOnTopRequested(bool on);

protected:
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private:
	void syncSelector();
	void rebuildItems(Input *in);
	void applyFilter();
	void updateLive(Input *in);
	void applyCheckboxes();
	void addFiles();
	void editSelected();
	void removeSelected();
	void shuffle();
	void exportM3u();
	void moveSelected(int delta);

	Engine *engine;
	int inputId = 0;
	QString itemsSignature;
	bool rebuilding = false;

	QStackedLayout *pages = nullptr;
	QComboBox *selector = nullptr;
	QStringList selectorLabels;
	QList<int> selectorIds;
	QPushButton *autoNext = nullptr;
	QPushButton *autoFirst = nullptr;
	QPushButton *loop = nullptr;
	QPushButton *interlaced = nullptr;
	QSpinBox *imageSeconds = nullptr;
	QPushButton *transition = nullptr; // between items (ListTransitionDialog)
	QLineEdit *filter = nullptr;
	QPushButton *prefixOnly = nullptr, *alwaysOnTop = nullptr;
	int previewShown = -1; // the input on Preview last time (the panel follows a List put there)
	QTreeWidget *items = nullptr;
};
