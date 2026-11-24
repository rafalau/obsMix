// --selftest: IP camera over RTSP (RtspSource, docs/28). Needs scripts/rtsp-test-server.py running;
// its address comes in OBSMIX_SELFTEST_RTSP ("127.0.0.1:8554/test"), else the checks are skipped.
// Checks: picture and sound arrive, the picture is right, Reset connects again, removing the input
// never waits on the network, and a stream that stops dead (path "/drop": the server stops sending
// but keeps the session, like a pulled cable) is noticed and connected again by itself.

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "RtspSource.hpp"

#include <QColor>
#include <QElapsedTimer>
#include <QImage>
#include <QSet>

void SelfTest::addRtspChecks()
{
	const QString address = qEnvironmentVariable("OBSMIX_SELFTEST_RTSP");
	if (address.isEmpty()) {
		add(0, [this] { report << QStringLiteral("SKIP  RTSP  (no test server: set OBSMIX_SELFTEST_RTSP=host:port/path)"); });
		return;
	}
	auto *in = new Input *(nullptr);
	auto *dropIn = new Input *(nullptr);
	auto *beforeDrop = new unsigned long long(0);
	auto camera = [address](const QString &path) {
		Engine::RtspCamera c;
		const qsizetype slash = address.indexOf(QLatin1Char('/'));
		const QString hostPort = slash < 0 ? address : address.left(slash);
		c.path = path;
		c.host = hostPort.section(QLatin1Char(':'), 0, 0);
		c.protocol = QStringLiteral("auto"); // UDP, then TCP
		c.port = hostPort.contains(QLatin1Char(':')) ? hostPort.section(QLatin1Char(':'), 1).toInt() : 554;
		return c;
	};
	auto *afterReset = new unsigned long long(0);
	add(0, [this, in, address, camera] {
		const qsizetype slash = address.indexOf(QLatin1Char('/'));
		*in = engine->addRtspInput(camera(slash < 0 ? QStringLiteral("/") : address.mid(slash)), QStringLiteral("selftest RTSP"));
	});
	add(5000, [this, in, afterReset] {
		obs_source_t *s = *in ? (*in)->source.Get() : nullptr;
		check(QStringLiteral("RTSP: imagem e som chegam"),
		      s && Rtsp::connected(s) && Rtsp::videoFrames(s) > 30 && Rtsp::audioFrames(s) > 30,
		      QStringLiteral("connected %1, %2 video frames, %3 audio frames")
			      .arg(s && Rtsp::connected(s))
			      .arg(s ? Rtsp::videoFrames(s) : 0)
			      .arg(s ? Rtsp::audioFrames(s) : 0));
		// The test bars are many colours: a picture that is black, grey or one colour is wrong.
		QSet<int> colours;
		const QImage img = *in ? render((*in)->sceneSource(), engine->baseWidth(), engine->baseHeight()) : QImage();
		for (int y = 0; !img.isNull() && y < 8; y++)
			for (int x = 0; x < 8; x++) {
				const QColor c = img.pixelColor((2 * x + 1) * img.width() / 16, (2 * y + 1) * img.height() / 16);
				colours.insert((c.red() / 64) * 16 + (c.green() / 64) * 4 + c.blue() / 64);
			}
		check(QStringLiteral("RTSP: a imagem aparece (cores das barras de teste)"), colours.size() >= 6,
		      QStringLiteral("%1 different colours in 64 samples").arg(colours.size()));
		if (*in) {
			engine->resetInput(*in);
			*afterReset = Rtsp::videoFrames(s);
		}
	});
	add(4000, [this, in, afterReset] {
		obs_source_t *s = *in ? (*in)->source.Get() : nullptr;
		const unsigned long long now = s ? Rtsp::videoFrames(s) : 0;
		check(QStringLiteral("RTSP: Reset reconecta e a imagem continua"), s && Rtsp::connected(s) && now > *afterReset + 30,
		      QStringLiteral("connected %1, %2 frames since Reset").arg(s && Rtsp::connected(s)).arg(now - *afterReset));
		QElapsedTimer t;
		t.start();
		engine->removeInput(*in);
		*in = nullptr;
		check(QStringLiteral("RTSP: remover o input nao espera a rede"), t.elapsed() < 500,
		      QStringLiteral("%1 ms").arg(t.elapsed()));
		delete in;
		delete afterReset;
	});
	add(0, [this, dropIn, camera] { *dropIn = engine->addRtspInput(camera(QStringLiteral("/drop")), QStringLiteral("selftest RTSP drop")); });
	add(2500, [dropIn, beforeDrop] { *beforeDrop = *dropIn ? Rtsp::videoFrames((*dropIn)->source.Get()) : 0; });
	// The server stops 3 s after PLAY; 5 s without a packet ends the connection; it connects again.
	add(12000, [this, dropIn, beforeDrop] {
		obs_source_t *s = *dropIn ? (*dropIn)->source.Get() : nullptr;
		const unsigned long long now = s ? Rtsp::videoFrames(s) : 0;
		check(QStringLiteral("RTSP: a camera cai (sem fechar) e volta sozinha"),
		      s && *beforeDrop > 10 && Rtsp::connected(s) && now > *beforeDrop + 60,
		      QStringLiteral("%1 frames before the drop, %2 after; connected %3")
			      .arg(*beforeDrop)
			      .arg(now - *beforeDrop)
			      .arg(s && Rtsp::connected(s)));
		engine->removeInput(*dropIn);
		delete dropIn;
		delete beforeDrop;
	});
}
