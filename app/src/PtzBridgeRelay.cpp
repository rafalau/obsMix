#include "PtzBridgeRelay.hpp"

#include "PtzBridgeScan.hpp"

#include <QDateTime>
#include <QPointer>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QUrl>

#include <functional>

namespace {

constexpr qint64 MaxQueued = 512 * 1024; // to a slow side: beyond it, the other side is not read
constexpr int UdpIdleMs = 120000;
constexpr int MaxUdpSessions = 64;

using Heard = std::function<void()>;

struct Destination {
	QHostAddress address; // null: the camera was not found yet
	quint16 port = 0;
	bool operator==(const Destination &o) const { return address == o.address && port == o.port; }
	bool valid() const { return !address.isNull() && port; }
};

// Base of what listens, so sync() can point it at the camera's new address.
class Listener : public QObject {
public:
	Heard heard;
	void setDestination(const Destination &d)
	{
		if (d == destination)
			return;
		destination = d;
		dropAll(); // whoever was connected was talking to another camera
	}

protected:
	virtual void dropAll() = 0;
	Destination destination;
};

class UdpListener : public Listener {
public:
	bool listen(const QHostAddress &address, quint16 port)
	{
		connect(&front, &QUdpSocket::readyRead, this, [this] { fromClients(); });
		connect(&purge, &QTimer::timeout, this, [this] { dropIdle(); });
		purge.start(30000);
		if (!front.bind(address, port, QAbstractSocket::DontShareAddress))
			return false;
		buffers(front);
		return true;
	}

private:
	struct Session {
		QUdpSocket *up;
		qint64 last;
	};
	static void buffers(QUdpSocket &s) // video comes in bursts
	{
		s.setSocketOption(QAbstractSocket::ReceiveBufferSizeSocketOption, 1 << 20);
		s.setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 1 << 20);
	}
	void fromClients()
	{
		QHostAddress client;
		quint16 port = 0;
		while (front.hasPendingDatagrams()) {
			const qint64 size = front.readDatagram(data, sizeof(data), &client, &port);
			if (size < 0)
				break;
			if (!destination.valid())
				continue;
			const QString key = client.toString() + QLatin1Char(':') + QString::number(port);
			auto it = sessions.find(key);
			if (it == sessions.end()) {
				if (sessions.size() >= MaxUdpSessions)
					continue;
				it = sessions.insert(key, {open(client, port), 0});
			}
			it->last = QDateTime::currentMSecsSinceEpoch();
			it->up->writeDatagram(data, size, destination.address, destination.port);
		}
	}
	QUdpSocket *open(const QHostAddress &client, quint16 port)
	{
		auto *up = new QUdpSocket(this);
		up->bind(QHostAddress(QHostAddress::AnyIPv4), 0);
		buffers(*up);
		connect(up, &QUdpSocket::readyRead, this, [this, up, client, port] {
			QHostAddress from;
			while (up->hasPendingDatagrams()) {
				const qint64 size = up->readDatagram(data, sizeof(data), &from);
				if (size < 0)
					break;
				if (from.toIPv4Address() != destination.address.toIPv4Address())
					continue;
				front.writeDatagram(data, size, client, port);
				heard();
			}
		});
		return up;
	}
	void dropIdle()
	{
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		for (auto it = sessions.begin(); it != sessions.end();) {
			if (now - it->last > UdpIdleMs) {
				it->up->deleteLater();
				it = sessions.erase(it);
			} else {
				++it;
			}
		}
	}
	void dropAll() override
	{
		for (const Session &s : std::as_const(sessions))
			s.up->deleteLater();
		sessions.clear();
	}

	QUdpSocket front;
	QTimer purge;
	QHash<QString, Session> sessions;
	char data[65536];
};

// One TCP connection: the client's socket and the camera's. Deletes itself when both ends are done.
class Link : public QObject {
public:
	Link(QTcpSocket *client_, QObject *parent, Heard heard_) : QObject(parent), client(client_), heard(std::move(heard_))
	{
		client->setParent(this);
		for (QTcpSocket *s : {client, &camera}) {
			s->setReadBufferSize(MaxQueued);
			s->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
			s->setSocketOption(QAbstractSocket::LowDelayOption, 1);
			connect(s, &QTcpSocket::readyRead, this, [this] { pump(); });
			connect(s, &QTcpSocket::bytesWritten, this, [this] { pump(); });
		}
		connect(client, &QTcpSocket::disconnected, this, [this] { ended(&camera); });
		connect(&camera, &QTcpSocket::disconnected, this, [this] {
			pump();
			cameraDone();
			ended(client);
		});
		connect(&camera, &QTcpSocket::connected, this, [this] { pump(); });
		connect(&camera, &QTcpSocket::errorOccurred, this, [this] {
			if (!wasConnected)
				deleteLater(); // refused / unreachable
		});
		QTimer::singleShot(5000, this, [this] {
			if (!wasConnected)
				deleteLater();
		});
	}
	~Link() override
	{
		client->disconnect(this);
		camera.disconnect(this);
	}
	void open(const Destination &d) { camera.connectToHost(d.address, d.port); }

protected:
	virtual void toCamera(const QByteArray &data) { camera.write(data); }
	virtual void toClient(const QByteArray &data) { client->write(data); }
	virtual void cameraDone() {}
	virtual void pump()
	{
		wasConnected = wasConnected || camera.state() == QAbstractSocket::ConnectedState;
		if (wasConnected && client->bytesAvailable() && camera.bytesToWrite() < MaxQueued)
			toCamera(client->readAll());
		if (camera.bytesAvailable() && client->bytesToWrite() < MaxQueued) {
			heard();
			toClient(camera.readAll());
		}
	}
	// One side closed: what is still on its way to the other goes out first.
	void ended(QTcpSocket *other)
	{
		if (other->state() == QAbstractSocket::UnconnectedState) {
			deleteLater();
			return;
		}
		connect(other, &QTcpSocket::disconnected, this, &QObject::deleteLater);
		other->disconnectFromHost();
		QTimer::singleShot(5000, this, &QObject::deleteLater);
	}

	QTcpSocket *client;
	QTcpSocket camera;
	Heard heard;
	bool wasConnected = false;
};

class TcpListener : public Listener {
public:
	bool listen(const QHostAddress &address, quint16 port)
	{
		connect(&server, &QTcpServer::newConnection, this, [this] {
			while (QTcpSocket *client = server.nextPendingConnection())
				accept(client);
		});
		return server.listen(address, port);
	}

protected:
	virtual void accept(QTcpSocket *client)
	{
		if (!destination.valid()) {
			client->abort();
			client->deleteLater();
			return;
		}
		(new Link(client, &links, heard))->open(destination);
	}
	void dropAll() override
	{
		const QObjectList all = links.children();
		for (QObject *link : all)
			link->deleteLater();
	}

	QTcpServer server;
	QObject links;
};

struct Head { // of an HTTP message
	QList<QByteArray> lines;
	QByteArray value(const char *name) const
	{
		const QByteArray prefix = QByteArray(name).toLower() + ':';
		for (const QByteArray &l : lines)
			if (l.toLower().startsWith(prefix))
				return l.mid(prefix.size()).trimmed();
		return {};
	}
	void remove(const char *name)
	{
		const QByteArray prefix = QByteArray(name).toLower() + ':';
		lines.removeIf([&](const QByteArray &l) { return l.toLower().startsWith(prefix); });
	}
	void set(const char *name, const QByteArray &value)
	{
		remove(name);
		lines << QByteArray(name) + ": " + value;
	}
	QByteArray bytes() const { return lines.join("\r\n") + "\r\n\r\n"; }
	// Takes the head out of `buffer`; false: it is not all there yet.
	bool take(QByteArray &buffer)
	{
		const qsizetype end = buffer.indexOf("\r\n\r\n");
		if (end < 0)
			return false;
		lines.clear();
		for (const QByteArray &l : buffer.left(end).split('\n'))
			lines << (l.endsWith('\r') ? l.chopped(1) : l);
		buffer.remove(0, end + 4);
		return true;
	}
};

// The video port of the cameras' web pages: one for all of them, so the page that asks (Origin) says which
// camera it is. One request per connection, as the next could be for another camera.
class VideoLink : public Link {
public:
	using Find = std::function<PtzBridgeRelay::Target(int number)>;
	VideoLink(QTcpSocket *client, QObject *parent, Heard heard, Find find_)
		: Link(client, parent, std::move(heard)), find(std::move(find_))
	{
		QTimer::singleShot(0, this, [this] { pump(); }); // the request may be here already
	}

private:
	void pump() override
	{
		if (!asked) {
			request += client->readAll();
			Head head;
			if (!head.take(request)) {
				if (request.size() > 65536)
					deleteLater();
				return;
			}
			ask(head);
		}
		Link::pump();
		if (wasConnected && !request.isEmpty()) { // the head as rewritten, and what came with it
			camera.write(request);
			request.clear();
		}
	}
	void ask(Head &head)
	{
		asked = true;
		QByteArray page = head.value("Origin");
		if (!PtzBridgeRelay::cameraOfPage(page))
			page = head.value("Referer");
		target = find(PtzBridgeRelay::cameraOfPage(page));
		if (target.address.isEmpty()) {
			client->write("HTTP/1.1 502 Bad Gateway\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
			client->disconnectFromHost();
			return;
		}
		upgrade = !head.value("Upgrade").isEmpty();
		webRtc = head.lines.first().startsWith("POST /index/api/");
		if (!upgrade)
			head.set("Connection", "close");
		if (webRtc)
			head.remove("Accept-Encoding"); // its answer has to be readable
		head.set("Host", target.address.toLatin1() + ':' + QByteArray::number(target.videoPort));
		request.prepend(head.bytes());
		open({QHostAddress(target.address), quint16(target.videoPort)});
	}
	void toCamera(const QByteArray &data) override
	{
		camera.write(request); // always first
		request.clear();
		camera.write(data);
	}
	void toClient(const QByteArray &data) override
	{
		if (answered) {
			client->write(data);
			return;
		}
		answer += data;
		if (!gotHead) {
			if (!answerHead.take(answer)) {
				if (answer.size() > 65536)
					deleteLater();
				return;
			}
			gotHead = true;
			if (!upgrade)
				answerHead.set("Connection", "close");
			webRtc = webRtc && answerHead.value("Transfer-Encoding").isEmpty();
		}
		if (webRtc) {
			const QByteArray length = answerHead.value("Content-Length");
			if (answer.size() < 1 << 20 && (length.isEmpty() || answer.size() < length.toLongLong()))
				return; // the rest is coming
		}
		finishAnswer();
	}
	void cameraDone() override
	{
		if (gotHead && !answered)
			finishAnswer();
	}
	void finishAnswer()
	{
		answered = true;
		if (webRtc) {
			answer = PtzBridgeRelay::rewriteWebRtc(answer, target.address, client->localAddress().toString(),
							       target.webRtcPort, target.number);
			answerHead.set("Content-Length", QByteArray::number(answer.size()));
		}
		client->write(answerHead.bytes() + answer);
		answer.clear();
	}

	Find find;
	PtzBridgeRelay::Target target;
	QByteArray request, answer;
	Head answerHead;
	bool asked = false, upgrade = false, webRtc = false, gotHead = false, answered = false;
};

class VideoListener : public TcpListener {
public:
	VideoLink::Find find;

protected:
	void accept(QTcpSocket *client) override { new VideoLink(client, &links, heard, find); }
};

} // namespace

const QVector<PtzBridgeRelay::Service> &PtzBridgeRelay::services()
{
	static const QVector<Service> all{
		{"visca-ip", 2, 52381, true}, {"visca-udp", 1, 1259, true}, {"visca-tcp", 3, 5678, false},
		{"rtsp", 54, 554, false},     {"srt", 70, 0, true},         {"web", 80, 80, false},
		{"webrtc", WebRtcOffset, 0, true},
	};
	return all;
}

int PtzBridgeRelay::portOf(int camera, const char *serviceId)
{
	for (const Service &s : services())
		if (qstrcmp(s.id, serviceId) == 0)
			return port(camera, s);
	return 0;
}

int PtzBridgeRelay::cameraOfPort(int port, const char *serviceId)
{
	for (const Service &s : services()) {
		if (qstrcmp(s.id, serviceId) != 0)
			continue;
		const int rest = port - 10000 - s.offset;
		const int camera = rest / 100;
		return rest >= 100 && rest % 100 == 0 && camera <= 99 ? camera : 0;
	}
	return 0;
}

int PtzBridgeRelay::cameraOfPage(const QByteArray &origin)
{
	const int port = QUrl(QString::fromLatin1(origin)).port() - 10000;
	return port > 100 && port < 10000 && port % 100 == 80 ? port / 100 : 0;
}

QByteArray PtzBridgeRelay::rewriteWebRtc(QByteArray answer, const QString &camera, const QString &bridge, int webRtcPort, int number)
{
	const QByteArray from = camera.toLatin1(), to = bridge.toLatin1(), fromPort = QByteArray::number(webRtcPort),
			 toPort = QByteArray::number(10000 + number * 100 + WebRtcOffset);
	answer.replace(' ' + from + ' ' + fromPort + " typ", ' ' + to + ' ' + toPort + " typ");
	for (const char *start : {"m=video ", "m=audio ", "m=application "})
		answer.replace(start + fromPort + ' ', start + toPort + ' ');
	answer.replace("a=rtcp:" + fromPort + ' ', "a=rtcp:" + toPort + ' ');
	answer.replace("IN IP4 " + from + '\\', "IN IP4 " + to + '\\'); // inside JSON: \r\n is written out
	answer.replace("IN IP4 " + from + '\r', "IN IP4 " + to + '\r');
	return answer;
}

void PtzBridgeRelay::start()
{
	timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &PtzBridgeRelay::sync);
	timer->start(3000); // ZeroTier may come and go
	sync();
}

void PtzBridgeRelay::stop()
{
	delete timer;
	timer = nullptr;
	qDeleteAll(open);
	open.clear();
}

void PtzBridgeRelay::configure(const QVector<Target> &targets)
{
	cameras = targets;
	if (timer)
		sync();
}

void PtzBridgeRelay::sync()
{
	const QStringList addresses = testBind.isEmpty() ? PtzBridgeScan::zeroTierAddresses() : QStringList{testBind};
	struct Wanted {
		QString address;
		int port;
		bool udp;
		Destination to;
		QString camera;
	};
	QHash<QString, Wanted> wanted;
	for (const QString &address : addresses) {
		for (const Target &c : std::as_const(cameras)) {
			for (const Service &s : services()) {
				const bool webRtc = s.offset == WebRtcOffset;
				const int cameraPort = s.cameraPort ? s.cameraPort : webRtc ? c.webRtcPort : c.srtPort;
				if (!cameraPort)
					continue;
				const int p = port(c.number, s);
				wanted.insert(QStringLiteral("%1|%2:%3").arg(s.udp ? "udp" : "tcp", address).arg(p),
					      {address, p, s.udp, {QHostAddress(c.address), quint16(cameraPort)}, c.address});
			}
			// The page asks for its video at the address it was opened from, on the camera's own port.
			if (c.videoPort)
				wanted.insert(QStringLiteral("video|%1:%2").arg(address).arg(c.videoPort),
					      {address, c.videoPort, false, {}, {}});
		}
	}
	for (auto it = open.begin(); it != open.end();) {
		if (wanted.contains(it.key())) {
			++it;
		} else {
			delete it.value();
			it = open.erase(it);
		}
	}
	QSet<QString> failed;
	for (auto it = wanted.begin(); it != wanted.end(); ++it) {
		const Wanted &w = it.value();
		const bool video = it.key().startsWith(QLatin1String("video|"));
		auto *listener = static_cast<Listener *>(open.value(it.key()));
		if (!listener) {
			bool ok = false;
			const QHostAddress address(w.address);
			if (video) {
				auto *l = new VideoListener;
				l->find = [this, videoPort = w.port](int number) {
					QVector<Target> here; // the cameras with this video port
					for (const Target &c : std::as_const(cameras)) {
						if (c.videoPort != videoPort)
							continue;
						if (c.number == number)
							return c;
						here.push_back(c);
					}
					return !number && here.size() == 1 ? here.first() : Target{};
				};
				ok = l->listen(address, quint16(w.port));
				listener = l;
			} else if (w.udp) {
				auto *l = new UdpListener;
				ok = l->listen(address, quint16(w.port));
				listener = l;
			} else {
				auto *l = new TcpListener;
				ok = l->listen(address, quint16(w.port));
				listener = l;
			}
			if (!ok) {
				delete listener;
				failed.insert(QStringLiteral("%1:%2").arg(w.address).arg(w.port));
				continue;
			}
			listener->setParent(this);
			open.insert(it.key(), listener);
		}
		listener->heard = [this, camera = w.camera] {
			if (!camera.isEmpty())
				heard[camera] = QDateTime::currentMSecsSinceEpoch();
		};
		if (!video)
			listener->setDestination(w.to);
	}
	emit state(addresses, failed, heard);
}
