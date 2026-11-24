#pragma once

#include <QStringList>
#include <QWidget>

#include <atomic>
#include <memory>

class Engine;
struct Input;
class QCheckBox;
class QComboBox;
class QLabel;
class QListWidget;

// "SlideShow Settings" of a Photos input (docs/19): time on each photo, effect and its
// duration, borders, order, and the photos themselves (click one to show it). Not modal: it can
// stay open on another screen while the show runs.
class PhotosWindow : public QWidget {
	Q_OBJECT

public:
	// Opens the input's window, or brings it to the front if it is already open.
	static void showFor(Engine *engine, Input *input, QWidget *parent);
	~PhotosWindow() override;

private:
	PhotosWindow(Engine *engine, Input *input, QWidget *parent);
	void apply();          // the controls → the input's settings
	void rebuild();        // the folder's photos changed
	void showCurrent();    // the photo on screen is the selected one
	void loadThumbnails(); // on a worker thread, one by one

	Engine *engine;
	int inputId;
	QComboBox *seconds = nullptr, *effect = nullptr, *duration = nullptr, *fit = nullptr, *order = nullptr;
	QCheckBox *thumbnails = nullptr;
	QLabel *count = nullptr;
	QListWidget *photos = nullptr;
	class QStyledItemDelegate *thumbDelegate = nullptr, *nameDelegate = nullptr;
	QStringList shownFiles;
	bool thumbnailsShown = true;
	bool updating = false;
	std::shared_ptr<std::atomic<bool>> cancelLoad; // set when the thumbnails being read are not needed
};
