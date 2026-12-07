#pragma once

#include "ScriptComplete.hpp"

#include <QJsonArray>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVector>

#include <deque>
#include <memory>
#include <mutex>

class Engine;
class QThread;

struct Script {
	QString name;
	QString code;
};

// The console the scripts write to (any thread), the last lines only.
struct ScriptConsole {
	struct Line {
		QString text;
		bool error = false;
	};
	static constexpr size_t MaxLines = 500;
	std::mutex mutex;
	std::deque<Line> lines;
	bool told = false; // the interface was told and has not looked yet
};

struct ScriptRun; // ScriptRun.hpp

// Scripts in JavaScript (docs/40; Settings > Scripting), saved with the project. Each one runs on a thread of
// its own (ScriptRun.cpp); what it asks of obsMix is done on the interface thread, one call at a time, like a
// click. Stopping never waits for the script. This object lives on the interface thread.
class Scripts : public QObject {
	Q_OBJECT

public:
	explicit Scripts(Engine *engine, QObject *parent = nullptr);
	~Scripts() override;
	static Scripts *instance() { return current; }

	const QVector<Script> &list() const { return items; }
	void setList(const QVector<Script> &list) { items = list; }
	QStringList names() const;
	QJsonArray toJson() const;
	void fromJson(const QJsonArray &array); // another project: what runs is stopped

	// By name (ScriptStart / ScriptStop). A script already running is not started again.
	bool start(const QString &name, QString *error);
	bool stop(const QString &name);
	// Code that is not in the list (ScriptStartDynamic / ScriptStopDynamic), one at a time.
	bool startDynamic(const QString &code, QString *error);
	bool stopDynamic();
	void stopAll();
	// Looks for errors without doing anything in obsMix; the answer comes in `tested`.
	void test(const QString &name, const QString &code);
	ScriptComplete::Words words() const; // for the suggestions as the code is typed
	bool isRunning(const QString &name) const;

	QVector<ScriptConsole::Line> console() const; // also tells the next change again
	void clearConsole();

signals:
	void runningChanged();
	void consoleChanged();
	// A script ended by an error (line 0: unknown).
	void failed(const QString &name, const QString &message, int line);
	// problem empty: none found. whole false: it was still running when the test ended.
	void tested(const QString &name, const QString &problem, int line, bool whole);

private:
	struct Running {
		std::shared_ptr<ScriptRun> run;
		QThread *thread = nullptr;
	};
	void begin(const std::shared_ptr<ScriptRun> &run);
	bool launch(const QString &name, const QString &code, bool dynamic, QString *error);
	void ended(const ScriptRun *run);

	static Scripts *current;
	Engine *engine;
	QVector<Script> items;
	std::vector<Running> running;
	std::shared_ptr<ScriptConsole> log = std::make_shared<ScriptConsole>();
};
