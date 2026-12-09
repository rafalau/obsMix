#pragma once

#include "Version.hpp"

#include <QJsonArray>
#include <QObject>
#include <QString>

class QNetworkAccessManager;
class QThread;
class QTimer;

// Updates (docs/43). Each release puts a small manifest (version, build, what changed, the installer's address and
// SHA-256) at a fixed address; its address comes with the installer (update-url.txt next to obsmix.exe), so a
// build without it never asks. obsMix reads it 20 s after starting and every 6 hours, never on air in any way that
// matters: one small asynchronous request. A newer build shows UPDATE on top; the operator downloads it (on a
// thread of its own, checked against the SHA-256) and installs when they choose: obsMix closes, the installer
// runs on its own and opens obsMix again.
class Updater : public QObject {
	Q_OBJECT

public:
	struct Release {
		QString version;
		int build = 0;
		QString url, sha256;
		QJsonArray history; // [{version, build, date, notes}], newest first
	};
	enum class State { Idle, Downloading, Ready, Failed };

	explicit Updater(QObject *parent);
	~Updater() override;
	static Updater *instance() { return current; }

	bool configured() const { return !manifestUrl.isEmpty(); }
	void check(bool manual = false);
	bool available() const { return latest.build > OBSMIX_BUILD; }
	const Release &release() const { return latest; }
	// What changed from this build up to the new one, as Markdown.
	QString changes() const;

	void download();
	State state() const { return downloadState; }
	QString problem() const { return failure; }
	QString lastCheckError() const { return checkError; } // after checked(): why there is no answer
	// Starts the installer (silent, opens obsMix again). False with problem() when it could not start.
	bool install();

signals:
	void checked(bool manual);    // the manifest was read (or could not be: manual tells the operator)
	void progress(qint64 done, qint64 total);
	void stateChanged();

private:
	void downloaded(const QString &path, const QString &error);

	static inline Updater *current = nullptr;
	QString manifestUrl;
	QNetworkAccessManager *http = nullptr;
	QTimer *timer = nullptr;
	Release latest;
	State downloadState = State::Idle;
	QString failure, setupPath;
	QThread *worker = nullptr;
	QString checkError;
};
