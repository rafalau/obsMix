#pragma once

// obsMix plugins (docs/47): features not everyone needs, installed apart. A plugin is a Qt plugin library
// (obsmix-plugins/<name>.dll / .so, beside bin) built with the same obsMix and Qt; obsMix loads every
// one it finds at start (Settings > Plugins turns one off) and hands it a Host to reach obsMix through.
// Everything runs on the interface thread: a plugin keeps disk and network on its own threads, like obsMix.

#include <QList>
#include <functional>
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

// A plugin's own recording (Host::startRecording): beside obsMix's Record button, independent of it.
struct RecordSettings {
	int output = 1;    // Output 1-4
	int width = 0;     // 0: the output's size
	int height = 0;
	int videoKbps = 8000;
	int audioKbps = 160;
};

// Something a shortcut of the plugin can do (Host::setActions).
struct PluginAction {
	QString id;    // "bid": kept in the shortcuts' file
	QString group; // "Bids": actions of a group come together in the list
	QString name;  // "Bid"
	bool number = false; // each key brings a number the operator chooses (+10, -20...), given to run and face
};
// What a Stream Deck key with the action shows now; on: red, as a tally.
struct KeyFace {
	QString title;
	bool on = false;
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
	// One recording at a time, to path (.mp4); false with the reason. stop: done(path) once the file is closed
	// (empty path: nothing was recording).
	virtual bool startRecording(const QString &path, const RecordSettings &settings, QString *error = nullptr) = 0;
	virtual void stopRecording(std::function<void(const QString &path)> done) = 0;
	virtual bool recordingNow() const = 0;
	// The same, of the Output without any overlay (a recording of its own, at the same time as the one above).
	virtual bool startCleanRecording(const QString &path, const RecordSettings &settings,
					 QString *error = nullptr) = 0;
	virtual void stopCleanRecording(std::function<void(const QString &path)> done) = 0;
	virtual bool cleanRecordingNow() const = 0;
	// The plugin's panel floating in its own window kept above the others (on) or back in its tab.
	virtual void setPanelAlwaysOnTop(QWidget *panel, bool on) = 0;
	// The List of the project made from this folder, kept in sync with it (new files come in by themselves):
	// made now if there is none. Returns its input key.
	virtual QString folderList(const QString &folder) = 0;
	// The rows of an Excel (.xlsx) or CSV file, the first one included, as obsMix's Data Sources read them.
	// Reads the disk: call it on a worker thread.
	virtual QList<QStringList> readTable(const QString &path, QString *error = nullptr) const = 0;
	// Shortcuts of the plugin's own (keyboard, MIDI, Stream Deck), apart from obsMix's: kept in its folder, the same
	// in every preset. Call it once, in start(). run: the key was pressed; face: asked a few times a second.
	virtual void setActions(const QList<PluginAction> &actions, std::function<void(const QString &id, int number)> run,
				std::function<KeyFace(const QString &id, int number)> face) = 0;
	// The page where the operator gives them keys, to put in the plugin's settings window (null before setActions).
	// A modal window of the plugin that should still get these keys: setProperty("pluginShortcuts", true).
	virtual QWidget *shortcutsPage(QWidget *parent) = 0;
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
	// Its settings window: a Settings... button in Settings > Plugins.
	virtual bool hasSettings() const { return false; }
	virtual void showSettings(QWidget *parent) { Q_UNUSED(parent); }
};

} // namespace obsmix

// The number is also in plugin-api.txt of the installed obsMix: a plugin's installer asks for the same one.
// Raised when Host or Plugin change: an older plugin is not loaded (Settings > Plugins says so).
#define OBSMIX_PLUGIN_IID "com.obsmix.Plugin/3"
Q_DECLARE_INTERFACE(obsmix::Plugin, OBSMIX_PLUGIN_IID)
