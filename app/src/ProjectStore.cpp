#include "ProjectStore.hpp"

#include "Engine.hpp"
#include "MissingFiles.hpp"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

namespace {

constexpr int CheckIntervalMs = 2000;
const char *RestoringKey = "project/restoring";
const char *PresetKey = "project/preset";
const char *LastPresetKey = "project/lastPreset";

// Moves a project that cannot be used out of the way (kept for inspection).
QString setAside(const QString &path, const QString &why)
{
	const QFileInfo info(path);
	const QString target = info.absolutePath() + "/" + info.completeBaseName() + " (" + why + " " +
			       QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss") + ")." + info.suffix();
	QFile::rename(path, target);
	return target;
}

} // namespace

ProjectStore::ProjectStore(Engine *engine_, QObject *parent) : QObject(parent), engine(engine_)
{
	writer.setMaxThreadCount(1);
	currentPreset = QSettings().value(PresetKey).toString();
}

ProjectStore::~ProjectStore()
{
	writer.waitForDone();
}

QString ProjectStore::lastProjectPath()
{
	return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/last.obsmix";
}

void ProjectStore::restore(QString *notice)
{
	const QString path = lastProjectPath();
	QSettings settings;
	if (settings.value(RestoringKey).toBool()) {
		// The last attempt to reopen this project never finished: do not try it again.
		settings.remove(RestoringKey);
		if (QFile::exists(path)) {
			const QString kept = setAside(path, QStringLiteral("falhou ao abrir"));
			*notice = tr("O último projeto travou ao abrir e foi deixado de lado: %1").arg(QDir::toNativeSeparators(kept));
		}
		return;
	}

	QFile file(path);
	if (!file.open(QIODevice::ReadOnly))
		return; // first run
	const QByteArray saved = file.readAll();
	file.close();
	if (!QJsonDocument::fromJson(saved).isObject()) {
		const QString kept = setAside(path, QStringLiteral("corrompido"));
		*notice = tr("O último projeto estava corrompido e foi deixado de lado: %1").arg(QDir::toNativeSeparators(kept));
		return;
	}

	// Files that moved: the operator can point to their new folder first (before the crash guard:
	// the window waits for them). Still missing ones are left out, so a copy of the project as it
	// was is kept next to it - the autosave would otherwise forget those inputs.
	QJsonObject project = QJsonDocument::fromJson(saved).object();
	const QString name = currentPreset.isEmpty() ? tr("Last project") : QFileInfo(currentPreset).completeBaseName();
	if (locateMissing && !MissingFiles::find(project).isEmpty()) {
		project = locateMissing(name, project);
		if (!MissingFiles::find(project).isEmpty()) {
			const QFileInfo info(path);
			QFile::copy(path, info.absolutePath() + "/" + info.completeBaseName() + " (" + QStringLiteral("arquivos faltando ") +
						  QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss") + ")." + info.suffix());
		}
	}
	settings.setValue(RestoringKey, true);
	settings.sync();
	loadObject(project, notice, true);
	lastSaved = saved; // the next check rewrites it in the current format if it differs
	// Sources (cameras, NDI, videos) finish opening in the background: give them a moment before
	// calling the reopen a success.
	QTimer::singleShot(10000, this, [] { QSettings().remove(RestoringKey); });
}

bool ProjectStore::load(const QByteArray &json, const QString &name, QString *notice)
{
	const QJsonDocument doc = QJsonDocument::fromJson(json);
	if (!doc.isObject())
		return false;
	QJsonObject project = doc.object();
	if (locateMissing && !MissingFiles::find(project).isEmpty())
		project = locateMissing(name, project);
	loadObject(project, notice, true);
	return true;
}

void ProjectStore::loadObject(const QJsonObject &project, QString *notice, bool withUi)
{
	QStringList missing;
	engine->loadProject(project, &missing);
	if (withUi && applyUiState)
		applyUiState(project["ui"].toObject());
	if (!missing.isEmpty()) {
		missing.removeDuplicates();
		// Inputs whose file is gone were not opened; Lists opened without those files.
		*notice = tr("Not found (left out): %1").arg(QDir::toNativeSeparators(missing.join(QStringLiteral(", "))));
	}
}

bool ProjectStore::readPreset(const QString &path, QJsonObject *project, QString *notice)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		*notice = tr("Could not open %1").arg(QDir::toNativeSeparators(path));
		return false;
	}
	const QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
	if (!doc.isObject()) {
		*notice = tr("%1 is not an obsMix preset").arg(QDir::toNativeSeparators(path));
		return false;
	}
	*project = doc.object();
	return true;
}

void ProjectStore::openProject(const QString &path, QJsonObject project, bool append, QString *notice)
{
	if (append) {
		// Only the inputs (and the assets their layers use) are added; the Output, transitions,
		// data sources and window layout stay as they are.
		for (const char *key : {"program", "preview", "transitions", "dataSources", "ui", "mixer"})
			project.remove(QLatin1String(key));
	} else {
		engine->removeAllInputs();
	}
	loadObject(project, notice, !append);
	if (!append)
		rememberPreset(path);
	saveIfChanged();
}

QString ProjectStore::lastPreset() const
{
	return QSettings().value(LastPresetKey).toString();
}

void ProjectStore::rememberPreset(const QString &path)
{
	currentPreset = path;
	QSettings settings;
	settings.setValue(PresetKey, path);
	if (!path.isEmpty())
		settings.setValue(LastPresetKey, path);
	emit presetChanged();
}

void ProjectStore::newProject()
{
	engine->removeAllInputs();
	if (applyUiState)
		applyUiState(QJsonObject{{"categories", QJsonArray{"", "", "", "", "", ""}}});
	rememberPreset(QString());
	saveIfChanged();
}

bool ProjectStore::openPreset(const QString &path, QString *notice)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		*notice = tr("Não foi possível abrir %1").arg(QDir::toNativeSeparators(path));
		return false;
	}
	const QByteArray json = file.readAll();
	if (!QJsonDocument::fromJson(json).isObject()) {
		*notice = tr("%1 não é um preset do obsMix").arg(QDir::toNativeSeparators(path));
		return false;
	}
	engine->removeAllInputs();
	load(json, QFileInfo(path).completeBaseName(), notice);
	rememberPreset(path);
	saveIfChanged();
	return true;
}

void ProjectStore::savePreset(const QString &path)
{
	rememberPreset(path);
	const QByteArray json = currentJson();
	writer.start([this, json, path] {
		QDir().mkpath(QFileInfo(path).absolutePath());
		QSaveFile file(path);
		if (file.open(QIODevice::WriteOnly) && file.write(json) == json.size() && file.commit()) {
			QMetaObject::invokeMethod(this, [this, path] { emit presetSaved(path); }, Qt::QueuedConnection);
			return;
		}
		const QString message = tr("Não foi possível salvar %1: %2")
						.arg(QDir::toNativeSeparators(path), file.errorString());
		QMetaObject::invokeMethod(this, [this, message] { emit saveFailed(message); }, Qt::QueuedConnection);
	});
}

void ProjectStore::startAutosave()
{
	if (timer)
		return;
	if (lastSaved.isEmpty())
		lastSaved = currentJson();
	timer = new QTimer(this);
	timer->setInterval(CheckIntervalMs);
	connect(timer, &QTimer::timeout, this, &ProjectStore::saveIfChanged);
	timer->start();
}

void ProjectStore::saveNow()
{
	if (timer)
		timer->stop();
	QSettings().remove(RestoringKey);
	const QByteArray json = currentJson();
	if (json != lastSaved) {
		lastSaved = json;
		write(json);
	}
	writer.waitForDone();
}

QByteArray ProjectStore::currentJson() const
{
	QJsonObject project = engine->projectJson();
	if (uiState)
		project["ui"] = uiState();
	return QJsonDocument(project).toJson(QJsonDocument::Indented);
}

void ProjectStore::saveIfChanged()
{
	const QByteArray json = currentJson();
	if (json == lastSaved)
		return;
	lastSaved = json;
	write(json);
}

void ProjectStore::write(const QByteArray &json)
{
	// Disk I/O off the UI thread. QSaveFile writes a temporary file and renames it over the old
	// one, so a crash mid-write never leaves a half-written project.
	writer.start([json, path = lastProjectPath()] {
		QDir().mkpath(QFileInfo(path).absolutePath());
		QSaveFile file(path);
		if (file.open(QIODevice::WriteOnly)) {
			file.write(json);
			file.commit();
		}
	});
}
