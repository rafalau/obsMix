#pragma once

#include <QDialog>
#include <QStringList>

class Engine;
class QDragEnterEvent;
class QDropEvent;
class QLabel;
class QListWidget;
class QPushButton;
class QTimer;
class VideoFrames;
struct Input;
struct LayerLayout;

// Wipe Deck (docs/45): the project's videos as tiles. A click picks one (numbered in the order picked), 2 to 8 of
// them and Create make a new input showing them side by side, in a loop. Then others can be picked for the next
// one: the wipes already made stay as they are. The "Wipe Deck" button of the bottom bar.
class WipeDeckWindow : public QDialog {
	Q_OBJECT

public:
	WipeDeckWindow(Engine *engine, QWidget *parent = nullptr);
	static WipeDeckWindow *showWindow(Engine *engine, QWidget *parent);

	void addPaths(const QStringList &paths); // videos, and folders with their videos (read on a worker thread)
	void toggle(const QString &path);        // picks it, or lets it go
	Input *create();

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

	Engine *engine;
	QListWidget *tiles = nullptr;
	QListWidget *layouts = nullptr;
	QLabel *info = nullptr;
	QPushButton *createButton = nullptr;
	QPushButton *removeButton = nullptr;
	QStringList picked;
	int layoutsFor = -1; // how many videos the layouts shown are for

	VideoFrames *frames = nullptr;
	QTimer *frameWait = nullptr; // a file that does not answer is skipped
	QStringList toRead;
	QString reading;
};
