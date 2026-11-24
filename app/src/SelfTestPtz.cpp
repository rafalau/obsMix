// --selftest: PTZ (docs/26). A pretend camera answers VISCA over IP (Sony) on this machine; a
// Colour input is its picture. Checks: it connects, moves and stops, a virtual input keeps the
// position and a picture, Preview sends the camera there, a camera on air is never moved by
// Preview, and everything is in the project.

#include "SelfTest.hpp"

#include "MonitorPtz.hpp"
#include "ObsDisplay.hpp"

#include "Engine.hpp"
#include "PtzManager.hpp"
#include "PtzPicture.hpp"
#include "PtzPositions.hpp"

#include <QColor>
#include <QCoreApplication>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QHostAddress>
#include <QImage>
#include <QListWidget>
#include <QTimer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUdpSocket>

#include <cstdlib>
#include <memory>

namespace {

// A VISCA over IP camera on 127.0.0.1: answers inquiries from its "position", obeys absolute
// moves and records every command.
class FakeCamera : public QObject {
public:
	int pan = 0x0100, tilt = 0x0020, zoom = 0x0200;
	QList<QByteArray> commands; // VISCA messages received (no inquiries)

	FakeCamera()
	{
		socket.bind(QHostAddress::LocalHost, 0);
		connect(&socket, &QUdpSocket::readyRead, this, [this] { read(); });
	}
	int port() const { return socket.localPort(); }
	bool sawPrefix(const QByteArray &prefix) const
	{
		for (const QByteArray &c : commands)
			if (c.startsWith(prefix))
				return true;
		return false;
	}

private:
	void read()
	{
		while (socket.hasPendingDatagrams()) {
			QByteArray data(int(socket.pendingDatagramSize()), Qt::Uninitialized);
			QHostAddress from;
			quint16 fromPort = 0;
			socket.readDatagram(data.data(), data.size(), &from, &fromPort);
			if (data.size() < 9)
				continue;
			const int type = (uchar(data[0]) << 8) | uchar(data[1]);
			const QByteArray seq = data.mid(4, 4);
			const QByteArray m = data.mid(8);
			auto reply = [&](const QByteArray &payload) {
				QByteArray out;
				out.append(char(0x01));
				out.append(char(0x11));
				out.append(char(0x00));
				out.append(char(payload.size()));
				out.append(seq);
				out.append(payload);
				socket.writeDatagram(out, from, fromPort);
			};
			if (type == 0x0110) {
				const QByteArray q = m.left(4);
				QByteArray r("\x90\x50", 2);
				auto digits = [&r](int v, int n) {
					for (int i = n - 1; i >= 0; i--)
						r.append(char((v >> (4 * i)) & 0x0F));
				};
				if (q == QByteArray("\x81\x09\x06\x12", 4)) {
					digits(pan, 4);
					digits(tilt, 4);
				} else if (q == QByteArray("\x81\x09\x04\x47", 4)) {
					digits(zoom, 4);
				} else if (q == QByteArray("\x81\x09\x04\x38", 4)) {
					r.append(char(0x02)); // auto focus
				} else {
					r.append(char(0x00));
				}
				r.append(char(0xFF));
				reply(r);
			} else if (type == 0x0100) {
				commands << m;
				reply(QByteArray("\x90\x41\xFF", 3));
				// Absolute moves: the camera is there.
				if (m.size() >= 15 && m.startsWith(QByteArray("\x81\x01\x06\x02", 4))) {
					pan = tilt = 0;
					for (int i = 0; i < 4; i++) {
						pan = (pan << 4) | (uchar(m[6 + i]) & 0x0F);
						tilt = (tilt << 4) | (uchar(m[10 + i]) & 0x0F);
					}
				}
				if (m.size() >= 9 && m.startsWith(QByteArray("\x81\x01\x04\x47", 4))) {
					zoom = 0;
					for (int i = 0; i < 4; i++)
						zoom = (zoom << 4) | (uchar(m[4 + i]) & 0x0F);
				}
				reply(QByteArray("\x90\x51\xFF", 3));
			}
		}
	}

	QUdpSocket socket;
};

struct PtzTest {
	FakeCamera *fake = nullptr;
	Input *camera = nullptr, *old = nullptr;
	QString first, second; // saved positions (ids)
	Input *plain = nullptr; // an input with no PTZ (the monitor mouse does nothing on it)
	int before = 0, beforePlain = 0, afterPlain = 0; // commands received at each step
	bool pictureCodec = false;
};

} // namespace

void SelfTest::addPtzChecks()
{
	auto t = std::make_shared<PtzTest>();
	PtzManager *ptz = engine->ptz();
	add(0, [this, t, ptz] {
		t->fake = new FakeCamera;
		t->fake->setParent(this);
		t->camera = engine->addColourInput(QColor(40, 90, 160), QStringLiteral("selftest ptz camera"));
		Ptz::Settings s;
		s.protocol = Ptz::Protocol::ViscaSony;
		s.host = QStringLiteral("127.0.0.1");
		s.port = t->fake->port();
		ptz->setSettings(t->camera, s);
	});
	add(1000, [this, t, ptz] {
		Ptz::Camera *cam = ptz->camera(t->camera);
		check(QStringLiteral("PTZ: conecta (VISCA over IP)"), cam && cam->state() == Ptz::Camera::State::Connected,
		      cam ? cam->stateText() : QStringLiteral("no camera"));
		if (cam) {
			cam->move(1.0, 0.0);
			QTimer::singleShot(200, this, [cam] { cam->move(0, 0); });
		}
	});
	add(800, [this, t] {
		// Right at full pan speed (18 .. 02 03), then stop (.. .. 03 03, sent twice: UDP may lose one).
		bool right = false;
		int stops = 0;
		for (const QByteArray &c : t->fake->commands) {
			if (c.size() != 9 || !c.startsWith(QByteArray("\x81\x01\x06\x01", 4)))
				continue;
			if (uchar(c[6]) == 0x03 && uchar(c[7]) == 0x03)
				stops++;
			if (uchar(c[4]) == 0x18 && uchar(c[6]) == 0x02 && uchar(c[7]) == 0x03)
				right = true;
		}
		check(QStringLiteral("PTZ: move e para"), right && stops >= 2,
		      QStringLiteral("%1 command(s), %2 stop(s)").arg(t->fake->commands.size()).arg(stops));
		// The mouse on a monitor (MonitorPtz): a drag to the right moves it right and letting go
		// stops it; the wheel zooms in and stops by itself. On an input without PTZ: nothing.
		t->before = int(t->fake->commands.size());
		auto *display = new ObsDisplay(ObsDisplay::Mode::Source);
		display->resize(640, 360);
		auto *mouse = new MonitorPtz(engine, display, [t] { return t->camera; });
		Q_UNUSED(mouse);
		auto send = [display](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
			QMouseEvent e(type, at, display->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons,
				      Qt::NoModifier);
			QCoreApplication::sendEvent(display, &e);
		};
		send(QEvent::MouseButtonPress, QPointF(320, 180), Qt::LeftButton);
		send(QEvent::MouseMove, QPointF(400, 180), Qt::LeftButton);
		send(QEvent::MouseMove, QPointF(480, 180), Qt::LeftButton);
		QTimer::singleShot(250, this, [send] { send(QEvent::MouseButtonRelease, QPointF(480, 180), Qt::NoButton); });
		QTimer::singleShot(350, this, [display] {
			QWheelEvent w(QPointF(320, 180), display->mapToGlobal(QPointF(320, 180)), QPoint(), QPoint(0, 120), Qt::NoButton,
				      Qt::NoModifier, Qt::NoScrollPhase, false);
			QCoreApplication::sendEvent(display, &w);
		});
		QTimer::singleShot(2500, this, [display] { display->deleteLater(); });
		// The same on a monitor showing an input with no PTZ camera.
		t->plain = engine->addColourInput(QColor(20, 20, 20), QStringLiteral("selftest no ptz"));
		auto *other = new ObsDisplay(ObsDisplay::Mode::Source);
		other->resize(640, 360);
		new MonitorPtz(engine, other, [t] { return t->plain; });
		auto sendOther = [other](QEvent::Type type, QPointF at, Qt::MouseButtons buttons) {
			QMouseEvent e(type, at, other->mapToGlobal(at), type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton, buttons,
				      Qt::NoModifier);
			QCoreApplication::sendEvent(other, &e);
		};
		QTimer::singleShot(1500, this, [this, t, sendOther, other] {
			t->beforePlain = int(t->fake->commands.size());
			sendOther(QEvent::MouseButtonPress, QPointF(320, 180), Qt::LeftButton);
			sendOther(QEvent::MouseMove, QPointF(480, 180), Qt::LeftButton);
			sendOther(QEvent::MouseButtonRelease, QPointF(480, 180), Qt::NoButton);
			QWheelEvent w(QPointF(320, 180), other->mapToGlobal(QPointF(320, 180)), QPoint(), QPoint(0, 120), Qt::NoButton,
				      Qt::NoModifier, Qt::NoScrollPhase, false);
			QCoreApplication::sendEvent(other, &w);
			QTimer::singleShot(800, this, [t, other] {
				t->afterPlain = int(t->fake->commands.size());
				other->deleteLater();
			});
		});
	});
	add(2800, [this, t] {
		bool right = false, stopped = false, zoomIn = false, zoomStop = false;
		QStringList seen;
		for (int i = t->before; i < t->fake->commands.size(); i++)
			seen << QString::fromLatin1(t->fake->commands[i].toHex(' '));
		for (int i = t->before; i < t->beforePlain && i < t->fake->commands.size(); i++) {
			const QByteArray &c = t->fake->commands[i];
			if (c.size() == 9 && c.startsWith(QByteArray::fromHex("81010601"))) {
				if (uchar(c[4]) > 0 && uchar(c[6]) == 0x02 && uchar(c[7]) == 0x03)
					right = true;
				if (uchar(c[6]) == 0x03 && uchar(c[7]) == 0x03 && right)
					stopped = true;
			}
			if (c.size() == 6 && c.startsWith(QByteArray::fromHex("81010407"))) {
				if ((uchar(c[4]) & 0xF0) == 0x20)
					zoomIn = true;
				if (uchar(c[4]) == 0x00 && zoomIn)
					zoomStop = true;
			}
		}
		check(QStringLiteral("PTZ: mouse no monitor move (arrastar) e da zoom (rolagem); entrada sem PTZ nao faz nada"),
		      right && stopped && zoomIn && zoomStop && t->afterPlain == t->beforePlain,
		      QStringLiteral("right %1, stop %2, zoom in %3, zoom stop %4; commands from the plain input %5")
			      .arg(right)
			      .arg(stopped)
			      .arg(zoomIn)
			      .arg(zoomStop)
			      .arg(t->afterPlain - t->beforePlain) +
			      QStringLiteral("; seen: ") + seen.join(QStringLiteral(" | ")));
		if (t->plain)
			engine->removeInput(t->plain);
		t->plain = nullptr;
		// Picture settings (PtzPicture.cpp): standard VISCA bytes both ways, and a command reaches the camera.
		{
			const auto &all = PtzPicture::settings();
			auto find = [&all](const QString &name) -> const PtzPicture::Setting * {
				for (const PtzPicture::Setting &s : all)
					if (s.name == name)
						return &s;
				return nullptr;
			};
			const PtzPicture::Setting *iris = find(QObject::tr("Iris")), *mode = find(QObject::tr("Exposure mode")),
						  *nr = find(QObject::tr("Noise reduction")), *backlight = find(QObject::tr("Backlight")),
						  *focus = find(QObject::tr("Focus position")), *af = find(QObject::tr("One push: focus now"));
			bool ok = iris && mode && nr && backlight && focus && af;
			if (ok) {
				ok = PtzPicture::commandFor(*iris, 0x11) == QByteArray::fromHex("8101044b00000101ff") &&
				     PtzPicture::commandFor(*mode, 1) == QByteArray::fromHex("81010439" "03ff") &&
				     PtzPicture::commandFor(*nr, 3) == QByteArray::fromHex("8101045303ff") &&
				     PtzPicture::commandFor(*backlight, 1) == QByteArray::fromHex("8101043302ff") &&
				     PtzPicture::inquiryFor(*iris) == QByteArray::fromHex("8109044bff") &&
				     PtzPicture::valueFrom(*iris, QByteArray::fromHex("905000000101ff")) == 0x11 &&
				     PtzPicture::valueFrom(*mode, QByteArray::fromHex("90500bff")) == 3 &&
				     PtzPicture::valueFrom(*backlight, QByteArray::fromHex("905003ff")) == 0 &&
				     PtzPicture::valueFrom(*nr, QByteArray::fromHex("906002ff")) == -1 && // an error: not known
				     PtzPicture::commandFor(*focus, 0x1A2B) == QByteArray::fromHex("81010448010a020bff") &&
				     PtzPicture::valueFrom(*focus, QByteArray::fromHex("9050010a020bff")) == 0x1A2B &&
				     PtzPicture::commandFor(*af, 0) == QByteArray::fromHex("8101041801ff");
			}
			if (Ptz::Camera *cam = engine->ptz()->camera(t->camera); cam && mode)
				cam->command(PtzPicture::commandFor(*mode, 1));
			t->pictureCodec = ok;
		}
		t->fake->pan = 0x0123;
		t->fake->tilt = 0x0045;
		t->fake->zoom = 0x0400;
		engine->ptz()->savePosition(t->camera, [t](const QString &id, const QString &) { t->first = id; });
	});
	add(1500, [this, t, ptz] {
		check(QStringLiteral("PTZ: ajustes de imagem (VISCA) montados e lidos certo, e chegam a camera"),
		      t->pictureCodec && t->fake->sawPrefix(QByteArray::fromHex("8101043903")),
		      QStringLiteral("bytes %1, exposure Manual received %2").arg(t->pictureCodec).arg(t->fake->sawPrefix(QByteArray::fromHex("8101043903"))));
		const auto list = ptz->positions(t->camera);
		const bool ok = list.size() == 1 && list[0].id == t->first && list[0].position.pan == 0x0123 &&
				list[0].position.zoom == 0x0400 && list[0].picture.size() > 500;
		check(QStringLiteral("PTZ: posicao salva na lista da camera (posicao e imagem)"), ok,
		      QStringLiteral("%1 position(s), picture %2 bytes").arg(list.size()).arg(list.isEmpty() ? 0 : list[0].picture.size()));
		// Elsewhere, a second position.
		t->fake->pan = 0x0300;
		t->fake->zoom = 0x0100;
		ptz->savePosition(t->camera, [t](const QString &id, const QString &) { t->second = id; });
	});
	add(1500, [this, t] {
		t->fake->commands.clear();
		// Through the cards, as the operator does: a click on the first one (the cards are redrawn
		// right after it; that once crashed inside the click).
		auto *view = new PtzPositionsView(engine, t->camera->id, false);
		view->setAttribute(Qt::WA_DontShowOnScreen);
		view->show();
		auto *list = view->findChild<QListWidget *>();
		if (list && list->count() >= 2) {
			emit list->itemClicked(list->item(0));
			QCoreApplication::processEvents();
			emit list->itemClicked(list->item(0));
		}
		QTimer::singleShot(300, view, [view] { view->deleteLater(); });
	});
	add(600, [this, t, ptz] {
		check(QStringLiteral("PTZ: clicar na posicao leva a camera ate ela"),
		      !t->second.isEmpty() && t->fake->pan == 0x0123 && t->fake->tilt == 0x0045 && t->fake->zoom == 0x0400,
		      QStringLiteral("camera at pan %1 zoom %2").arg(t->fake->pan, 0, 16).arg(t->fake->zoom, 0, 16));
		// On air, not allowed: it must not move.
		engine->cutDirect(t->camera);
		ptz->setMoveOnAir(t->camera, false);
	});
	add(400, [this, t, ptz] {
		t->fake->commands.clear();
		QString why;
		const bool moved = ptz->goToPosition(t->camera, t->second, &why);
		t->before = moved ? 1 : 0;
	});
	add(600, [this, t, ptz] {
		check(QStringLiteral("PTZ: no ar (sem permissao) a camera nao se mexe"),
		      t->before == 0 && !t->fake->sawPrefix(QByteArray("", 4)) && t->fake->pan == 0x0123,
		      QStringLiteral("camera at pan %1").arg(t->fake->pan, 0, 16));
		ptz->setMoveOnAir(t->camera, true);
		ptz->goToPosition(t->camera, t->second);
	});
	add(600, [this, t, ptz] {
		check(QStringLiteral("PTZ: no ar com 'mover mesmo no ar' marcado a camera vai"), t->fake->pan == 0x0300,
		      QStringLiteral("camera at pan %1").arg(t->fake->pan, 0, 16));
		// Saved with the project: the camera's connection and its positions (with pictures, the switch).
		const QJsonObject project = engine->projectJson();
		int cameras = 0, positions = 0;
		bool onAir = false;
		for (const QJsonValue &v : project["inputs"].toArray()) {
			const QJsonObject settings = v.toObject()["settings"].toObject();
			if (settings["obsmix_ptz"].toObject()["port"].toInt() != t->fake->port())
				continue;
			cameras++;
			const QJsonObject saved = settings["obsmix_ptz_positions"].toObject();
			onAir = saved["moveOnAir"].toBool();
			for (const QJsonValue &p : saved["list"].toArray())
				if (!p.toObject()["picture"].toString().isEmpty() && p.toObject().contains("position"))
					positions++;
		}
		check(QStringLiteral("PTZ: posicoes salvas no projeto"), cameras == 1 && positions == 2 && onAir,
		      QStringLiteral("%1 camera(s), %2 position(s), move on air %3").arg(cameras).arg(positions).arg(onAir));
		// An older project: a position as an input becomes one of the camera's positions.
		const auto list = ptz->positions(t->camera);
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "ptz_camera", t->camera->key.toUtf8().constData());
		OBSDataAutoRelease pos = obs_data_create_from_json(R"({"pan":1234,"tilt":5,"zoom":99,"panDigits":4,"tiltDigits":4})");
		obs_data_set_obj(settings, "ptz_position", pos);
		if (!list.isEmpty())
			obs_data_set_string(settings, "ptz_snapshot", list[0].picture.toBase64().constData());
		t->old = engine->addInput(InputType::Ptz, t->camera->name + QStringLiteral(" - Old shot"), settings);
		emit engine->inputsChanged();
	});
	add(800, [this, t, ptz] {
		const auto list = ptz->positions(t->camera);
		bool found = false;
		for (const auto &p : list)
			found = found || (p.name == QLatin1String("Old shot") && p.position.pan == 1234 && !p.picture.isEmpty());
		bool gone = true;
		for (const auto &in : engine->inputs())
			gone = gone && in->type != InputType::Ptz;
		check(QStringLiteral("PTZ: projeto antigo - entrada de posicao vira posicao da camera"), found && gone,
		      QStringLiteral("%1 position(s), converted %2, input removed %3").arg(list.size()).arg(found).arg(gone));
		// The saved picture is the camera's (the selftest camera is a blue colour).
		const QImage picture = list.isEmpty() ? QImage() : QImage::fromData(list[0].picture, "JPG");
		const QColor c = picture.isNull() ? QColor() : picture.pixelColor(picture.width() / 2, picture.height() / 2);
		check(QStringLiteral("PTZ: a imagem da posicao e a da camera"),
		      c.isValid() && std::abs(c.red() - 40) < 25 && std::abs(c.green() - 90) < 25 && std::abs(c.blue() - 160) < 25,
		      c.isValid() ? QStringLiteral("colour %1").arg(c.name()) : QStringLiteral("no picture"));
		if (t->camera)
			engine->removeInput(t->camera);
		delete t->fake;
		t->fake = nullptr;
	});
}
