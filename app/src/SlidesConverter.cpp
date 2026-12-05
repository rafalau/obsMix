#include "SlidesConverter.hpp"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QUrl>

#include <mutex>

namespace {

const char *const DoneMark = ".done";

// LibreOffice: on the PATH (Linux, a Windows install that added it), else its usual Windows folders.
QString officeProgram()
{
	for (const char *name : {"soffice", "libreoffice"}) {
		const QString found = QStandardPaths::findExecutable(QString::fromLatin1(name));
		if (!found.isEmpty())
			return found;
	}
#ifdef _WIN32
	for (const QString &dir : {qEnvironmentVariable("ProgramFiles"), qEnvironmentVariable("ProgramFiles(x86)")}) {
		const QString exe = dir + QStringLiteral("/LibreOffice/program/soffice.exe");
		if (QFileInfo::exists(exe))
			return exe;
	}
#endif
	return {};
}

// Linux packages LibreOffice in parts: without Impress soffice still runs, but only says "source file
// could not be loaded" for a presentation. Its module sits next to the program.
bool impressMissing(const QString &office)
{
#if defined(_WIN32) || defined(__APPLE__)
	Q_UNUSED(office);
	return false;
#else
	const QDir program = QFileInfo(QFileInfo(office).canonicalFilePath()).dir();
	return !program.exists(QStringLiteral("libsdlo.so"));
#endif
}

QString run(const QString &program, const QStringList &args, int timeoutMs, bool *ok)
{
	QProcess p;
	p.setProcessChannelMode(QProcess::MergedChannels);
	p.start(program, args);
	*ok = p.waitForStarted(10000) && p.waitForFinished(timeoutMs) && p.exitStatus() == QProcess::NormalExit &&
	      p.exitCode() == 0;
	if (p.state() != QProcess::NotRunning) {
		p.kill();
		p.waitForFinished(3000);
	}
	return QString::fromLocal8Bit(p.readAll()).trimmed();
}

} // namespace

bool SlidesConverter::isPresentation(const QString &file)
{
	static const QStringList kinds = {QStringLiteral("pptx"), QStringLiteral("ppt"),  QStringLiteral("pps"),
					  QStringLiteral("ppsx"), QStringLiteral("odp"),  QStringLiteral("key"),
					  QStringLiteral("pdf")};
	return kinds.contains(QFileInfo(file).suffix().toLower());
}

QString SlidesConverter::cacheFolder(const QString &file)
{
	const QFileInfo info(file);
	const QByteArray id = (info.absoluteFilePath() + QLatin1Char('|') + QString::number(info.size()) + QLatin1Char('|') +
			       QString::number(info.lastModified().toMSecsSinceEpoch()))
				      .toUtf8();
	const QString hash = QString::fromLatin1(QCryptographicHash::hash(id, QCryptographicHash::Sha1).toHex().left(16));
	return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/slides/") + hash;
}

bool SlidesConverter::convert(const QString &file, const QString &folder, int width, QString *error)
{
	QDir dir(folder);
	if (dir.exists(QString::fromLatin1(DoneMark)))
		return true; // made before
	// One conversion at a time: LibreOffice's own profile (below) is shared by them.
	static std::mutex busy;
	std::lock_guard<std::mutex> lock(busy);
	if (!QFileInfo(file).isFile()) {
		*error = QStringLiteral("file not found");
		return false;
	}
	dir.removeRecursively();
	if (!QDir().mkpath(folder)) {
		*error = QStringLiteral("cannot write the cache folder");
		return false;
	}
	QTemporaryDir work;
	if (!work.isValid()) {
		*error = QStringLiteral("no temporary folder");
		return false;
	}

	QString pdf = file;
	bool ok = false;
	if (QFileInfo(file).suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) != 0) {
		const QString office = officeProgram();
		if (office.isEmpty()) {
			*error = QStringLiteral("LibreOffice is not installed (it turns presentations into slides)");
			return false;
		}
		// Its own profile: works while the operator has LibreOffice open, and never shows a window.
		const QString profile = QUrl::fromLocalFile(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
							    QStringLiteral("/slides/office-profile"))
						.toString();
		const QString out = run(office,
					{QStringLiteral("-env:UserInstallation=") + profile, QStringLiteral("--headless"),
					 QStringLiteral("--norestore"), QStringLiteral("--nolockcheck"),
					 QStringLiteral("--convert-to"), QStringLiteral("pdf"), QStringLiteral("--outdir"),
					 work.path(), file},
					180000, &ok);
		pdf = work.path() + QLatin1Char('/') + QFileInfo(file).completeBaseName() + QStringLiteral(".pdf");
		if (!ok || !QFileInfo::exists(pdf)) {
			if (impressMissing(office)) {
				*error = QStringLiteral("LibreOffice Impress is not installed (run scripts/linux-setup.sh packages)");
				return false;
			}
			*error = QStringLiteral("LibreOffice could not open it") + (out.isEmpty() ? QString() : QStringLiteral(": ") + out.left(200));
			return false;
		}
	}

	// pdftoppm: the copy the Windows installer puts next to obsmix.exe (poppler/), else the PATH.
	QString pdftoppm = QStandardPaths::findExecutable(QStringLiteral("pdftoppm"),
							  {QCoreApplication::applicationDirPath() + QStringLiteral("/poppler")});
	if (pdftoppm.isEmpty())
		pdftoppm = QStandardPaths::findExecutable(QStringLiteral("pdftoppm"));
	if (pdftoppm.isEmpty()) {
		*error = QStringLiteral("pdftoppm (poppler) is not installed");
		return false;
	}
	const QString out = run(pdftoppm,
				{QStringLiteral("-png"), QStringLiteral("-scale-to-x"), QString::number(width),
				 QStringLiteral("-scale-to-y"), QStringLiteral("-1"), pdf, folder + QStringLiteral("/slide")},
				300000, &ok);
	const QStringList made = dir.entryList({QStringLiteral("slide-*.png")}, QDir::Files);
	if (!ok || made.isEmpty()) {
		*error = QStringLiteral("could not draw the slides") + (out.isEmpty() ? QString() : QStringLiteral(": ") + out.left(200));
		return false;
	}
	QFile mark(dir.filePath(QString::fromLatin1(DoneMark)));
	if (mark.open(QIODevice::WriteOnly))
		mark.write(QByteArray::number(made.size()));
	return true;
}
