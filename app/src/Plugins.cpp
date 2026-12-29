#include "Plugins.hpp"

#include "ApiFunctions.hpp"
#include "ApiServer.hpp"
#include "DataSource.hpp"
#include "Engine.hpp"
#include "Language.hpp"
#include "MainWindow.hpp"
#include "PluginApi.hpp"
#include "PluginShortcuts.hpp"
#include "TitleSource.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLibrary>
#include <QPluginLoader>
#include <QSettings>
#include <QStandardPaths>

#include <obs.h>

#include <memory>
#include <vector>

namespace {

class HostImpl : public obsmix::Host {
public:
	HostImpl(Engine *engine, MainWindow *window, QString folder, obsmix::Plugin *plugin)
		: engine(engine), window(window), folder(std::move(folder)), plugin(plugin)
	{
	}
	void close() { shortcuts.reset(); } // obsMix is closing

	void addPanel(const QString &title, QWidget *panel) override { window->addPluginPanel(title, panel); }

	bool run(const QString &function, const QMap<QString, QString> &params, QString *error) override
	{
		const ApiFunctions::Result r = ApiFunctions::run(engine, function, params);
		if (!r.ok && error)
			*error = r.text;
		return r.ok;
	}

	// Also to the project's data sources reading it: they have it now, not at their next read.
	void publishJson(const QString &name, const QByteArray &json) override
	{
		ApiServer::publish(name, json);
		const QString url = jsonUrl(name);
		for (DataSource *source : engine->dataSources()->all()) {
			source->acceptPublished(url, json);
		}
	}
	QString jsonUrl(const QString &name) const override
	{
		// Before the API starts (plugins come first): the port it is set to.
		const ApiServer *api = ApiServer::instance();
		const QSettings s;
		const uint port = api ? api->httpPort() : s.value(QStringLiteral("api/enabled"), true).toBool() ? s.value(QStringLiteral("api/httpPort"), 8088).toUInt() : 0;
		return port ? QStringLiteral("http://127.0.0.1:%1/api/plugin/%2").arg(port).arg(name) : QString();
	}

	bool startRecording(const QString &path, const obsmix::RecordSettings &s, QString *error) override
	{
		QString problem;
		const bool ok = engine->startClip(path, {s.output, s.width, s.height, s.videoKbps, s.audioKbps}, &problem);
		if (!ok && error)
			*error = problem;
		return ok;
	}
	void stopRecording(std::function<void(const QString &path)> done) override { engine->stopClip(std::move(done)); }
	bool recordingNow() const override { return engine->clipRecording(); }
	bool startCleanRecording(const QString &path, const obsmix::RecordSettings &s, QString *error) override
	{
		QString problem;
		const bool ok =
			engine->startCleanClip(path, {1, s.width, s.height, s.videoKbps, s.audioKbps}, &problem);
		if (!ok && error) {
			*error = problem;
		}
		return ok;
	}
	void stopCleanRecording(std::function<void(const QString &)> done) override
	{
		engine->stopCleanClip(std::move(done));
	}
	bool cleanRecordingNow() const override { return engine->cleanClipRecording(); }
	void setPanelAlwaysOnTop(QWidget *panel, bool on) override { window->setPluginPanelAlwaysOnTop(panel, on); }

	QString folderList(const QString &folder) override
	{
		const QString clean = QDir::cleanPath(folder);
		for (const auto &in : engine->inputs())
			if (in->type == InputType::List && QDir::cleanPath(in->listFolder).compare(clean, Qt::CaseInsensitive) == 0) {
				if (!in->listSync)
					engine->setListSync(in.get(), true);
				return in->key;
			}
		Input *in = engine->addListInput(QFileInfo(clean).fileName(), {});
		if (!in)
			return {};
		engine->setListFolder(in, clean, true);
		return in->key;
	}

	QList<obsmix::PluginInput> inputs() const override
	{
		QList<obsmix::PluginInput> list;
		for (const auto &in : engine->inputs()) {
			obsmix::PluginInput p;
			p.key = in->key;
			p.number = engine->numberText(in.get());
			p.name = in->name;
			p.title = in->type == InputType::Title;
			if (p.title)
				for (const Title::Field &f : TitleSource::fields(in->source))
					if (!f.image)
						p.fields << f.name;
			list << p;
		}
		return list;
	}

	QList<QStringList> readTable(const QString &path, QString *error) const override
	{
		QFile file(path);
		if (!file.open(QIODevice::ReadOnly)) {
			if (error)
				*error = file.errorString();
			return {};
		}
		const QByteArray data = file.readAll();
		DataTable table;
		QString problem;
		const bool ok = path.endsWith(QLatin1String(".xlsx"), Qt::CaseInsensitive)
					? DataParse::xlsx(data, QString(), false, &table, nullptr, &problem)
					: DataParse::csv(data, false, &table, &problem);
		if (!ok) {
			if (error)
				*error = problem;
			return {};
		}
		QList<QStringList> rows;
		for (const QStringList &row : table.rows)
			rows << row;
		return rows;
	}

	void setActions(const QList<obsmix::PluginAction> &actions, std::function<void(const QString &id, int number)> run,
			std::function<obsmix::KeyFace(const QString &id, int number)> face) override
	{
		shortcuts.reset();
		shortcuts = std::make_unique<PluginShortcuts>(plugin->name(), dataFolder() + QStringLiteral("/shortcuts.json"), actions,
							      std::move(run), std::move(face));
	}
	QWidget *shortcutsPage(QWidget *parent) override { return shortcuts ? shortcuts->page(parent) : nullptr; }

	QString dataFolder() const override
	{
		QDir().mkpath(folder);
		return folder;
	}
	QWidget *mainWindow() const override { return window; }
	void log(const QString &text) const override { blog(LOG_INFO, "[plugin] %s", text.toUtf8().constData()); }
	QString language() const override { return Language::chosen(); }

private:
	Engine *engine;
	MainWindow *window;
	QString folder;
	obsmix::Plugin *plugin;
	std::unique_ptr<PluginShortcuts> shortcuts;
};

struct Loaded {
	Plugins::Info info;
	std::unique_ptr<QPluginLoader> loader;
	std::unique_ptr<HostImpl> host;
	obsmix::Plugin *plugin = nullptr;
};
std::vector<Loaded> &loaded()
{
	static std::vector<Loaded> all;
	return all;
}

QStringList disabledFiles()
{
	return QSettings().value(QStringLiteral("plugins/disabled")).toStringList();
}

} // namespace

namespace Plugins {

QString folder()
{
	// Out of bin: an obsMix update replaces that folder whole, and the plugins stay.
#ifdef Q_OS_WIN
	const QString up = QStringLiteral("/../.."); // bin/64bit
#else
	const QString up = QStringLiteral("/..");
#endif
	return QDir::cleanPath(QCoreApplication::applicationDirPath() + up + QStringLiteral("/obsmix-plugins"));
}

void loadAll(Engine *engine, MainWindow *window)
{
	const QStringList off = disabledFiles();
	const QString data = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/plugins/");
	const QFileInfoList files = QDir(folder()).entryInfoList(QDir::Files, QDir::Name);
	for (const QFileInfo &f : files) {
		if (!QLibrary::isLibrary(f.fileName()))
			continue;
		Loaded l;
		l.info.file = f.fileName();
		l.info.enabled = !off.contains(f.fileName());
		if (l.info.enabled) {
			l.loader = std::make_unique<QPluginLoader>(f.absoluteFilePath());
			const QString iid = l.loader->metaData().value(QStringLiteral("IID")).toString();
			QObject *object = l.loader->instance();
			l.plugin = object ? qobject_cast<obsmix::Plugin *>(object) : nullptr;
			if (!l.plugin) {
				l.info.problem = !object ? l.loader->errorString()
					       : iid != QLatin1String(OBSMIX_PLUGIN_IID)
						       ? QStringLiteral("made for another obsMix (%1)").arg(iid)
						       : QStringLiteral("not an obsMix plugin");
				blog(LOG_WARNING, "[plugin] %s not loaded: %s", qPrintable(f.fileName()), qPrintable(l.info.problem));
			} else {
				l.info.loaded = true;
				l.host = std::make_unique<HostImpl>(engine, window, data + f.completeBaseName(), l.plugin);
				l.plugin->start(l.host.get());
				l.info.name = l.plugin->name(); // after start: in the language it installed
				l.info.version = l.plugin->version();
				l.info.hasSettings = l.plugin->hasSettings();
				blog(LOG_INFO, "[plugin] %s: %s %s", qPrintable(f.fileName()), qPrintable(l.info.name), qPrintable(l.info.version));
			}
		}
		loaded().push_back(std::move(l));
	}
}

void stopAll()
{
	// The libraries stay loaded: their panels belong to the main window until the end.
	for (Loaded &l : loaded())
		if (l.plugin) {
			l.plugin->stop();
			l.host->close();
		}
}

QVector<Info> list()
{
	QVector<Info> all;
	for (const Loaded &l : loaded())
		all << l.info;
	return all;
}

void showSettings(const QString &file, QWidget *parent)
{
	for (Loaded &l : loaded())
		if (l.plugin && l.info.file == file)
			l.plugin->showSettings(parent);
}

void setEnabled(const QString &file, bool on)
{
	QStringList off = disabledFiles();
	off.removeAll(file);
	if (!on)
		off << file;
	QSettings().setValue(QStringLiteral("plugins/disabled"), off);
}

} // namespace Plugins
