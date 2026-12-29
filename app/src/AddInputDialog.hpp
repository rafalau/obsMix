#pragma once

#include "PageDialog.hpp"

#include <QIcon>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

namespace Ndi {
class Previews;
}

class Engine;
struct Input;
class QCheckBox;
class QComboBox;
class QListWidget;
class QStackedWidget;

// "Input Select" (Add Input): input types on the left, the chosen type's page on the right,
// Number / OK / Cancel at the bottom. Only the types obsMix has are listed. docs/12.
class AddInputDialog : public PageDialog {
	Q_OBJECT

public:
	enum Page { Video, List, Camera, Ndi, Stream, Rtsp, PtzCamera, Desktop, Image, Photos, Slides, Colour, AudioInput, AudioFile, Title, Browser, Call, Raffle, Link, PageCount };

	// page < 0 opens on the type used last time.
	AddInputDialog(Engine *engine, int page, QWidget *parent = nullptr);
	~AddInputDialog() override;

	Input *created() const { return input; }
	// Input Settings > Change: the input made here replaces input `number` (Engine::replaceInput).
	void setChangeMode(int number);
	// Change of a capture: its device chosen on the Camera page once the list arrives.
	void preferCamera(const QString &deviceId) { preferredCamera = deviceId; }
	static int pageFor(int inputType); // the Add Input page of an InputType
	// A title file first in Title > Recent (saved in the Title Designer, picked with Browse).
	static void rememberTitle(const QString &path);

	void accept() override;

private:
	QCheckBox *audioInMixerBox(QWidget *parent);
	QWidget *filePage(int page, const QString &info, const QString &historyKey, const QString &filter);
	QWidget *listPage();
	QWidget *cameraPage();
	QWidget *ndiPage();
	QWidget *colourPage();
	QWidget *photosPage();
	QWidget *streamPage(); // AddInputStream.cpp
	QWidget *rtspPage();   // AddInputRtsp.cpp
	QWidget *ptzPage();    // AddInputPtz.cpp
	QWidget *desktopPage(); // AddInputDesktop.cpp
	QWidget *audioInputPage(); // AddInputAudio.cpp
	QWidget *browserPage();
	QWidget *callPage(); // AddInputCall.cpp
	QWidget *titlePage(); // AddInputTitle.cpp
	QWidget *rafflePage(); // AddInputRaffle.cpp
	QWidget *linkPage();   // AddInputLink.cpp
	static QIcon titleIcon();
	// Paths picked before on a page ("addInput/history/<key>"), most recent first.
	static QStringList history(const QString &key);
	static void remember(const QString &key, const QString &value);
	void showPage(int page);

	Engine *engine;
	Input *input = nullptr;
	QComboBox *number = nullptr;
	bool changeMode = false;
	QString preferredCamera;
	// Each page knows how to create its input (nullptr + a message when it cannot).
	std::function<Input *(QString *problem)> makers[PageCount];
	std::function<void()> onShow[PageCount];
	std::unique_ptr<Ndi::Previews> ndiPreviews; // live thumbnails while the NDI page is shown
};
