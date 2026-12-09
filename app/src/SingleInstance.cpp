#include "SingleInstance.hpp"

#include "Widgets.hpp"

#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QDir>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QStandardPaths>
#include <QThread>

#ifdef _WIN32
#include <windows.h>
#endif

namespace {

// Per user: two people on one computer each have their own obsMix.
QString channelName()
{
	QString user = qEnvironmentVariable("USERNAME");
	if (user.isEmpty())
		user = qEnvironmentVariable("USER");
	return QStringLiteral("obsMix-") + QString::number(qHash(user), 16);
}

QLockFile *lock = nullptr; // held for the whole life of the first obsMix

} // namespace

bool SingleInstance::claim(const QStringList &args)
{
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
	QDir().mkpath(dir);
	lock = new QLockFile(QDir(dir).filePath(QStringLiteral("running.lock")));
	lock->setStaleLockTime(0); // a crashed obsMix leaves it behind: Qt checks its process is gone
	if (lock->tryLock(0)) {
		qAddPostRoutine([] { lock->unlock(); }); // a normal exit leaves no lock behind
#ifdef _WIN32
		// The installer of an update waits until this is gone (obsMix closed: its files are free).
		CreateMutexW(nullptr, FALSE, L"obsMixRunning");
#endif
		return true;
	}
	delete lock;
	lock = nullptr;

#ifdef _WIN32
	AllowSetForegroundWindow(ASFW_ANY); // the running obsMix may come to the front
#endif
	// The running obsMix may still be starting (its channel opens with its window): wait a while.
	const QDeadlineTimer deadline(30000);
	QLocalSocket socket;
	while (!deadline.hasExpired()) {
		socket.connectToServer(channelName());
		if (socket.waitForConnected(500)) {
			socket.write(args.mid(1).join(QLatin1Char('\n')).toUtf8() + "\n");
			socket.waitForBytesWritten(2000);
			socket.disconnectFromServer();
			return false;
		}
		QThread::msleep(300);
	}
	showMessage(nullptr, QStringLiteral("obsMix"),
		    QObject::tr("obsMix is already open (or still closing).\nUse the window that is open, or wait for it to close."));
	return false;
}

void SingleInstance::listen(QObject *parent, std::function<void(const QStringList &)> handler)
{
	auto *server = new QLocalServer(parent);
	server->setSocketOptions(QLocalServer::UserAccessOption);
	if (!server->listen(channelName())) {
		QLocalServer::removeServer(channelName()); // left by a crash (Unix sockets)
		server->listen(channelName());
	}
	QObject::connect(server, &QLocalServer::newConnection, server, [server, handler] {
		while (QLocalSocket *client = server->nextPendingConnection()) {
			auto buffer = std::make_shared<QByteArray>();
			QObject::connect(client, &QLocalSocket::readyRead, client, [client, buffer] { *buffer += client->readAll(); });
			QObject::connect(client, &QLocalSocket::disconnected, client, [client, buffer, handler] {
				*buffer += client->readAll();
				QStringList args = QString::fromUtf8(*buffer).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
				client->deleteLater();
				handler(args);
			});
		}
	});
}
