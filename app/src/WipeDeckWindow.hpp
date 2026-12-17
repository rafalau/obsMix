#pragma once

#include <QDialog>
#include <QStringList>

class Engine;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QCheckBox;
class QListWidget;
class QPushButton;
class QTimer;
class VideoFrames;
struct Input;
struct LayerLayout;
struct WipeOptions;

// Wipe Deck (docs/45): the deck's videos and the project's Lists as tiles. A click picks one (numbered in the order
// picked), 2 to 8 of them and Create make a new input showing them side by side; the videos in a loop, the Lists as
// they play (no second player: less memory). Below, the background picture, captions and border of the next one. Then others can be picked for the next
// one: the wipes already made stay as they are. The "Wipe Deck" button of the bottom bar.
class WipeDeckWindow : public QDialog {
	Q_OBJECT

public:
	WipeDeckWindow(Engine *engine, QWidget *parent = nullptr);
	static WipeDeckWindow *showWindow(Engine *engine, QWidget *parent);

	void addPaths(const QStringList &paths); // videos, and folders with their videos (read on a worker thread)
	void toggle(const QString &key);         // picks it (a video's path or listKey()), or lets it go
	Input *create();
	static QString listKey(const Input *list);
	void setOptions(const WipeOptions &options); // what the next one gets (the saved choice stays)

signals:
	void created(Input *input);

protected:
	void dragEnterEvent(QDragEnterEvent *event) override;
	void dropEvent(QDropEvent *event) override;

private:
	void refill();
	void showPicked();
	const LayerLayout *chosenLayout() const;
	void nextPicture(); // the tiles' pictures, one video at a time
	void showBackground();
	QString listsShown() const; // the project's Lists as the tiles show them (refilled when it changes)

	Engine *engine;
	QListWidget *tiles = nullptr;
	QListWidget *layouts = nullptr;
	QLabel *info = nullptr;
	QPushButton *createButton = nullptr;
	QPushButton *removeButton = nullptr;
	QCheckBox *listsBox = nullptr;
	QPushButton *backgroundButton = nullptr;
	QPushButton *noBackground = nullptr;
	QCheckBox *captionsBox = nullptr;
	QCheckBox *borderBox = nullptr;
	QString background;
	QString lastLists;
	QStringList picked;
	int layoutsFor = -1; // how many videos the layouts shown are for

	VideoFrames *frames = nullptr;
	QTimer *frameWait = nullptr; // a file that does not answer is skipped
	QStringList toRead;
	QString reading;
};
