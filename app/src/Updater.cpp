#include "Updater.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QSettings>
#include <QStandardPaths>
#include <QThread>
#include <QTimer>

#include <util/base.h>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

#ifdef _WIN32
const char *Platform = "windows";
const char *SetupSuffix = "setup.exe";
#else
const char *Platform = "linux";
const char *SetupSuffix = "linux.run";
#endif

// Where the manifest is: Settings (update/url) or update-url.txt next to obsmix.exe, put there by the installer.
QString findManifestUrl()
{
	const QString set = QSettings().value(QStringLiteral("update/url")).toString().trimmed();
	if (!set.isEmpty())
		return set;
	QFile f(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("update-url.txt")));
	if (!f.open(QIODevice::ReadOnly)) // a few bytes, once at start
		return {};
	return QString::fromUtf8(f.readLine()).trimmed();
}

// Downloads the installer on its own thread: the file is written and hashed there as it arrives.
class Download : public QObject {
	Q_OBJECT
public:
	QString url, sha256, path;

	void start()
	{
		// Already downloaded before (and whole): no need to fetch it again.
		if (QFile::exists(path) && hashOf(path) == sha256) {
			emit finished(path, {});
			return;
		}
		QDir().mkpath(QFileInfo(path).absolutePath());
		file.setFileName(path + QStringLiteral(".part"));
		if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
			emit finished({}, tr("Could not write %1").arg(file.fileName()));
			return;
		}
		http = new QNetworkAccessManager(this);
		QNetworkRequest request{QUrl(url)};
		request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
		request.setTransferTimeout(60000); // no data for a minute: give up
		reply = http->get(request);
		connect(reply, &QNetworkReply::readyRead, this, [this] {
			const QByteArray data = reply->readAll();
			hash.addData(data);
			file.write(data);
		});
		connect(reply, &QNetworkReply::downloadProgress, this, &Download::progress);
		connect(reply, &QNetworkReply::finished, this, [this] {
			const QByteArray rest = reply->readAll();
			hash.addData(rest);
			file.write(rest);
			file.close();
			if (reply->error() != QNetworkReply::NoError) {
				file.remove();
				emit finished({}, reply->errorString());
				return;
			}
			const QString got = QString::fromLatin1(hash.result().toHex());
			if (!sha256.isEmpty() && got.compare(sha256, Qt::CaseInsensitive) != 0) {
				file.remove();
				emit finished({}, tr("The file arrived damaged (its check does not match). Try again."));
				return;
			}
			QFile::remove(path);
			if (!file.rename(path)) {
				emit finished({}, tr("Could not write %1").arg(path));
				return;
			}
			emit finished(path, {});
		});
	}

	static QString hashOf(const QString &path)
	{
		QFile f(path);
		QCryptographicHash h(QCryptographicHash::Sha256);
		if (!f.open(QIODevice::ReadOnly) || !h.addData(&f))
			return {};
		return QString::fromLatin1(h.result().toHex());
	}

signals:
	void progress(qint64 done, qint64 total);
	void finished(const QString &path, const QString &error);

private:
	QNetworkAccessManager *http = nullptr;
	QNetworkReply *reply = nullptr;
	QFile file;
	QCryptographicHash hash{QCryptographicHash::Sha256};
};

} // namespace

Updater::Updater(QObject *parent) : QObject(parent)
{
	current = this;
	manifestUrl = findManifestUrl();
	http = new QNetworkAccessManager(this);
	if (!configured())
		return;
	QTimer::singleShot(20000, this, [this] { check(); });
	timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, [this] { check(); });
	timer->start(6 * 3600 * 1000);
}

Updater::~Updater()
{
	if (current == this)
		current = nullptr;
	if (worker) {
		worker->quit();
		worker->wait(3000);
	}
}

void Updater::check(bool manual)
{
	if (!configured()) {
		checkError = tr("This copy of obsMix does not know where updates are.");
		emit checked(manual);
		return;
	}
	QNetworkRequest request{QUrl(manifestUrl)};
	request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
	request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
	request.setTransferTimeout(15000);
	QNetworkReply *reply = http->get(request);
	connect(reply, &QNetworkReply::finished, this, [this, reply, manual] {
		reply->deleteLater();
		checkError.clear();
		if (reply->error() != QNetworkReply::NoError) {
			checkError = tr("Could not reach the update address (%1).").arg(reply->errorString());
			blog(LOG_INFO, "[obsMix update] %s", checkError.toUtf8().constData());
			emit checked(manual);
			return;
		}
		const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
		// Support obsMix (SupportWindow): PIX and PayPal, kept for when there is no network. Only a manifest that
		// has them changes them.
		if (o.contains(QLatin1String("support"))) {
			const QJsonObject support = o["support"].toObject();
			QSettings settings;
			settings.setValue(QStringLiteral("support/pix"), support["pix"].toString());
			settings.setValue(QStringLiteral("support/paypal"), support["paypal"].toString());
		}
		// Each system has its own installer and may be published on its own: its entry carries its build and
		// version. The top ones are the Windows installer's (what obsMix up to build 17 reads).
		const QJsonObject platform = o[QLatin1String(Platform)].toObject();
		const int build = platform.contains(QLatin1String("build")) ? platform["build"].toInt() : o["build"].toInt();
		if (build <= 0 || platform["url"].toString().isEmpty()) {
			checkError = tr("No update for this system yet.");
			emit checked(manual);
			return;
		}
		Release r;
		r.version = platform["version"].toString(o["version"].toString());
		r.build = build;
		r.url = platform["url"].toString();
		r.sha256 = platform["sha256"].toString();
		r.history = o["history"].toArray();
		const bool changed = r.build != latest.build;
		latest = r;
		if (changed)
			blog(LOG_INFO, "[obsMix update] latest: %s (build %d), this is build %d", r.version.toUtf8().constData(), r.build,
			     OBSMIX_BUILD);
		emit checked(manual);
	});
}

QString Updater::changes() const
{
	QString md;
	for (const QJsonValue &v : latest.history) {
		const QJsonObject e = v.toObject();
		if (e["build"].toInt() <= OBSMIX_BUILD || e["build"].toInt() > latest.build)
			continue;
		md += QStringLiteral("### %1 — %2\n\n%3\n\n").arg(e["version"].toString(), e["date"].toString(), e["notes"].toString());
	}
	return md;
}

void Updater::download()
{
	if (downloadState == State::Downloading || !available())
		return;
	downloadState = State::Downloading;
	failure.clear();
	emit stateChanged();
	worker = new QThread;
	auto *d = new Download;
	d->url = latest.url;
	d->sha256 = latest.sha256;
	d->path = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
			  .filePath(QStringLiteral("obsMix-update/obsMix-build%1-%2").arg(latest.build).arg(QLatin1String(SetupSuffix)));
	d->moveToThread(worker);
	connect(worker, &QThread::started, d, &Download::start);
	connect(worker, &QThread::finished, d, &QObject::deleteLater);
	connect(worker, &QThread::finished, worker, &QObject::deleteLater);
	connect(d, &Download::progress, this, &Updater::progress); // queued: d lives on the worker
	connect(d, &Download::finished, this, &Updater::downloaded);
	worker->start();
}

void Updater::downloaded(const QString &path, const QString &error)
{
	if (worker) {
		worker->quit();
		worker = nullptr; // deletes itself once finished
	}
	setupPath = path;
	failure = error;
	downloadState = error.isEmpty() ? State::Ready : State::Failed;
	blog(LOG_INFO, "[obsMix update] download %s%s", error.isEmpty() ? "ready: " : "failed: ",
	     (error.isEmpty() ? path : error).toUtf8().constData());
	emit stateChanged();
}

bool Updater::install()
{
	if (downloadState != State::Ready || setupPath.isEmpty())
		return false;
#ifdef _WIN32
	// Silent, opens obsMix again when done (/RELAUNCH, waits until this obsMix has closed). Windows asks for
	// permission (the installer writes to Program Files).
	const std::wstring file = QDir::toNativeSeparators(setupPath).toStdWString();
	const HINSTANCE r = ShellExecuteW(nullptr, L"open", file.c_str(), L"/SILENT /SUPPRESSMSGBOXES /NORESTART /RELAUNCH", nullptr,
					  SW_SHOWNORMAL);
	if (reinterpret_cast<INT_PTR>(r) <= 32) {
		failure = reinterpret_cast<INT_PTR>(r) == SE_ERR_ACCESSDENIED ? tr("Windows did not allow the installer to run.")
									    : tr("Could not start the installer.");
		return false;
	}
	blog(LOG_INFO, "[obsMix update] installing build %d: obsMix closes", latest.build);
	return true;
#else
	// The Linux installer (scripts/linux-installer.sh): waits for this obsMix to close, swaps ~/obsmix in one
	// step and opens obsMix again; it writes what it did to the logs folder (installer.log). Run where this obsMix
	// is installed (<prefix>/bin is where it runs from).
	const QString prefix = QDir(QCoreApplication::applicationDirPath() + QStringLiteral("/..")).absolutePath();
	if (!QProcess::startDetached(QStringLiteral("bash"),
				     {setupPath, QStringLiteral("--silent"), QStringLiteral("--relaunch"), QStringLiteral("--prefix"), prefix})) {
		failure = tr("Could not start the installer.");
		return false;
	}
	blog(LOG_INFO, "[obsMix update] installing build %d into %s: obsMix closes", latest.build, prefix.toUtf8().constData());
	return true;
#endif
}

#include "Updater.moc"
