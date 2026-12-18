#include "ApiServer.hpp"

#include "ApiFunctions.hpp"
#include "Engine.hpp"
#include "Shortcuts.hpp"
#include "SlidesWeb.hpp"

#include <QHash>
#include <QPointer>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QUrl>
#include <QUrlQuery>

#include <functional>
#include <mutex>
#include <thread>

// Lives on the API thread: owns the servers and the sockets.
class ApiServer::Worker : public QObject {
public:
	using Ask = std::function<void(std::function<QByteArray()> work, std::function<void(QByteArray)> reply)>;

	explicit Worker(Ask ask_) : ask(std::move(ask_)) {}

	QString listen(quint16 httpPort, quint16 tcpPort)
	{
		QStringList parts;
		http = new QTcpServer(this);
		if (http->listen(QHostAddress::Any, httpPort)) {
			connect(http, &QTcpServer::newConnection, this, &Worker::acceptHttp);
			parts << QStringLiteral("HTTP %1").arg(httpPort);
		} else {
			parts << QStringLiteral("HTTP %1 busy (%2)").arg(httpPort).arg(http->errorString());
		}
		tcp = new QTcpServer(this);
		if (tcp->listen(QHostAddress::Any, tcpPort)) {
			connect(tcp, &QTcpServer::newConnection, this, &Worker::acceptTcp);
			parts << QStringLiteral("TCP %1").arg(tcpPort);
		} else {
			parts << QStringLiteral("TCP %1 busy (%2)").arg(tcpPort).arg(tcp->errorString());
		}
		return parts.join(QStringLiteral(", "));
	}

	// From the UI thread (queued): a line for the subscribers of `topic` (TALLY / ACTS).
	void push(const QString &topic, const QByteArray &line)
	{
		for (QTcpSocket *s : subscribers.value(topic))
			if (s)
				s->write(line);
	}

private:
	void acceptHttp()
	{
		while (QTcpSocket *s = http->nextPendingConnection()) {
			connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
			connect(s, &QTcpSocket::readyRead, this, [this, s] { readHttp(s); });
		}
	}

	void readHttp(QTcpSocket *s)
	{
		QByteArray &buffer = buffers[s];
		buffer += s->readAll();
		const int end = buffer.indexOf("\r\n\r\n");
		if (end < 0) {
			if (buffer.size() > 64 * 1024)
				s->abort();
			return;
		}
		const QList<QByteArray> requestLine = buffer.left(buffer.indexOf("\r\n")).split(' ');
		buffers.remove(s);
		const QUrl url(QString::fromUtf8(requestLine.value(1)));
		QPointer<QTcpSocket> socket(s);
		auto respond = [socket](int code, const QByteArray &type, const QByteArray &body) {
			if (!socket)
				return;
			QByteArray head = "HTTP/1.1 " + QByteArray::number(code) + (code == 200 ? " OK" : code == 404 ? " Not Found" : " Error") +
					  "\r\nContent-Type: " + type + "\r\nContent-Length: " + QByteArray::number(body.size()) +
					  "\r\nAccess-Control-Allow-Origin: *\r\nConnection: close\r\n\r\n";
			socket->write(head + body);
			socket->disconnectFromHost();
		};
		// The PowerPoint phone page and what it asks for (docs/37).
		const QString path = url.path();
		if (path.compare(QLatin1String("/slides"), Qt::CaseInsensitive) == 0 ||
		    path.compare(QLatin1String("/slides/"), Qt::CaseInsensitive) == 0) {
			respond(200, "text/html; charset=utf-8", SlidesWeb::page());
			return;
		}
		if (path.compare(QLatin1String("/api/slides"), Qt::CaseInsensitive) == 0) {
			ask([] { return QByteArray("SLIDES"); }, [respond](const QByteArray &json) { respond(200, "application/json", json); });
			return;
		}
		if (path.compare(QLatin1String("/api/slides/picture"), Qt::CaseInsensitive) == 0) {
			const QUrlQuery q(url);
			const QByteArray key = q.queryItemValue(QStringLiteral("input"), QUrl::FullyDecoded).toUtf8();
			const QByteArray n = q.queryItemValue(QStringLiteral("n")).toUtf8();
			QPointer<Worker> self(this);
			ask([key, n] { return QByteArray("SLIDEFILE") + n + '\n' + key; },
			    [self, respond](const QByteArray &file) {
				    // Decoding and shrinking the picture takes a moment: not on this thread (the API's).
				    std::thread([self, respond, file] {
					    const QByteArray jpeg = file.isEmpty() ? QByteArray() : SlidesWeb::phonePicture(QString::fromUtf8(file));
					    if (self)
						    QMetaObject::invokeMethod(
							    self.data(),
							    [respond, jpeg] {
								    if (jpeg.isEmpty())
									    respond(404, "text/plain", "No such slide");
								    else
									    respond(200, "image/jpeg", jpeg);
							    },
							    Qt::QueuedConnection);
				    }).detach();
			    });
			return;
		}
		// obsMix Link (docs/42): who this obsMix is (Add Input > obsMix > Find).
		if (path.compare(QLatin1String("/api/link/info"), Qt::CaseInsensitive) == 0) {
			ask([] { return QByteArray("LINKINFO"); }, [respond](const QByteArray &json) { respond(200, "application/json", json); });
			return;
		}
		// A plugin's JSON (docs/47): http://IP:8088/api/plugin/<name>.
		if (path.startsWith(QLatin1String("/api/plugin/"), Qt::CaseInsensitive)) {
			const QByteArray json = ApiServer::published(path.mid(12).toLower());
			if (json.isEmpty())
				respond(404, "text/plain", "No such plugin data");
			else
				respond(200, "application/json; charset=utf-8", json);
			return;
		}
		// The functions by group with what each needs (the obsMix Controller's menus, controller/).
		if (path.compare(QLatin1String("/api/functions"), Qt::CaseInsensitive) == 0) {
			ask([] { return QByteArray("FUNCTIONS"); }, [respond](const QByteArray &json) { respond(200, "application/json", json); });
			return;
		}
		if (!url.path().startsWith(QLatin1String("/api"), Qt::CaseInsensitive)) {
			respond(404, "text/plain", "Not found");
			return;
		}
		// Parameter names are case-insensitive.
		QMap<QString, QString> params;
		QString function;
		for (const auto &[k, v] : QUrlQuery(url).queryItems(QUrl::FullyDecoded)) {
			if (k.compare(QLatin1String("Function"), Qt::CaseInsensitive) == 0)
				function = v;
			else
				params.insert(canonical(k), v);
		}
		// The Stream Deck plugin's "Shortcut" keys: a press (press=<key>&label=...) and, every time, what
		// each key shows (JSON).
		if (url.path().compare(QLatin1String("/api/streamdeck"), Qt::CaseInsensitive) == 0) {
			const QUrlQuery q(url);
			const QByteArray press = q.queryItemValue(QStringLiteral("press"), QUrl::FullyDecoded).toUtf8();
			const QByteArray label = q.queryItemValue(QStringLiteral("label"), QUrl::FullyDecoded).toUtf8();
			// release=<key>: the key let go ("Released" shortcuts).
			const QByteArray release = q.queryItemValue(QStringLiteral("release"), QUrl::FullyDecoded).toUtf8();
			ask([press, release, label] {
				return release.isEmpty() ? QByteArray("DECK") + press + '\n' + label
							 : QByteArray("DECKUP") + release + '\n' + label;
			},
			    [respond](const QByteArray &json) { respond(200, "application/json", json); });
			return;
		}
		if (function.isEmpty()) {
			// Hidden=1: the Hidden Inputs too (H1, H2...), for the programs that know them.
			const bool hidden = params.value(QStringLiteral("Hidden")) == QLatin1String("1");
			ask([hidden] { return QByteArray(hidden ? "XMLHIDDEN" : "XML"); },
			    [respond](const QByteArray &xml) { respond(200, "text/xml", xml); });
			return;
		}
		ask([function, params] { return QByteArray("FN") + function.toUtf8() + '\n' + encode(params); },
		    [respond](const QByteArray &answer) {
			    const bool ok = answer.startsWith("OK ");
			    respond(ok ? 200 : 500, "text/plain", answer.mid(3));
		    });
	}

	void acceptTcp()
	{
		while (QTcpSocket *s = tcp->nextPendingConnection()) {
			connect(s, &QTcpSocket::disconnected, this, [this, s] {
				for (auto &list : subscribers)
					list.removeAll(s);
				buffers.remove(s);
				s->deleteLater();
			});
			connect(s, &QTcpSocket::readyRead, this, [this, s] { readTcp(s); });
		}
	}

	void readTcp(QTcpSocket *s)
	{
		QByteArray &buffer = buffers[s];
		buffer += s->readAll();
		int at;
		while ((at = buffer.indexOf('\n')) >= 0) {
			QByteArray line = buffer.left(at);
			buffer.remove(0, at + 1);
			if (line.endsWith('\r'))
				line.chop(1);
			command(s, QString::fromUtf8(line));
		}
		if (buffer.size() > 64 * 1024)
			s->abort();
	}

	void command(QTcpSocket *s, const QString &line)
	{
		QPointer<QTcpSocket> socket(s);
		auto write = [socket](const QByteArray &data) {
			if (socket)
				socket->write(data);
		};
		const QString verb = line.section(QLatin1Char(' '), 0, 0).toUpper();
		const QString rest = line.section(QLatin1Char(' '), 1);
		if (verb == QLatin1String("FUNCTION")) {
			const QString name = rest.section(QLatin1Char(' '), 0, 0);
			QMap<QString, QString> params;
			for (const auto &[k, v] : QUrlQuery(rest.section(QLatin1Char(' '), 1)).queryItems(QUrl::FullyDecoded))
				params.insert(canonical(k), v);
			ask([name, params] { return QByteArray("FN") + name.toUtf8() + '\n' + encode(params); },
			    [write](const QByteArray &answer) {
				    write(answer.startsWith("OK ") ? QByteArray("FUNCTION OK Completed\r\n")
								   : "FUNCTION ER " + answer.mid(3) + "\r\n");
			    });
		} else if (verb == QLatin1String("XML")) {
			ask([] { return QByteArray("XML"); },
			    [write](const QByteArray &xml) { write("XML " + QByteArray::number(xml.size()) + "\r\n" + xml); });
		} else if (verb == QLatin1String("TALLY")) {
			ask([] { return QByteArray("TALLY"); }, [write](const QByteArray &t) { write("TALLY OK " + t + "\r\n"); });
		} else if (verb == QLatin1String("ACTS")) {
			const QString name = rest.section(QLatin1Char(' '), 0, 0), input = rest.section(QLatin1Char(' '), 1, 1);
			ask([name, input] { return "ACTS" + name.toUtf8() + '\n' + input.toUtf8(); },
			    [write, name, input](const QByteArray &v) {
				    write(v.isNull() || v.isEmpty() ? "ACTS ER " + name.toUtf8() + " not found\r\n"
								    : "ACTS OK " + name.toUtf8() + ' ' + input.toUtf8() + ' ' + v + "\r\n");
			    });
		} else if (verb == QLatin1String("SUBSCRIBE") || verb == QLatin1String("UNSUBSCRIBE")) {
			const QString topic = rest.trimmed().toUpper();
			if (topic != QLatin1String("TALLY") && topic != QLatin1String("ACTS")) {
				write(verb.toUtf8() + " ER unknown\r\n");
				return;
			}
			subscribers[topic].removeAll(s);
			if (verb == QLatin1String("SUBSCRIBE"))
				subscribers[topic].push_back(s);
			write(verb.toUtf8() + " OK " + topic.toUtf8() + "\r\n");
		} else if (verb == QLatin1String("VERSION")) {
			write("VERSION OK 27.0.0.0\r\n");
		} else if (verb == QLatin1String("QUIT")) {
			write("QUIT OK Bye\r\n");
			s->disconnectFromHost();
		} else if (!verb.isEmpty()) {
			write(verb.toUtf8() + " ER unknown command\r\n");
		}
	}

	static QString canonical(const QString &key)
	{
		static const QStringList known{QStringLiteral("Input"), QStringLiteral("Value"), QStringLiteral("Duration"),
					       QStringLiteral("SelectedName"), QStringLiteral("SelectedIndex"), QStringLiteral("Mix"),
					       QStringLiteral("Channel"), QStringLiteral("Hidden")};
		for (const QString &k : known)
			if (k.compare(key, Qt::CaseInsensitive) == 0)
				return k;
		return key;
	}

	static QByteArray encode(const QMap<QString, QString> &params)
	{
		QUrlQuery q;
		for (auto it = params.begin(); it != params.end(); ++it)
			q.addQueryItem(it.key(), QString::fromUtf8(QUrl::toPercentEncoding(it.value())));
		return q.toString(QUrl::FullyEncoded).toUtf8();
	}

	Ask ask;
	QTcpServer *http = nullptr, *tcp = nullptr;
	QHash<QTcpSocket *, QByteArray> buffers;
	QHash<QString, QList<QPointer<QTcpSocket>>> subscribers;
};

namespace {

// Runs one request on the UI thread. Requests are small strings ("XML", "TALLY", "FN<name>\n<query>",
// "ACTS<name>\n<input>") so the worker stays free of Engine types.
QByteArray answer(Engine *engine, const QByteArray &request)
{
	if (request.isEmpty())
		return {};
	if (request == "XML")
		return ApiFunctions::stateXml(engine).toUtf8();
	if (request == "XMLHIDDEN")
		return ApiFunctions::stateXml(engine, true).toUtf8();
	if (request == "TALLY")
		return ApiFunctions::tally(engine).toUtf8();
	if (request == "SLIDES")
		return SlidesWeb::stateJson(engine);
	if (request == "LINKINFO")
		return engine->linkInfo();
	if (request == "FUNCTIONS")
		return ApiFunctions::functionsJson();
	if (request.startsWith("SLIDEFILE")) {
		const int nl = request.indexOf('\n');
		return SlidesWeb::pictureFile(engine, QString::fromUtf8(request.mid(nl + 1)), request.mid(9, nl - 9).toInt()).toUtf8();
	}
	if (request.startsWith("DECK")) {
		Shortcuts *shortcuts = Shortcuts::instance();
		if (!shortcuts)
			return QByteArray("{\"keys\":{}}");
		const bool up = request.startsWith("DECKUP");
		const int from = up ? 6 : 4;
		const int nl = request.indexOf('\n');
		const QString key = QString::fromUtf8(request.mid(from, nl - from));
		if (!key.isEmpty())
			shortcuts->deckPressed(key, QString::fromUtf8(request.mid(nl + 1)), up);
		return shortcuts->deckState();
	}
	if (request.startsWith("ACTS")) {
		const int nl = request.indexOf('\n');
		QString value;
		if (!ApiFunctions::activator(engine, QString::fromUtf8(request.mid(4, nl - 4)), QString::fromUtf8(request.mid(nl + 1)),
					     &value))
			return {};
		return value.toUtf8();
	}
	if (request.startsWith("FN")) {
		const int nl = request.indexOf('\n');
		const QString function = QString::fromUtf8(request.mid(2, nl - 2));
		QMap<QString, QString> params;
		for (const auto &[k, v] : QUrlQuery(QString::fromUtf8(request.mid(nl + 1))).queryItems(QUrl::FullyDecoded))
			params.insert(k, v);
		const ApiFunctions::Result r = ApiFunctions::run(engine, function, params);
		blog(r.ok ? LOG_INFO : LOG_WARNING, "[obsMix API] %s %s: %s", function.toUtf8().constData(),
		     params.value(QStringLiteral("Input")).toUtf8().constData(), r.text.toUtf8().constData());
		return (r.ok ? QByteArray("OK ") : QByteArray("ER ")) + r.text.toUtf8();
	}
	return {};
}

} // namespace

ApiServer::ApiServer(Engine *engine_, QObject *parent, quint16 httpPort, quint16 tcpPort)
	: QObject(parent), engine(engine_), fixedHttp(httpPort), fixedTcp(tcpPort)
{
	current = this;
	connect(engine, &Engine::stateChanged, this, &ApiServer::pushChanges);
	connect(engine, &Engine::inputsChanged, this, &ApiServer::pushChanges);
	start();
}

ApiServer::~ApiServer()
{
	stop();
	if (current == this)
		current = nullptr;
}

void ApiServer::reconfigure()
{
	stop();
	start();
}

void ApiServer::start()
{
	alive = std::make_shared<bool>(true);
	lastTally.clear();
	lastActs.clear();
	QSettings s;
	if (!fixedHttp && !s.value(QStringLiteral("api/enabled"), true).toBool()) {
		statusText = tr("off");
		return;
	}
	const quint16 httpPort = fixedHttp ? fixedHttp : quint16(s.value(QStringLiteral("api/httpPort"), 8088).toUInt());
	const quint16 tcpPort = fixedTcp ? fixedTcp : quint16(s.value(QStringLiteral("api/tcpPort"), 8099).toUInt());

	// The worker asks the UI thread (this object's) and gets the answer back on its own thread.
	std::weak_ptr<bool> weakAlive = alive;
	QPointer<ApiServer> self(this);
	thread = new QThread;
	thread->setObjectName(QStringLiteral("obsMix API"));
	auto *w = new Worker([self, weakAlive](std::function<QByteArray()> request, std::function<void(QByteArray)> reply) {
		QObject *workerContext = QThread::currentThread()->property("apiWorker").value<QObject *>();
		QMetaObject::invokeMethod(
			self.data(),
			[self, weakAlive, request, reply, workerContext] {
				if (!self || weakAlive.expired())
					return;
				const QByteArray result = answer(self->engine, request());
				QMetaObject::invokeMethod(workerContext, [reply, result] { reply(result); }, Qt::QueuedConnection);
			},
			Qt::QueuedConnection);
	});
	worker = w;
	w->moveToThread(thread);
	thread->setProperty("apiWorker", QVariant::fromValue<QObject *>(w));
	thread->start();
	QString status;
	QMetaObject::invokeMethod(w, [w, httpPort, tcpPort, &status] { status = w->listen(httpPort, tcpPort); },
				  Qt::BlockingQueuedConnection);
	statusText = status;
	listeningHttp = status.startsWith(QStringLiteral("HTTP %1 busy").arg(httpPort)) ? 0 : httpPort;
	blog(LOG_INFO, "[obsMix API] %s", statusText.toUtf8().constData());
}

void ApiServer::stop()
{
	alive.reset();
	if (thread) {
		Worker *w = worker;
		// Its servers close (and free their ports) before the thread ends.
		QMetaObject::invokeMethod(w, [w] { delete w; }, Qt::BlockingQueuedConnection);
		thread->quit();
		thread->wait(3000);
		delete thread;
	}
	thread = nullptr;
	worker = nullptr;
	listeningHttp = 0;
	statusText = tr("off");
}

void ApiServer::pushChanges()
{
	if (!worker)
		return;
	Worker *w = worker;
	const QString tally = ApiFunctions::tally(engine);
	if (tally != lastTally) {
		lastTally = tally;
		const QByteArray line = "TALLY OK " + tally.toUtf8() + "\r\n";
		QMetaObject::invokeMethod(w, [w, line] { w->push(QStringLiteral("TALLY"), line); }, Qt::QueuedConnection);
	}
	// Activators that change with switching: Input (Program), InputPreview, Overlay1-8.
	QHash<QString, QString> acts;
	const int count = int(engine->inputs().size());
	QStringList names{QStringLiteral("Input"), QStringLiteral("InputPreview")};
	for (int o = 1; o <= Engine::OverlayCount; o++)
		names << QStringLiteral("Overlay%1").arg(o);
	for (int n = 1; n <= count; n++)
		for (const QString &name : names) {
			QString value;
			if (ApiFunctions::activator(engine, name, QString::number(n), &value))
				acts.insert(name + QLatin1Char(' ') + QString::number(n), value);
		}
	QByteArray lines;
	for (auto it = acts.begin(); it != acts.end(); ++it)
		if (lastActs.value(it.key()) != it.value() && (lastActs.contains(it.key()) || it.value() != QLatin1String("0")))
			lines += "ACTS OK " + it.key().toUtf8() + ' ' + it.value().toUtf8() + "\r\n";
	lastActs = acts;
	if (!lines.isEmpty())
		QMetaObject::invokeMethod(w, [w, lines] { w->push(QStringLiteral("ACTS"), lines); }, Qt::QueuedConnection);
}

namespace {
std::mutex publishedLock;
QHash<QString, QByteArray> &publishedData()
{
	static QHash<QString, QByteArray> data;
	return data;
}
} // namespace

void ApiServer::publish(const QString &name, const QByteArray &json)
{
	std::lock_guard<std::mutex> lock(publishedLock);
	publishedData().insert(name.toLower(), json);
}

QByteArray ApiServer::published(const QString &name)
{
	std::lock_guard<std::mutex> lock(publishedLock);
	return publishedData().value(name.toLower());
}
