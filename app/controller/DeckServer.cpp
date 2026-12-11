#include "DeckServer.hpp"

#include "Canvas.hpp"
#include "Shortcuts.hpp"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUrl>
#include <QUrlQuery>

DeckServer::DeckServer(Canvas *canvas_, QObject *parent) : QObject(parent), canvas(canvas_), server(new QTcpServer(this))
{
	connect(server, &QTcpServer::newConnection, this, &DeckServer::accept);
	// Another Controller already has the port (two open): this one goes without Stream Deck keys.
	server->listen(QHostAddress::Any, DefaultPort);
}

bool DeckServer::listening() const
{
	return server->isListening();
}

quint16 DeckServer::port() const
{
	return server->serverPort();
}

void DeckServer::accept()
{
	while (QTcpSocket *s = server->nextPendingConnection()) {
		connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
		connect(s, &QTcpSocket::readyRead, this, [this, s] {
			const QByteArray head = s->peek(8192);
			if (!head.contains("\r\n\r\n")) {
				if (head.size() >= 8192)
					s->abort();
				return; // the rest of the request has not come yet
			}
			s->readAll();
			const QList<QByteArray> line = head.left(head.indexOf("\r\n")).split(' ');
			const QUrl url(QString::fromLatin1(line.value(1)));
			QByteArray status = "200 OK", body;
			if (line.value(0) == "GET" && url.path().compare(QLatin1String("/api/streamdeck"), Qt::CaseInsensitive) == 0) {
				// The plugin's "obsMix Shortcut" keys set to the Controller: the same as obsMix's /api/streamdeck (docs/27).
				const QUrlQuery q(url);
				Shortcuts *shortcuts = Shortcuts::instance();
				const QString label = q.queryItemValue(QStringLiteral("label"), QUrl::FullyDecoded);
				const QString press = q.queryItemValue(QStringLiteral("press"), QUrl::FullyDecoded);
				const QString release = q.queryItemValue(QStringLiteral("release"), QUrl::FullyDecoded);
				if (shortcuts && !press.isEmpty())
					shortcuts->deckPressed(press, label);
				if (shortcuts && !release.isEmpty())
					shortcuts->deckPressed(release, label, true);
				body = shortcuts ? shortcuts->deckState() : QByteArray("{\"keys\":{}}");
			}
			else if (line.value(0) != "GET" || !url.path().startsWith(QLatin1String("/deck"))) {
				status = "404 Not Found";
				body = "Not found";
			}
			else {
				const QUrlQuery q(url);
				const QString press = q.queryItemValue(QStringLiteral("press"), QUrl::FullyDecoded);
				const QString key = q.queryItemValue(QStringLiteral("key"), QUrl::FullyDecoded);
				if (!press.isEmpty())
					canvas->deckPress(press, q.queryItemValue(QStringLiteral("action"), QUrl::FullyDecoded));
				else if (!key.isEmpty())
					canvas->deckKeyPressed(key, q.queryItemValue(QStringLiteral("label"), QUrl::FullyDecoded));
				body = QJsonDocument(QJsonObject{{QStringLiteral("page"), page},
								 {QStringLiteral("widgets"), canvas->deckWidgets()},
								 {QStringLiteral("keys"), canvas->deckKeys()},
								 {QStringLiteral("finding"), bool(ControlWidget::deckFinder())}})
					       .toJson(QJsonDocument::Compact);
			}
			s->write("HTTP/1.1 " + status + "\r\nContent-Type: application/json\r\nAccess-Control-Allow-Origin: *\r\nContent-Length: " +
				 QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body);
			s->disconnectFromHost();
		});
	}
}
