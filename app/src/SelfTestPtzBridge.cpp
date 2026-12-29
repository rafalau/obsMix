// --selftest: the PTZ bridge (docs/49; OBSMIX_SELFTEST_ONLY=ptzbridge). A pretend camera on 127.0.0.51 and the
// bridge on 127.0.0.1: the search finds it, VISCA (UDP and TCP) and SRT datagrams go and come back, the web
// page's video asks the right camera and its WebRTC answer points to the bridge, and a camera keeps its number.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "PtzBridge.hpp"
#include "PtzBridgeRelay.hpp"
#include "PtzBridgeScan.hpp"
#include "PtzManager.hpp"

#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QUdpSocket>

#include <memory>

namespace {

constexpr int VideoPort = 30085; // not the usual ones (30080, 8000): they can be changed
const QHostAddress CameraAddress(QStringLiteral("127.0.0.51"));
const QByteArray Version = QByteArray::fromHex("905000010511010202ff");
const QByteArray PanLeft = QByteArray::fromHex("8101060105050103ff");
const QByteArray WebRtcAnswer = "{\"sdp\":\"m=video 8600 UDP\\r\\nc=IN IP4 127.0.0.51\\r\\n"
				"a=candidate:u 1 udp 120 127.0.0.51 8600 typ host\\r\\n\"}";

struct FakeCamera : QObject {
	QUdpSocket plain, sony, srt;
	QTcpServer tcp, video;
	bool ready = true;
	QByteArray command; // last VISCA over plain UDP

	FakeCamera()
	{
		ready = plain.bind(CameraAddress, 1259) && sony.bind(CameraAddress, 52381) && srt.bind(CameraAddress, 4579) &&
			tcp.listen(CameraAddress, 5678) && video.listen(CameraAddress, VideoPort);
		for (QUdpSocket *s : {&plain, &sony, &srt})
			connect(s, &QUdpSocket::readyRead, this, [this, s] {
				while (s->hasPendingDatagrams()) {
					QByteArray data(int(s->pendingDatagramSize()), Qt::Uninitialized);
					QHostAddress from;
					quint16 port = 0;
					s->readDatagram(data.data(), data.size(), &from, &port);
					if (s == &plain)
						command = data;
					s->writeDatagram(s == &plain  ? Version
							 : s == &sony ? QByteArray::fromHex("0111000a") + data.mid(4, 4) + Version
								      : "srt:" + data,
							 from, port);
				}
			});
		connect(&tcp, &QTcpServer::newConnection, this, [this] {
			QTcpSocket *c = tcp.nextPendingConnection();
			connect(c, &QTcpSocket::readyRead, c, [c] {
				c->readAll();
				c->write(Version);
			});
		});
		connect(&video, &QTcpServer::newConnection, this, [this] {
			QTcpSocket *c = video.nextPendingConnection();
			connect(c, &QTcpSocket::readyRead, c, [c] {
				if (!c->peek(65536).contains("OFFER")) // the body may come after the head
					return;
				c->readAll();
				c->write("HTTP/1.1 200 OK\r\nConnection: keep-alive\r\nContent-Length: " +
					 QByteArray::number(WebRtcAnswer.size()) + "\r\n\r\n" + WebRtcAnswer);
			});
		});
	}
};

struct Run {
	FakeCamera camera;
	std::unique_ptr<PtzBridge> bridge;
	QUdpSocket visca, srt;
	QTcpSocket tcp, video;
	std::shared_ptr<QVector<PtzBridge::Found>> found = std::make_shared<QVector<PtzBridge::Found>>();
	std::unique_ptr<QThread> scan;
	std::atomic_bool cancel{false};
	Input *srtCamera = nullptr; // an SRT input called at the bridge (Add Input > SRT PTZ Camera)
	~Run()
	{
		cancel = true;
		if (scan)
			scan->wait();
	}
};

QByteArray receive(QUdpSocket &s)
{
	QByteArray data(2048, Qt::Uninitialized);
	data.resize(qMax<qint64>(0, s.hasPendingDatagrams() ? s.readDatagram(data.data(), data.size()) : 0));
	return data;
}

} // namespace

void SelfTest::addPtzBridgeChecks()
{
	auto r = std::make_shared<std::unique_ptr<Run>>();
	add(100, [this, r] {
		*r = std::make_unique<Run>();
		Run &t = **r;
		check("PTZ bridge: pretend camera ready", t.camera.ready, "127.0.0.51");
		t.scan.reset(QThread::create([&t] {
			const quint32 base = CameraAddress.toIPv4Address();
			*t.found = PtzBridgeScan::run({{QHostAddress(QHostAddress::LocalHost), base - 3, base + 3, 0}}, {}, t.cancel);
		}));
		t.scan->start();
	});
	add(4000, [this, r] {
		Run &t = **r;
		check("PTZ bridge: the search finds the camera", t.scan->isFinished() && t.found->size() == 1 && t.found->first().visca &&
									  t.found->first().address == CameraAddress.toString(),
		      QStringLiteral("%1 found").arg(t.found->size()));
		t.bridge = std::make_unique<PtzBridge>(nullptr, QStringLiteral("127.0.0.1"));
		t.bridge->merge(*t.found);
		PtzBridge::Camera c = t.bridge->cameras().value(0);
		QString error;
		c.srtPassword = QStringLiteral("short");
		check("PTZ bridge: a short SRT password is refused", !t.bridge->update(1, c, &error) && !error.isEmpty(), error);
		check("PTZ bridge: the usual ports to start with", c.srtPort == 4578 && c.videoPort == 30080 && c.webRtcPort == 8000, {});
		c.srtPort = 4579;
		c.videoPort = VideoPort;
		c.webRtcPort = 8600;
		c.srtPassword = QStringLiteral("a password&1");
		c.number = 2;
		t.bridge->update(1, c, &error);
	});
	add(800, [r] {
		Run &t = **r;
		const QHostAddress here(QHostAddress::LocalHost);
		t.visca.bind(here, 0);
		t.srt.bind(here, 0);
		t.visca.writeDatagram(PanLeft, here, 10201);
		t.srt.writeDatagram("hello", here, 10270);
		t.tcp.connectToHost(here, 10203);
		t.tcp.write(PanLeft);
		t.video.connectToHost(here, VideoPort);
		t.video.write("POST /index/api/webrtc?app=live HTTP/1.1\r\nHost: x\r\nOrigin: http://127.0.0.1:10280\r\n"
			      "Content-Length: 5\r\n\r\nOFFER");
	});
	add(800, [this, r] {
		Run &t = **r;
		check("PTZ bridge: VISCA over UDP goes and comes back", t.camera.command == PanLeft && receive(t.visca) == Version,
		      QString::fromLatin1(t.camera.command.toHex(' ')));
		check("PTZ bridge: VISCA over TCP", t.tcp.readAll() == Version, t.tcp.errorString());
		check("PTZ bridge: SRT on the camera's port", receive(t.srt) == "srt:hello", {});
		const QByteArray answer = t.video.readAll();
		const QByteArray body = answer.mid(answer.indexOf("\r\n\r\n") + 4);
		check("PTZ bridge: the web page's WebRTC answer points to the bridge",
		      body.contains("127.0.0.1 10290 typ") && body.contains("m=video 10290 ") && !body.contains("127.0.0.51") &&
			      answer.contains("Content-Length: " + QByteArray::number(body.size()) + "\r\n") &&
			      answer.contains("Connection: close"),
		      QString::fromLatin1(body));
		QString link;
		for (const PtzBridge::Line &l : t.bridge->lines(t.bridge->cameras().value(0)))
			if (l.address.startsWith(QLatin1String("srt://")))
				link = l.address;
		check("PTZ bridge: SRT link with the password",
		      link == QLatin1String("srt://127.0.0.1:10270?mode=caller&passphrase=a%20password%261"), link);

		PtzBridge b(nullptr, QStringLiteral("127.0.0.1"));
		b.merge({{"192.168.0.10", "aa", {}, true}, {"192.168.0.9", "bb", {}, true}, {"192.168.0.8", "cc", {}, false}});
		const bool first = b.cameras().size() == 2 && b.others().size() == 1 && b.cameras()[0].mac == QLatin1String("bb");
		b.merge({{"10.0.0.5", "aa", {}, true}, {"10.0.0.6", "bb", {}, true}});
		check("PTZ bridge: numbers follow the MAC; a camera without VISCA is only suggested",
		      first && b.cameras().size() == 2 && b.cameras()[0].address == QLatin1String("10.0.0.6") &&
			      b.cameras()[1].address == QLatin1String("10.0.0.5"),
		      {});
		const auto arp = PtzBridgeScan::parseArp(QStringLiteral("192.168.1.5 0x1 0x2 AA:bb:cc:00:11:22 * eth0\r\n"
									"  192.168.1.6   00-11-22-33-44-55   dynamic\r\n"));
		check("PTZ bridge: ARP table and ZeroTier's name on both systems",
		      arp.value("192.168.1.5") == QLatin1String("aa:bb:cc:00:11:22") &&
			      arp.value("192.168.1.6") == QLatin1String("00:11:22:33:44:55") &&
			      PtzBridgeScan::isZeroTier(QStringLiteral("ztabcdefgh")) &&
			      PtzBridgeScan::isZeroTier(QStringLiteral("ZeroTier One [abc]")) &&
			      !PtzBridgeScan::isZeroTier(QStringLiteral("Ethernet")),
		      {});
		check("PTZ bridge: a camera's ports by service, and the camera of a port",
		      PtzBridgeRelay::portOf(2, "srt") == 10270 && PtzBridgeRelay::portOf(7, "visca-tcp") == 10703 &&
			      PtzBridgeRelay::cameraOfPort(10270, "srt") == 2 && PtzBridgeRelay::cameraOfPort(19954, "rtsp") == 99 &&
			      !PtzBridgeRelay::cameraOfPort(10271, "srt") && !PtzBridgeRelay::cameraOfPort(4578, "srt") &&
			      !PtzBridgeRelay::cameraOfPort(10070, "srt"),
		      {});
		// The camera's picture by SRT through the bridge: the PTZ control finds the bridge's VISCA ports by itself.
		SrtSettings srt;
		srt.host = QStringLiteral("127.0.0.1");
		srt.port = PtzBridgeRelay::portOf(2, "srt");
		srt.latencyMs = 800;
		t.srtCamera = engine->addSrtInput(srt, QStringLiteral("selftest PTZ by SRT"));
		if (t.srtCamera)
			engine->ptz()->autoConnect(t.srtCamera);
	});
	add(4000, [this, r] {
		Run &t = **r;
		const Ptz::Settings s = t.srtCamera ? engine->ptz()->settings(t.srtCamera) : Ptz::Settings{};
		check("PTZ bridge: an SRT input at the bridge sets its PTZ by itself (VISCA on the bridge's port)",
		      t.srtCamera && s.protocol == Ptz::Protocol::ViscaSony && s.host == QLatin1String("127.0.0.1") && s.port == 10202,
		      QStringLiteral("%1 %2:%3").arg(Ptz::protocolName(s.protocol), s.host).arg(s.port));
		if (t.srtCamera)
			engine->removeInput(t.srtCamera);
		r->reset();
	});
}
