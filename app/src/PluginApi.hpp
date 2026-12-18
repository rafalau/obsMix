#pragma once

// obsMix plugins (docs/47): features not everyone needs, installed apart. A plugin is a Qt plugin library
// (obsmix-plugins/<name>.dll / .so next to obsmix.exe) built with the same obsMix and Qt; obsMix loads every
// one it finds at start (Settings > Plugins turns one off) and hands it a Host to reach obsMix through.
// Everything runs on the interface thread: a plugin keeps disk and network on its own threads, like obsMix.

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>
#include <QtPlugin>

class QWidget;

namespace obsmix {

// An input as a plugin sees it. fields: a title's text fields (other inputs: empty).
struct PluginInput {
	QString key;    // stable while the project is open: what run() takes as Input
	QString number; // "5", "H2"
	QString name;
	bool title = false;
	QStringList fields;
};

class Host {
public:
	virtual ~Host() = default;

	// A panel beside List and Audio Mixer: its tab is `title`; it can float in its own window and come back,
	// like them (where it was is kept). obsMix owns the widget from here on.
	virtual void addPanel(const QString &title, QWidget *panel) = 0;
	// A function of obsMix's API (docs/15), as a shortcut or a script runs it: SetText with Input, SelectedName
	// and Value, Cut, OverlayInput1In... False with the reason when it cannot.
	virtual bool run(const QString &function, const QMap<QString, QString> &params, QString *error = nullptr) = 0;
	virtual QList<PluginInput> inputs() const = 0;
	// JSON for a GC or other program to read: served at http://IP:8088/api/plugin/<name> (obsMix's API port)
	// until published again. Cheap: call it on every change.
	virtual void publishJson(const QString &name, const QByteArray &json) = 0;
	virtual QString jsonUrl(const QString &name) const = 0; // on this computer; empty while the API is off
	// The rows of an Excel (.xlsx) or CSV file, the first one included, as obsMix's Data Sources read them.
	// Reads the disk: call it on a worker thread.
	virtual QList<QStringList> readTable(const QString &path, QString *error = nullptr) const = 0;
	virtual QString dataFolder() const = 0; // this plugin's own folder for its files (created)
	virtual QWidget *mainWindow() const = 0; // parent for dialogs
	virtual void log(const QString &text) const = 0;
	virtual QString language() const = 0; // "en" or "pt-BR" (Settings > Display): the plugin's own texts follow it
};

class Plugin {
public:
	virtual ~Plugin() = default;
	virtual QString name() const = 0;    // as Settings > Plugins shows it
	virtual QString version() const = 0;
	virtual void start(Host *host) = 0; // once, after the main window is up
	virtual void stop() {}              // obsMix is closing (the panel is still there)
};

} // namespace obsmix

// Raised when Host or Plugin change: an older plugin is not loaded (Settings > Plugins says so).
#define OBSMIX_PLUGIN_IID "com.obsmix.Plugin/1"
Q_DECLARE_INTERFACE(obsmix::Plugin, OBSMIX_PLUGIN_IID)
