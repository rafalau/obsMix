#include "Scripts.hpp"

#include "ScriptRun.hpp"

#include <obs-module.h>

#include <QJsonObject>
#include <QThread>

#include <algorithm>

namespace {
constexpr uint ThreadStack = 4 * 1024 * 1024;
constexpr unsigned long CloseWaitMs = 2000;
const QString DynamicName = QStringLiteral("(dynamic)");
} // namespace

Scripts *Scripts::current = nullptr;

Scripts::Scripts(Engine *engine, QObject *parent) : QObject(parent), engine(engine)
{
	current = this;
}

Scripts::~Scripts()
{
	if (current == this)
		current = nullptr;
	for (const Running &r : running)
		r.run->detach();
	for (const Running &r : running) {
		// A stopped script ends in a moment; one that does not is left behind (it holds nothing of obsMix).
		if (r.thread->wait(CloseWaitMs))
			delete r.thread;
		else
			blog(LOG_WARNING, "[obsMix script] '%s' did not end", r.run->name.toUtf8().constData());
	}
}

QStringList Scripts::names() const
{
	QStringList list;
	for (const Script &s : items)
		list << s.name;
	return list;
}

QJsonArray Scripts::toJson() const
{
	QJsonArray array;
	for (const Script &s : items)
		array.append(QJsonObject{{"name", s.name}, {"code", s.code}});
	return array;
}

void Scripts::fromJson(const QJsonArray &array)
{
	stopAll();
	items.clear();
	for (const QJsonValue &v : array) {
		const QJsonObject o = v.toObject();
		if (!o["name"].toString().isEmpty())
			items.push_back({o["name"].toString(), o["code"].toString()});
	}
}

bool Scripts::start(const QString &name, QString *error)
{
	const QString wanted = name.trimmed();
	for (const Script &s : items)
		if (s.name.compare(wanted, Qt::CaseInsensitive) == 0)
			return launch(s.name, s.code, false, error);
	*error = QStringLiteral("Script not found: %1").arg(wanted);
	return false;
}

bool Scripts::startDynamic(const QString &code, QString *error)
{
	return launch(DynamicName, code, true, error);
}

bool Scripts::launch(const QString &name, const QString &code, bool dynamic, QString *error)
{
	for (const Running &r : running)
		if (r.run->dynamic == dynamic && r.run->name == name) {
			*error = QStringLiteral("Script already running: %1").arg(name);
			return false;
		}
	auto run = std::make_shared<ScriptRun>();
	run->name = name;
	run->code = code;
	run->dynamic = dynamic;
	run->console = log;
	run->owner = this;
	run->engine = engine;
	QThread *thread = QThread::create([this, run] {
		run->execute();
		run->post([this, run] { ended(run.get()); });
	});
	thread->setObjectName(QStringLiteral("obsMix script"));
	thread->setStackSize(ThreadStack);
	running.push_back({run, thread});
	thread->start(QThread::LowPriority);
	blog(LOG_INFO, "[obsMix script] '%s' started", name.toUtf8().constData());
	emit runningChanged();
	return true;
}

void Scripts::ended(const ScriptRun *run)
{
	const auto it = std::find_if(running.begin(), running.end(), [run](const Running &r) { return r.run.get() == run; });
	if (it == running.end())
		return;
	const Running r = *it;
	running.erase(it);
	r.thread->wait(); // posting this was the last thing it did
	delete r.thread;
	if (r.run->error.isEmpty()) {
		blog(LOG_INFO, "[obsMix script] '%s' %s", r.run->name.toUtf8().constData(), r.run->stopping ? "stopped" : "finished");
	} else {
		const QString message = r.run->errorLine ? QStringLiteral("line %1: %2").arg(r.run->errorLine).arg(r.run->error) : r.run->error;
		blog(LOG_WARNING, "[obsMix script] '%s' %s", r.run->name.toUtf8().constData(), message.toUtf8().constData());
		r.run->print(message, true);
		emit failed(r.run->name, message, r.run->errorLine);
	}
	emit runningChanged();
}

bool Scripts::stop(const QString &name)
{
	for (const Running &r : running)
		if (!r.run->dynamic && r.run->name.compare(name.trimmed(), Qt::CaseInsensitive) == 0) {
			r.run->requestStop();
			return true;
		}
	return false;
}

bool Scripts::stopDynamic()
{
	for (const Running &r : running)
		if (r.run->dynamic) {
			r.run->requestStop();
			return true;
		}
	return false;
}

void Scripts::stopAll()
{
	for (const Running &r : running)
		r.run->requestStop();
}

bool Scripts::isRunning(const QString &name) const
{
	return std::any_of(running.begin(), running.end(), [&](const Running &r) { return !r.run->dynamic && r.run->name == name; });
}

QVector<ScriptConsole::Line> Scripts::console() const
{
	std::lock_guard<std::mutex> lock(log->mutex);
	log->told = false;
	return QVector<ScriptConsole::Line>(log->lines.begin(), log->lines.end());
}

void Scripts::clearConsole()
{
	{
		std::lock_guard<std::mutex> lock(log->mutex);
		log->lines.clear();
	}
	emit consoleChanged();
}
