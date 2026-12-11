#include "Connection.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QUrl>

static constexpr int PollMs = 250;
static constexpr int TimeoutMs = 2000;

Connection::Connection(QObject *parent) : QObject(parent), net(new QNetworkAccessManager(this)), timer(new QTimer(this))
{
	net->setTransferTimeout(TimeoutMs);
	timer->setInterval(PollMs);
	connect(timer, &QTimer::timeout, this, &Connection::poll);
	timer->start();
}

void Connection::setShowHidden(bool on)
{
	if (hiddenShown == on)
		return;
	hiddenShown = on;
	emit stateChanged(); // the lists fill again
}

void Connection::setAddress(const QString &host, int port)
{
	hostName = host.trimmed().isEmpty() ? QStringLiteral("127.0.0.1") : host.trimmed();
	portNumber = port > 0 ? port : 8088;
	lastXml.clear();
	functionList.clear();
	setOnline(false);
	poll();
}

const ApiFunction *Connection::function(const QString &name) const
{
	for (const ApiFunction &f : functionList)
		if (f.name.compare(name, Qt::CaseInsensitive) == 0)
			return &f;
	return nullptr;
}

void Connection::setOnline(bool on)
{
	failures = on ? 0 : failures;
	if (on == online)
		return;
	online = on;
	emit connectedChanged(on);
	if (on)
		fetchFunctions();
}

void Connection::poll()
{
	if (polling)
		return; // the last one has not answered yet: never pile them up
	polling = true;
	QNetworkReply *reply = net->get(QNetworkRequest(QUrl(QStringLiteral("http://%1:%2/api?Hidden=1").arg(hostName).arg(portNumber))));
	const QString askedHost = hostName;
	connect(reply, &QNetworkReply::finished, this, [this, reply, askedHost] {
		reply->deleteLater();
		polling = false;
		if (askedHost != hostName)
			return; // the address changed meanwhile
		if (reply->error() != QNetworkReply::NoError) {
			// One miss is not a lost connection (obsMix busy for a moment).
			if (++failures >= 3)
				setOnline(false);
			return;
		}
		const QByteArray xml = reply->readAll();
		setOnline(true);
		if (xml == lastXml)
			return;
		ControllerState s;
		if (!s.parse(xml))
			return;
		lastXml = xml;
		current = std::move(s);
		emit stateChanged();
	});
}

void Connection::fetchFunctions()
{
	QNetworkReply *reply = net->get(QNetworkRequest(QUrl(QStringLiteral("http://%1:%2/api/functions").arg(hostName).arg(portNumber))));
	connect(reply, &QNetworkReply::finished, this, [this, reply] {
		reply->deleteLater();
		if (reply->error() != QNetworkReply::NoError)
			return; // an older obsMix: the function lists stay empty (names can still be typed)
		QVector<ApiFunction> list;
		for (const QJsonValue &g : QJsonDocument::fromJson(reply->readAll()).array()) {
			const QString group = g[QStringLiteral("group")].toString();
			for (const QJsonValue &f : g[QStringLiteral("functions")].toArray())
				list.append({f[QStringLiteral("name")].toString(), group, f[QStringLiteral("input")].toString(),
					     f[QStringLiteral("value")].toString(), f[QStringLiteral("text")].toString()});
		}
		functionList = std::move(list);
		emit functionsChanged();
	});
}

void Connection::send(const QString &function, const QMap<QString, QString> &params)
{
	if (function.trimmed().isEmpty())
		return;
	// Encoded by hand: every value fully percent-encoded (a text with "&", "+" or "=" arrives as typed).
	QByteArray query = "Function=" + QUrl::toPercentEncoding(function.trimmed());
	for (auto it = params.begin(); it != params.end(); ++it)
		if (!it.value().isEmpty())
			query += '&' + QUrl::toPercentEncoding(it.key()) + '=' + QUrl::toPercentEncoding(it.value());
	QUrl url(QStringLiteral("http://%1:%2/api/").arg(hostName).arg(portNumber));
	url.setQuery(QString::fromLatin1(query), QUrl::StrictMode);
	QNetworkReply *reply = net->get(QNetworkRequest(url));
	connect(reply, &QNetworkReply::finished, this, [this, reply] {
		reply->deleteLater();
		poll(); // show the result at once
	});
}
