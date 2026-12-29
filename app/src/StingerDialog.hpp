#pragma once

#include "TransitionEffects.hpp"

#include <QDialog>
#include <QImage>
#include <functional>
#include <memory>

class QLabel;
class QLineEdit;
class QPushButton;
class QSlider;
class QSpinBox;
class StingerPicture;
class VideoFrames;
class QFormLayout;
class Engine;
struct StingerTitle;

// A stinger, of a transition button or of a List: its video, or a title (.gtzip / .obstitle) played in then out, and
// the moment the picture underneath switches, chosen by looking at it (docs/36). A title's pictures can be changed,
// typed or tied to a data source. `engine` and `apply`: Apply puts the changes on air without closing.
class StingerDialog : public QDialog {
	Q_OBJECT

public:
	StingerDialog(const QString &title, const StingerSettings &settings, QWidget *parent, Engine *engine = nullptr,
		      std::function<void(const StingerSettings &)> apply = {});

	StingerSettings settings() const;  // what OK applies
	bool removed() const { return removing; } // Remove was clicked: the button has no stinger any more

private:
	void openVideo();
	void openTitle(const QString &file, bool newFile);
	void titleOpened(const std::shared_ptr<StingerTitle> &title, bool newFile);
	void renderTitle();
	void stepFrame(int direction);
	void showPoint();
	void applyCurrentChanges();
	void editImageBinding(const QString &field);

	Engine *engine = nullptr;
	std::function<void(const StingerSettings &)> applyChanges;
	QHash<QString, QJsonObject> imageBindings; // picture field -> its data source binding
	QHash<QString, QString> imageValues;       // picture field -> the file chosen for it
	QHash<QString, QString> previewValues;     // what the preview shows (the bindings resolved)
	QString openedFile;
	int titleLoads = 0; // the latest title being opened (an older one that finishes later is dropped)
	std::shared_ptr<StingerTitle> shownTitle;
	bool rendering = false;
	int renderWanted = -1; // the moment to draw once the drawing in progress is done
	QWidget *imageFields = nullptr;
	QFormLayout *imageLayout = nullptr;
	QLabel *applyState = nullptr;
	VideoFrames *frames;
	StingerPicture *picture;
	QLineEdit *path;
	QSlider *slider;
	QSpinBox *point;
	QLabel *moment;
	QPushButton *previous, *next;
	qint64 lengthMs = -1;
	double frameMs = 40.0;
	bool removing = false;
};
