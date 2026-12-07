#pragma once

#include "Scripts.hpp"

#include <QMap>

#include <atomic>
#include <condition_variable>
#include <functional>

// One script running (docs/40): the JavaScript engine (QuickJS) on the script's thread. Scripts makes it, hands it
// to a thread that calls execute(), and stops it with requestStop(). It only touches obsMix through `ask`.
struct ScriptRun : std::enable_shared_from_this<ScriptRun> {
	QString name, code;
	bool dynamic = false;
	std::shared_ptr<ScriptConsole> console;

	std::atomic<bool> stopping{false};

	// Script thread. Returns when the script ended or was stopped.
	void execute();
	// Interface thread. Wakes a Sleep or a call that waits.
	void requestStop();
	// Interface thread, before `owner` goes away: nothing is posted to it any more.
	void detach();

	// The outcome, read on the interface thread after the thread ended it.
	QString error;
	int errorLine = 0;

	// Set before the thread starts. `owner`: where the work is posted (Scripts, interface thread).
	QObject *owner = nullptr;
	Engine *engine = nullptr;

	// For the functions the script sees (script thread).
	using Work = std::function<QString(Engine *)>;
	bool ask(const Work &work, QString *answer); // done on the interface thread; false: the script is stopping
	bool sleep(qint64 ms);                       // false: the script is stopping
	void print(const QString &text, bool isError);
	bool post(std::function<void()> f);          // queued to the interface thread; false once detached

private:
	std::mutex mutex;
	std::condition_variable wake;
	bool detached = false;
	qint64 windowStart = 0;
	int callsInWindow = 0;
};
