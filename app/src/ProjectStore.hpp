#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QThreadPool>

#include <functional>

class Engine;
class QTimer;

// Keeps the project on disk so obsMix reopens with the last inputs and settings, also after a
// crash or power cut: the project is saved a moment after any change (the file is written on a
// worker thread; the UI thread only builds the JSON) and once more on quit. docs/11.
class ProjectStore : public QObject {
	Q_OBJECT

public:
	explicit ProjectStore(Engine *engine, QObject *parent = nullptr);
	~ProjectStore() override;

	// Window state saved with the project (category names...).
	std::function<QJsonObject()> uiState;
	std::function<void(const QJsonObject &)> applyUiState;
	// Before a project opens: lets the operator find files that moved (MissingFilesDialog) and
	// returns the project with them relinked. Not set: missing files are left out.
	std::function<QJsonObject(const QString &name, const QJsonObject &project)> locateMissing;

	static QString lastProjectPath();
	// Reopens the last project. *notice gets anything the operator should know (missing files,
	// a project that could not be opened). If obsMix died while reopening it last time, the file
	// is set aside and obsMix starts empty instead of failing again.
	void restore(QString *notice);
	// From now on, changes are saved by themselves.
	void startAutosave();
	// Saves right away and waits for the write (on quit).
	void saveNow();

	// Preset buttons. The preset file in use is remembered between sessions; "Last" is the
	// most recently opened or saved preset.
	QString presetFile() const { return currentPreset; }
	QString lastPreset() const;
	void newProject();
	bool openPreset(const QString &path, QString *notice);
	// Open Preset window (docs/11): read the file, let the operator choose, then open or append.
	bool readPreset(const QString &path, QJsonObject *project, QString *notice);
	void openProject(const QString &path, QJsonObject project, bool append, QString *notice);
	void savePreset(const QString &path); // written in the background; failures → saveFailed

signals:
	void presetChanged();
	void saveFailed(const QString &message);
	void presetSaved(const QString &path); // savePreset finished writing (not the autosave)

private:
	bool load(const QByteArray &json, const QString &name, QString *notice);
	void loadObject(const QJsonObject &project, QString *notice, bool withUi);
	void rememberPreset(const QString &path);
	QByteArray currentJson() const;
	void saveIfChanged();
	void write(const QByteArray &json);

	Engine *engine;
	QTimer *timer = nullptr;
	QByteArray lastSaved;
	QString currentPreset;
	QThreadPool writer; // one thread: writes happen in order
};
