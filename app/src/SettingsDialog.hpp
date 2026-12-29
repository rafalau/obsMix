#pragma once

#include "PageDialog.hpp"

#include <functional>
#include <vector>

class Engine;

// "Settings": menu of pages on the left, OK / Cancel at the bottom. Only what obsMix has
// is listed; changes are applied on OK. docs/13.
class SettingsDialog : public PageDialog {
	Q_OBJECT

public:
	enum Page { Display, Outputs, Recording, Audio, AudioOutputs, Api, PtzBridge, Shortcuts, Scripting, PluginsPage, About, PageCount };

	SettingsDialog(Engine *engine, Page page, QWidget *parent = nullptr);

	void accept() override;

private:
	QWidget *displayPage();
	QWidget *outputsPage(); // SettingsOutputs.cpp
	QWidget *recordingPage();
	QWidget *audioPage();
	QWidget *audioOutputsPage();
	QWidget *apiPage(); // SettingsApi.cpp
	QWidget *ptzBridgePage(); // SettingsPtzBridge.cpp
	QWidget *aboutPage();
	QWidget *pluginsPage();

	Engine *engine;
	std::vector<std::function<void()>> applyChanges; // run on OK
};
