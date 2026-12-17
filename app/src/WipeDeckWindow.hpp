#pragma once

#include <QDialog>
#include <QStringList>

class Engine;
class QDragEnterEvent;
class QDropEvent;
class QHideEvent;
class QLabel;
class QCheckBox;
class QComboBox;
class QLineEdit;
class QListWidget;
class QPushButton;
class QTimer;
class VideoFrames;
struct Input;
struct LayerLayout;
struct WipeOptions;

// Wipe Deck (docs/45): the deck's videos as tiles, or the videos of one of the project's Lists (chosen on top). A click
// picks one (numbered in the order picked; from any of them), 2 to 8 and Create make a new input showing them side by
// side, in a loop. Below, the background (an input or asset of the project), captions and border of the next one. Then others can be picked for the next
// one: the wipes already made stay as they are. The "Wipe Deck" button of the bottom bar.
class WipeDeckWindow : public QDialog {
	Q_OBJECT

public:
	WipeDeckWindow(Engine *engine, QWidget *parent = nullptr);
	static WipeDeckWindow *showWindow(Engine *engine, QWidget *parent);
	// Edit Wipe (the input's menu): the same window with that wipe's videos picked; Apply changes them in it.
	static WipeDeckWindow *editWipe(Engine *engine, Input *wipe, QWidget *parent);
	void startEdit(Input *wipe);
	void stopEdit();

	void addPaths(const QStringList &paths); // videos, and folders with their videos (read on a worker thread)
	void toggle(const QString &path);        // picks it (from the deck or a List), or lets it go
	Input *create(); // or, editing, applies (the wipe); closes the window
	void showList(const Input *list);        // its videos as the tiles (nullptr: the deck); its active one picked first
	int tileCount() const;
	void setView(int view); // 0 large icons, 1 small icons, 2 list (only this window: the saved choice stays)
	int currentView() const;
	int shownListId() const; // the List whose videos are shown (0: the deck)
	void setFilter(const QString &text);     // only the videos whose name has it
	int visibleTiles() const;
	const QStringList &picks() const { return picked; }
	void reset(); // empties the deck and the picks (the wipes already made stay)
	void setOptions(const WipeOptions &options); // what the next one gets (the saved choice stays)

signals:
	void created(Input *input);

protected:
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dropEvent(QDropEvent *event) override;
	void hideEvent(QHideEvent *event) override;

private:
	void refill();
	void showPicked();
	const LayerLayout *chosenLayout() const;
	void nextPicture(); // the tiles' pictures, one video at a time
	void fillBackgrounds(); // the project's inputs and assets
	void fillSources();          // the deck and the project's Lists, in the box on top
	QString listsNow() const;    // the Lists and their videos (the tiles follow a change)
	QStringList shownVideos() const;
	bool known(const QString &path) const; // in the deck or a List
	void sourceChosen();                    // the box on top changed
	void applyFilter();
	void applyView();

	Engine *engine;
	QListWidget *tiles = nullptr;
	QListWidget *layouts = nullptr;
	QLabel *info = nullptr;
	QPushButton *createButton = nullptr;
	QPushButton *removeButton = nullptr;
	QComboBox *sourceBox = nullptr;
	QLineEdit *filterEdit = nullptr;
	QComboBox *viewBox = nullptr;
	int viewMode = 0;
	QComboBox *backgroundBox = nullptr;
	QCheckBox *captionsBox = nullptr;
	QCheckBox *borderBox = nullptr;
	QString lastLists;
	int editing = 0;            // the wipe being edited (its input id), 0 = making new ones
	QStringList editVideos;     // its videos when the edit began
	bool layoutChosen = false;  // a layout clicked while editing: the windows move to it
	QStringList picked;
	int layoutsFor = -1; // how many videos the layouts shown are for

	VideoFrames *frames = nullptr;
	QTimer *frameWait = nullptr; // a file that does not answer is skipped
	QStringList toRead;
	QString reading;
};
