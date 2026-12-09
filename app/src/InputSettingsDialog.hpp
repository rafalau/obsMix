#pragma once

#include "PageDialog.hpp"

#include <QStringList>

#include <functional>

class Engine;
class QComboBox;
struct Input;

// "Input Settings" (the cog on an input): menu on the left, Close at the bottom. Pages:
// General (name, category, the source, audio; docs/13), Position and Layers
// (InputSettingsPosition.cpp, docs/16). Changes apply right away.
class InputSettingsDialog : public PageDialog {
	Q_OBJECT

public:
	InputSettingsDialog(Engine *engine, Input *input, const QStringList &categoryNames, QWidget *parent = nullptr);
	// Inputs that can drive a PTZ camera (cameras, NDI, streams...; and PTZ positions).
	static bool hasPtzPage(const Input *input);
	void showPtzPage();

signals:
	void categoryChanged();
	void audioSettingsRequested(Input *input);
	void editListRequested(Input *input);
	void interactRequested(Input *input);
	void titleEditorRequested(Input *input);
	void slideShowRequested(Input *input);
	void raffleRequested(Input *input);
	void changeRequested(Input *input); // "Change"
	void cloneRequested(Input *input); // the window closes, the copy is made and its settings open

protected:
	// Enter in a number / text field confirms that field; it must not close the window.
	void keyPressEvent(QKeyEvent *event) override;

private:
	QWidget *generalPage(const QStringList &categoryNames);
	QWidget *colourAdjustPage(); // InputSettingsColour.cpp (docs/18)
	QWidget *colourKeyPage();
	QWidget *positionPage();
	QWidget *layersPage();
	QWidget *ptzPage(); // InputSettingsPtz.cpp (docs/26)
	QWidget *triggersPage(); // InputSettingsTriggers.cpp (docs/35)
	QWidget *linkPage();     // InputSettingsLink.cpp: what an obsMix Link input receives (docs/42)
	QWidget *cameraPage(); // InputSettingsCamera.cpp: the webcam's exposure, white balance, focus... (docs/12)
	// The PTZ page's "PTZ Picture" tab (InputSettingsPtzPicture.cpp): the camera's exposure, colour... (docs/26);
	// `address`: the camera IP typed at the top of the PTZ page.
	QWidget *ptzPictureTab(std::function<QString()> address);
	void showLayer(int layer); // Position page on the main picture (0) or a layer (1..10)

	Engine *engine;
	Input *input;
	int positionPageIndex = -1;
	int ptzPageIndex = -1;
	QComboBox *positionLayer = nullptr;      // Position: Main, Layer 1..10
	std::function<void()> refreshPosition;   // shows the chosen picture's placement
	std::function<void()> refillLayerNames;  // the layer names in positionLayer
};
