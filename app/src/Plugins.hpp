#pragma once

// Loads the plugins (docs/47): every library in obsmix-plugins/ next to obsmix.exe, unless turned off in
// Settings > Plugins (from the next start). One that fails to load is left out and listed with the reason.

#include <QString>
#include <QVector>

class Engine;
class QWidget;
class MainWindow;

namespace Plugins {

struct Info {
	QString file;    // obsmix-plugin-gado.dll
	QString name;    // the plugin's own name ("" when it did not load)
	QString version;
	bool enabled = true;
	bool loaded = false;
	bool hasSettings = false;
	QString problem; // why it did not load
};

QString folder();
void loadAll(Engine *engine, MainWindow *window); // once, after the window is up
void stopAll();                                     // obsMix is closing
QVector<Info> list();
void setEnabled(const QString &file, bool on); // from the next start
void showSettings(const QString &file, QWidget *parent);

} // namespace Plugins
