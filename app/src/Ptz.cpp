#include "Ptz.hpp"

#include "NdiRuntime.hpp"

#include <obs.h>

#include <QElapsedTimer>
#include <QHostAddress>
#include <QHostInfo>
#include <QPointer>
#include <QTcpSocket>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <mutex>

using namespace Ptz;

// ---------------------------------------------------------------------------
// Settings

QString Ptz::protocolName(Protocol protocol)
{
	switch (protocol) {
	case Protocol::None:
		return QObject::tr("None");
	case Protocol::ViscaSony:
		return QObject::tr("VISCA over IP (Sony, UDP 52381)");
	case Protocol::ViscaUdp:
		return QObject::tr("VISCA over UDP (port 1259)");
	case Protocol::ViscaTcp:
		return QObject::tr("VISCA over TCP (port 5678)");
	case Protocol::Ndi:
		return QObject::tr("NDI (through the NDI connection)");
	}
	return {};
}

int Ptz::defaultPort(Protocol protocol)
{
	switch (protocol) {
	case Protocol::ViscaSony:
		return 52381;
	case Protocol::ViscaUdp:
		return 1259;
	case Protocol::ViscaTcp:
		return 5678;
	default:
		return 0;
	}
}

QJsonObject Settings::toJson() const
{
	QJsonObject o;
	o["protocol"] = int(protocol);
	o["host"] = host;
	o["port"] = port;
	o["panSpeed"] = panSpeed;
	o["zoomSpeed"] = zoomSpeed;
	o["focusSpeed"] = focusSpeed;
	o["positionSpeed"] = positionSpeed;
	o["tally"] = tally;
	return o;
}

Settings Settings::fromJson(const QJsonObject &o)
{
	Settings s;
	s.protocol = Protocol(std::clamp(o["protocol"].toInt(), 0, int(Protocol::Ndi)));
	s.host = o["host"].toString();
	s.port = o["port"].toInt(defaultPort(s.protocol));
	s.panSpeed = std::clamp(o["panSpeed"].toDouble(s.panSpeed), 0.0, 1.0);
	s.zoomSpeed = std::clamp(o["zoomSpeed"].toDouble(s.zoomSpeed), 0.0, 1.0);
	s.focusSpeed = std::clamp(o["focusSpeed"].toDouble(s.focusSpeed), 0.0, 1.0);
	s.positionSpeed = std::clamp(o["positionSpeed"].toDouble(s.positionSpeed), 0.0, 1.0);
	s.tally = o["tally"].toBool();
	return s;
}

QJsonObject Position::toJson() const
{
	QJsonObject o;
	if (!valid)
		return o;
	o["pan"] = pan;
	o["tilt"] = tilt;
	o["panDigits"] = panDigits;
	o["tiltDigits"] = tiltDigits;
	o["zoom"] = zoom;
	o["focus"] = focus;
	if (preset >= 0)
		o["preset"] = preset;
	return o;
}

Position Position::fromJson(const QJsonObject &o)
{
	Position p;
	p.valid = o.contains("pan") || o.contains("preset");
	p.pan = o["pan"].toInt();
	p.tilt = o["tilt"].toInt();
	p.panDigits = std::clamp(o["panDigits"].toInt(4), 1, 6);
	p.tiltDigits = std::clamp(o["tiltDigits"].toInt(4), 1, 6);
	p.zoom = o["zoom"].toInt();
	p.focus = o["focus"].toInt(-1);
	p.preset = o["preset"].toInt(-1);
	return p;
}

// ---------------------------------------------------------------------------
// VISCA messages (camera address 1)

namespace {

QByteArray visca(std::initializer_list<int> bytes)
{
	QByteArray b;
	for (int v : bytes)
		b.append(char(v));
	return b;
}

// A value as VISCA sends it: one hex digit per byte (0p 0q 0r 0s).
void appendDigits(QByteArray &b, int value, int digits)
{
	for (int i = digits - 1; i >= 0; i--)
		b.append(char((value >> (4 * i)) & 0x0F));
}

int readDigits(const QByteArray &b, int from, int digits)
{
	int v = 0;
	for (int i = 0; i < digits && from + i < b.size(); i++)
		v = (v << 4) | (uchar(b[from + i]) & 0x0F);
	return v;
}

constexpr int MaxPanSpeed = 0x18, MaxTiltSpeed = 0x14;

QByteArray panTiltDrive(double pan, double tilt)
{
	auto speed = [](double v, int max) { return std::clamp(int(std::lround(std::abs(v) * max)), 1, max); };
	const int h = pan > 0.0 ? 0x02 : pan < 0.0 ? 0x01 : 0x03;
	const int v = tilt > 0.0 ? 0x01 : tilt < 0.0 ? 0x02 : 0x03;
	return visca({0x81, 0x01, 0x06, 0x01, speed(pan, MaxPanSpeed), speed(tilt, MaxTiltSpeed), h, v, 0xFF});
}

// Zoom / focus drive: 2p one way, 3p the other (p = speed 0..7), 00 = stop.
QByteArray drive(int command, double speed)
{
	if (speed == 0.0)
		return visca({0x81, 0x01, 0x04, command, 0x00, 0xFF});
	const int p = std::clamp(int(std::lround(std::abs(speed) * 7)), 0, 7);
	return visca({0x81, 0x01, 0x04, command, (speed > 0.0 ? 0x20 : 0x30) | p, 0xFF});
}

bool isStop(const QByteArray &m)
{
	if (m.size() == 9 && uchar(m[3]) == 0x01 && uchar(m[2]) == 0x06)
		return uchar(m[6]) == 0x03 && uchar(m[7]) == 0x03;
	return m.size() == 6 && uchar(m[2]) == 0x04 && (uchar(m[3]) == 0x07 || uchar(m[3]) == 0x08) && m[4] == 0;
}

// The kind of drive a message is (pan/tilt, zoom, focus), so a newer one replaces a waiting one.
int driveKind(const QByteArray &m)
{
	if (m.size() == 9 && uchar(m[2]) == 0x06 && uchar(m[3]) == 0x01)
		return 1;
	if (m.size() == 6 && uchar(m[2]) == 0x04 && uchar(m[3]) == 0x07)
		return 2;
	if (m.size() == 6 && uchar(m[2]) == 0x04 && uchar(m[3]) == 0x08)
		return 3;
	return 0;
}

} // namespace

// ---------------------------------------------------------------------------
// Link: the network side, on the PTZ thread

struct Camera::Owner {
	std::mutex mutex;
	Camera *camera = nullptr;

	// Runs `work` on the UI thread with the camera, unless it is gone by then.
	void post(std::function<void(Camera *)> work)
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (camera)
			QMetaObject::invokeMethod(
				camera, [c = camera, work = std::move(work)] { work(c); }, Qt::QueuedConnection);
	}
};

class Camera::Link : public QObject {
public:
	explicit Link(std::shared_ptr<Owner> owner_) : owner(std::move(owner_)) {}

	void open(Protocol p, const QString &host_, int port_)
	{
		close();
		protocol = p;
		host = host_.trimmed();
		port = port_;
		address = QHostAddress(host);
		if (address.isNull() && !host.isEmpty()) {
			// A name: looked up here, on the PTZ thread (never on the UI thread).
			const QHostInfo info = QHostInfo::fromName(host);
			for (const QHostAddress &a : info.addresses())
				if (a.protocol() == QAbstractSocket::IPv4Protocol) {
					address = a;
					break;
				}
		}
		if (address.isNull()) {
			report(State::NoAnswer);
			return;
		}
		if (protocol == Protocol::ViscaTcp) {
			tcp = new QTcpSocket(this);
			tcp->setSocketOption(QAbstractSocket::LowDelayOption, 1);
			QObject::connect(tcp, &QTcpSocket::readyRead, this, [this] { readTcp(); });
			QObject::connect(tcp, &QTcpSocket::connected, this, [this] { checkAlive(); });
			QObject::connect(tcp, &QTcpSocket::disconnected, this, [this] { report(State::NoAnswer); });
			QObject::connect(tcp, &QTcpSocket::errorOccurred, this, [this] { report(State::NoAnswer); });
			tcp->connectToHost(address, quint16(port));
		} else {
			udp = new QUdpSocket(this);
			udp->bind(QHostAddress(QHostAddress::AnyIPv4), 0);
			QObject::connect(udp, &QUdpSocket::readyRead, this, [this] { readUdp(); });
			if (protocol == Protocol::ViscaSony) {
				// Resets the camera's sequence number for us (Sony's "RESET" control command).
				QByteArray reset;
				appendHeader(reset, 0x0200, 1);
				reset.append(char(0x01));
				udp->writeDatagram(reset, address, quint16(port));
			}
			checkAlive();
		}
		ticker = new QTimer(this);
		ticker->setInterval(100);
		QObject::connect(ticker, &QTimer::timeout, this, [this] { tick(); });
		ticker->start();
		report(State::Connecting);
	}

	void close()
	{
		delete ticker;
		ticker = nullptr;
		delete udp;
		udp = nullptr;
		delete tcp;
		tcp = nullptr;
		std::deque<Inquiry> old;
		old.swap(inquiries);
		for (Inquiry &q : old)
			if (q.done)
				q.done({}); // a chain of inquiries stops at an empty answer
		inquiries.clear();
		for (Drive &d : drives)
			d = Drive();
	}

	// A command. Drives (pan/tilt, zoom, focus) are sent at most every 40 ms each, the newest one
	// winning; a stop is sent once more a moment later (UDP may lose it, and a camera that never got
	// it would keep turning).
	void send(const QByteArray &message)
	{
		const int kind = driveKind(message);
		if (kind == 0) {
			write(message, false);
			return;
		}
		Drive &d = drives[size_t(kind)];
		if (message == d.last && !isStop(message))
			return;
		d.pending = message;
		d.repeatStopAt = 0;
		if (!d.sent.isValid() || d.sent.elapsed() >= 40)
			flush(d);
	}

	void inquire(const QByteArray &message, std::function<void(const QByteArray &reply)> done)
	{
		Inquiry q;
		q.message = message;
		q.done = std::move(done);
		inquiries.push_back(std::move(q));
		if (inquiries.size() == 1)
			sendInquiry();
	}

	void readPosition(std::function<void(const Position &)> done)
	{
		auto pos = std::make_shared<Position>();
		inquire(visca({0x81, 0x09, 0x06, 0x12, 0xFF}), [this, pos, done](const QByteArray &pt) {
			const int n = int(pt.size()) - 3;
			if (n < 2) {
				done({});
				return;
			}
			pos->panDigits = n == 9 ? 5 : n / 2;
			pos->tiltDigits = n - pos->panDigits;
			pos->pan = readDigits(pt, 2, pos->panDigits);
			pos->tilt = readDigits(pt, 2 + pos->panDigits, pos->tiltDigits);
			inquire(visca({0x81, 0x09, 0x04, 0x47, 0xFF}), [this, pos, done](const QByteArray &z) {
				if (z.size() < 7) {
					done({});
					return;
				}
				pos->zoom = readDigits(z, 2, 4);
				inquire(visca({0x81, 0x09, 0x04, 0x38, 0xFF}), [this, pos, done](const QByteArray &mode) {
					const bool manual = mode.size() >= 4 && uchar(mode[2]) == 0x03;
					if (!manual) {
						pos->focus = -1;
						pos->valid = true;
						done(*pos);
						return;
					}
					inquire(visca({0x81, 0x09, 0x04, 0x48, 0xFF}), [pos, done](const QByteArray &f) {
						pos->focus = f.size() >= 7 ? readDigits(f, 2, 4) : -1;
						pos->valid = true;
						done(*pos);
					});
				});
			});
		});
	}

private:
	struct Inquiry {
		QByteArray message;
		std::function<void(const QByteArray &)> done;
		QElapsedTimer sent;
	};
	struct Drive {
		QByteArray pending, last;
		QElapsedTimer sent;
		qint64 repeatStopAt = 0; // ms on `clock`; 0 = none
	};

	void report(State s)
	{
		if (s == reported)
			return;
		reported = s;
		owner->post([s](Camera *c) {
			c->linkState = s;
			emit c->stateChanged();
		});
	}

	void appendHeader(QByteArray &b, int type, int length)
	{
		b.append(char(type >> 8));
		b.append(char(type & 0xFF));
		b.append(char(length >> 8));
		b.append(char(length & 0xFF));
		const quint32 s = ++sequence;
		b.append(char(s >> 24));
		b.append(char((s >> 16) & 0xFF));
		b.append(char((s >> 8) & 0xFF));
		b.append(char(s & 0xFF));
	}

	void write(const QByteArray &message, bool inquiry)
	{
		if (protocol == Protocol::ViscaTcp) {
			if (tcp && tcp->state() == QAbstractSocket::ConnectedState)
				tcp->write(message);
			return;
		}
		if (!udp)
			return;
		if (protocol == Protocol::ViscaSony) {
			QByteArray packet;
			appendHeader(packet, inquiry ? 0x0110 : 0x0100, int(message.size()));
			packet.append(message);
			udp->writeDatagram(packet, address, quint16(port));
		} else {
			udp->writeDatagram(message, address, quint16(port));
		}
	}

	void flush(Drive &d)
	{
		if (d.pending.isEmpty())
			return;
		write(d.pending, false);
		d.last = d.pending;
		d.pending.clear();
		d.sent.start();
		if (!clock.isValid())
			clock.start();
		d.repeatStopAt = isStop(d.last) ? clock.elapsed() + 150 : 0;
	}

	void sendInquiry()
	{
		if (inquiries.empty())
			return;
		inquiries.front().sent.start();
		write(inquiries.front().message, true);
	}

	void finishInquiry(const QByteArray &reply)
	{
		if (inquiries.empty())
			return;
		Inquiry q = std::move(inquiries.front());
		inquiries.pop_front();
		sendInquiry();
		if (q.done)
			q.done(reply);
	}

	void tick()
	{
		if (!clock.isValid())
			clock.start();
		for (Drive &d : drives) {
			if (!d.pending.isEmpty() && (!d.sent.isValid() || d.sent.elapsed() >= 40))
				flush(d);
			if (d.repeatStopAt && clock.elapsed() >= d.repeatStopAt) {
				write(d.last, false);
				d.repeatStopAt = 0;
			}
		}
		// An inquiry without an answer: the camera is not there (or does not speak this protocol) - unless
		// it answered something else lately: then it just ignores that inquiry (a setting it does not have).
		if (!inquiries.empty() && inquiries.front().sent.isValid() && inquiries.front().sent.elapsed() > 800) {
			if (!heard.isValid() || heard.elapsed() > 3000)
				report(State::NoAnswer);
			finishInquiry({});
		}
		// Every 3 s: is the camera still there? (also tells whether its focus is automatic)
		if (!alive.isValid() || alive.elapsed() > 3000) {
			if (protocol == Protocol::ViscaTcp && tcp && tcp->state() == QAbstractSocket::UnconnectedState)
				tcp->connectToHost(address, quint16(port));
			checkAlive();
		}
	}

	void checkAlive()
	{
		alive.start();
		inquire(visca({0x81, 0x09, 0x04, 0x38, 0xFF}), [this](const QByteArray &reply) {
			if (reply.size() < 4)
				return;
			const bool automatic = uchar(reply[2]) != 0x03;
			owner->post([automatic](Camera *c) {
				if (c->focusAuto != automatic) {
					c->focusAuto = automatic;
					emit c->stateChanged();
				}
			});
		});
	}

	void readUdp()
	{
		while (udp && udp->hasPendingDatagrams()) {
			QByteArray data(int(udp->pendingDatagramSize()), Qt::Uninitialized);
			udp->readDatagram(data.data(), data.size());
			if (protocol == Protocol::ViscaSony) {
				if (data.size() <= 8 || uchar(data[0]) != 0x01)
					continue; // control replies (sequence reset)
				data = data.mid(8);
			}
			for (const QByteArray &m : split(data))
				handle(m);
		}
	}

	void readTcp()
	{
		tcpBuffer.append(tcp->readAll());
		int end;
		while ((end = tcpBuffer.indexOf(char(0xFF))) >= 0) {
			handle(tcpBuffer.left(end + 1));
			tcpBuffer.remove(0, end + 1);
		}
		if (tcpBuffer.size() > 4096)
			tcpBuffer.clear();
	}

	static QList<QByteArray> split(const QByteArray &data)
	{
		QList<QByteArray> out;
		int start = 0;
		for (int i = 0; i < data.size(); i++)
			if (uchar(data[i]) == 0xFF) {
				out << data.mid(start, i - start + 1);
				start = i + 1;
			}
		return out;
	}

	// 90 4y FF = accepted, 90 5y FF = done, 90 50 ... FF = an inquiry's answer, 90 6y ee FF = error.
	void handle(const QByteArray &m)
	{
		if (m.size() < 3 || (uchar(m[0]) & 0xF0) != 0x90)
			return;
		report(State::Connected);
		heard.start();
		const int kind = uchar(m[1]) & 0xF0, socket = uchar(m[1]) & 0x0F;
		if (kind == 0x50 && socket == 0 && m.size() > 3)
			finishInquiry(m);
		else if (kind == 0x60 && socket == 0 && !inquiries.empty())
			finishInquiry({}); // the camera does not know that inquiry
	}

	std::shared_ptr<Owner> owner;
	Protocol protocol = Protocol::None;
	QString host;
	int port = 0;
	QHostAddress address;
	QUdpSocket *udp = nullptr;
	QTcpSocket *tcp = nullptr;
	QByteArray tcpBuffer;
	QTimer *ticker = nullptr;
	quint32 sequence = 0;
	std::deque<Inquiry> inquiries;
	std::array<Drive, 4> drives;
	QElapsedTimer clock, alive;
	QElapsedTimer heard; // the camera's last message
	State reported = State::Off;
};

// ---------------------------------------------------------------------------
// Camera

Camera::Camera(QThread *thread_, const Settings &settings, obs_source_t *ndiSource_, QObject *parent)
	: QObject(parent),
	  thread(thread_),
	  owner(std::make_shared<Owner>())
{
	owner->camera = this;
	setSettings(settings, ndiSource_);
}

Camera::~Camera()
{
	{
		std::lock_guard<std::mutex> lock(owner->mutex);
		owner->camera = nullptr;
	}
	if (link) {
		Link *l = link;
		QMetaObject::invokeMethod(l, [l] { delete l; }, Qt::QueuedConnection);
		link = nullptr;
	}
}

void Camera::toLink(std::function<void(Link *)> work)
{
	if (Link *l = link)
		QMetaObject::invokeMethod(l, [l, work = std::move(work)] { work(l); }, Qt::QueuedConnection);
}

obs_source_t *Camera::ndi() const
{
	return ndiSource ? obs_weak_source_get_source(ndiSource) : nullptr;
}

void Camera::setSettings(const Settings &settings, obs_source_t *source)
{
	const bool reconnect = !link && !ndiCheck ? true : !settings.sameConnection(current);
	current = settings;
	if (!reconnect)
		return;
	openLink();
	ndiSource = source ? obs_source_get_weak_source(source) : nullptr;
	if (current.protocol == Protocol::Ndi) {
		// The NDI connection belongs to the input; whether the camera offers PTZ is known a moment
		// after it connects.
		linkState = State::Connecting;
		ndiCheck = new QTimer(this);
		ndiCheck->setInterval(500);
		connect(ndiCheck, &QTimer::timeout, this, [this] {
			OBSSourceAutoRelease s = ndi();
			const State now = s && Ndi::ptzSupported(s) ? State::Connected : State::NoAnswer;
			if (now != linkState) {
				linkState = now;
				emit stateChanged();
			}
		});
		ndiCheck->start();
	}
	emit stateChanged();
	if (tallyOn) {
		tallyOn = false;
		setTally(true);
	}
}

void Camera::reconnect()
{
	OBSSourceAutoRelease source = ndi();
	delete ndiCheck;
	ndiCheck = nullptr;
	if (link) {
		Link *l = link;
		QMetaObject::invokeMethod(l, [l] { delete l; }, Qt::QueuedConnection);
		link = nullptr;
	}
	setSettings(current, source);
}

void Camera::openLink()
{
	delete ndiCheck;
	ndiCheck = nullptr;
	if (link) {
		Link *l = link;
		QMetaObject::invokeMethod(l, [l] { delete l; }, Qt::QueuedConnection);
		link = nullptr;
	}
	linkState = State::Off;
	if (current.protocol == Protocol::None || current.protocol == Protocol::Ndi)
		return;
	link = new Link(owner);
	link->moveToThread(thread);
	linkState = State::Connecting;
	toLink([p = current.protocol, h = current.host, port = current.port](Link *l) { l->open(p, h, port); });
}

QString Camera::stateText() const
{
	switch (linkState) {
	case State::Off:
		return tr("Not connected");
	case State::Connecting:
		return tr("Connecting...");
	case State::Connected:
		return tr("Connected");
	case State::NoAnswer:
		return current.protocol == Protocol::Ndi ? tr("This NDI source does not offer PTZ control")
							 : tr("The camera does not answer (check the IP address and protocol)");
	}
	return {};
}

namespace {
void runNdi(obs_source_t *source, Ndi::ReceiverCommand command)
{
	if (source)
		Ndi::runOnReceiver(source, std::move(command));
}
} // namespace

void Camera::move(double pan, double tilt)
{
	pan = std::clamp(pan, -1.0, 1.0);
	tilt = std::clamp(tilt, -1.0, 1.0);
	if (current.protocol == Protocol::Ndi) {
		OBSSourceAutoRelease s = ndi();
		runNdi(s, [pan, tilt](const NDIlib_v6 *n, NDIlib_recv_instance_t r) {
			n->recv_ptz_pan_tilt_speed(r, float(-pan), float(tilt)); // NDI: + pans left
		});
		return;
	}
	const QByteArray m = panTiltDrive(pan, tilt);
	toLink([m](Link *l) { l->send(m); });
}

void Camera::zoom(double speed)
{
	speed = std::clamp(speed, -1.0, 1.0);
	if (current.protocol == Protocol::Ndi) {
		OBSSourceAutoRelease s = ndi();
		runNdi(s, [speed](const NDIlib_v6 *n, NDIlib_recv_instance_t r) { n->recv_ptz_zoom_speed(r, float(speed)); });
		return;
	}
	const QByteArray m = drive(0x07, speed);
	toLink([m](Link *l) { l->send(m); });
}

void Camera::focus(double speed)
{
	speed = std::clamp(speed, -1.0, 1.0);
	if (speed != 0.0)
		focusAuto = false; // the camera switches to manual focus by itself
	if (current.protocol == Protocol::Ndi) {
		OBSSourceAutoRelease s = ndi();
		runNdi(s, [speed](const NDIlib_v6 *n, NDIlib_recv_instance_t r) {
			n->recv_ptz_focus_speed(r, float(-speed)); // NDI: + focuses nearer
		});
		return;
	}
	if (speed != 0.0) {
		const QByteArray manual = visca({0x81, 0x01, 0x04, 0x38, 0x03, 0xFF});
		toLink([manual](Link *l) { l->send(manual); });
	}
	const QByteArray m = drive(0x08, speed);
	toLink([m](Link *l) { l->send(m); });
}

void Camera::stop()
{
	move(0, 0);
	zoom(0);
	if (!focusAuto)
		focus(0);
}

void Camera::setAutoFocus(bool on)
{
	focusAuto = on;
	if (current.protocol == Protocol::Ndi) {
		OBSSourceAutoRelease s = ndi();
		if (on)
			runNdi(s, [](const NDIlib_v6 *n, NDIlib_recv_instance_t r) { n->recv_ptz_auto_focus(r); });
		return;
	}
	const QByteArray m = visca({0x81, 0x01, 0x04, 0x38, on ? 0x02 : 0x03, 0xFF});
	toLink([m](Link *l) { l->send(m); });
}

void Camera::home()
{
	if (current.protocol == Protocol::Ndi) {
		OBSSourceAutoRelease s = ndi();
		runNdi(s, [](const NDIlib_v6 *n, NDIlib_recv_instance_t r) { n->recv_ptz_pan_tilt(r, 0.0f, 0.0f); });
		return;
	}
	const QByteArray m = visca({0x81, 0x01, 0x06, 0x04, 0xFF});
	toLink([m](Link *l) { l->send(m); });
}

void Camera::setTally(bool on)
{
	if (on == tallyOn)
		return;
	tallyOn = on;
	if (current.protocol == Protocol::Ndi || current.protocol == Protocol::None)
		return; // NDI cameras get tally from the NDI input already
	const QByteArray m = visca({0x81, 0x01, 0x7E, 0x01, 0x0A, 0x00, on ? 0x02 : 0x03, 0xFF});
	toLink([m](Link *l) { l->send(m); });
}

void Camera::readPosition(int ndiPreset, std::function<void(const Position &)> done)
{
	if (current.protocol == Protocol::Ndi) {
		OBSSourceAutoRelease s = ndi();
		Position p;
		p.valid = s && Ndi::ptzSupported(s) && ndiPreset >= 0 && ndiPreset <= 99;
		p.preset = ndiPreset;
		if (p.valid)
			runNdi(s, [ndiPreset](const NDIlib_v6 *n, NDIlib_recv_instance_t r) {
				n->recv_ptz_store_preset(r, ndiPreset);
			});
		QMetaObject::invokeMethod(this, [p, done] { done(p); }, Qt::QueuedConnection);
		return;
	}
	if (!link) {
		QMetaObject::invokeMethod(this, [done] { done({}); }, Qt::QueuedConnection);
		return;
	}
	auto o = owner;
	toLink([o, done](Link *l) {
		l->readPosition([o, done](const Position &p) { o->post([p, done](Camera *) { done(p); }); });
	});
}

void Camera::command(const QByteArray &message)
{
	if (speaksVisca())
		toLink([message](Link *l) { l->send(message); });
}

void Camera::inquire(const QByteArray &message, std::function<void(const QByteArray &)> done)
{
	if (!speaksVisca() || !link) {
		QMetaObject::invokeMethod(this, [done] { done({}); }, Qt::QueuedConnection);
		return;
	}
	auto o = owner;
	toLink([o, message, done](Link *l) {
		l->inquire(message, [o, done](const QByteArray &reply) { o->post([reply, done](Camera *) { done(reply); }); });
	});
}

void Camera::goTo(const Position &p)
{
	if (!p.valid)
		return;
	const double speed = std::max(0.05, current.positionSpeed);
	if (current.protocol == Protocol::Ndi) {
		OBSSourceAutoRelease s = ndi();
		if (p.preset >= 0)
			runNdi(s, [preset = p.preset, speed](const NDIlib_v6 *n, NDIlib_recv_instance_t r) {
				n->recv_ptz_recall_preset(r, preset, float(speed));
			});
		return;
	}
	QByteArray pt = visca({0x81, 0x01, 0x06, 0x02,
			       std::clamp(int(std::lround(speed * MaxPanSpeed)), 1, MaxPanSpeed),
			       std::clamp(int(std::lround(speed * MaxTiltSpeed)), 1, MaxTiltSpeed)});
	appendDigits(pt, p.pan, p.panDigits);
	appendDigits(pt, p.tilt, p.tiltDigits);
	pt.append(char(0xFF));
	QByteArray zoom = visca({0x81, 0x01, 0x04, 0x47});
	appendDigits(zoom, p.zoom, 4);
	zoom.append(char(0xFF));
	QList<QByteArray> messages{pt, zoom};
	if (p.focus >= 0) {
		messages << visca({0x81, 0x01, 0x04, 0x38, 0x03, 0xFF});
		QByteArray f = visca({0x81, 0x01, 0x04, 0x48});
		appendDigits(f, p.focus, 4);
		f.append(char(0xFF));
		messages << f;
		focusAuto = false;
	} else {
		messages << visca({0x81, 0x01, 0x04, 0x38, 0x02, 0xFF});
		focusAuto = true;
	}
	toLink([messages](Link *l) {
		for (const QByteArray &m : messages)
			l->send(m);
	});
}
