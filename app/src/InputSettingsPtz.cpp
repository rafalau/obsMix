// Input Settings > PTZ (docs/26): connect a PTZ camera to the input, drive it (big buttons, or drag
// the picture like a joystick and turn the wheel to zoom), and save positions (the camera's list).
//
// Layout (fits the default window):
//   [ connection: protocol, address, port, status, reconnect                                  ]
//   [ the camera's picture (drag / wheel)       ] [ pan / tilt pad (big), zoom, focus          ]
//   [ speeds, tally                             ] [                                           ]
//   [ saved positions: one row of cards (a click goes there), + Save Position                   ]
#include "InputSettingsDialog.hpp"

#include "Engine.hpp"
#include "Icons.hpp"
#include "InputSettingsWidgets.hpp"
#include "PtzManager.hpp"
#include "PtzPositions.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QTabWidget>
#include <QTimer>
#include <QVBoxLayout>
#include <QApplication>
#include <QImage>

#include <thread>

using namespace SettingsWidgets;

namespace {

constexpr int PadButton = 64; // pan / tilt buttons (square)

const char *PageStyle = R"(
QPushButton#ptzPad { min-width: 64px; max-width: 64px; min-height: 64px; max-height: 64px; padding: 0;
	border-radius: 10px; background: #2A323B; }
QPushButton#ptzPad:pressed { background: #3B8EF0; border-color: #3B8EF0; }
QPushButton#ptzHome { min-width: 64px; max-width: 64px; min-height: 64px; max-height: 64px; padding: 0;
	border-radius: 32px; background: #232A31; }
QPushButton#ptzHome:pressed { background: #3B8EF0; }
QPushButton#ptzWide { min-height: 44px; padding: 0 10px; font-size: 13px; font-weight: 600; }
QPushButton#ptzWide:pressed { background: #3B8EF0; border-color: #3B8EF0; }
QPushButton#ptzSmall { min-width: 0; padding: 4px 10px; }
QPushButton#ptzSave { background: #2E8B47; color: #FFFFFF; border: none; border-radius: 8px; font-weight: 600;
	font-size: 14px; }
QPushButton#ptzSave:hover { background: #36A153; }
QPushButton#ptzSave:pressed { background: #26733B; }
QPushButton#ptzSave:disabled { background: #2A323B; color: #5C6670; }
QFrame#ptzCard { background: #232A31; border: 1px solid #333C46; border-radius: 8px; }
QFrame#ptzCard[current="true"] { border: 2px solid #3B8EF0; }
QFrame#ptzPanel { background: #1B2127; border: 1px solid #2C343C; border-radius: 10px; }
QLabel#ptzTitle { color: #8A949E; font-weight: 600; text-transform: uppercase; }
QLabel#ptzHint { color: #8A949E; }
)";

QLabel *sectionTitle(const QString &text, QWidget *parent)
{
	auto *label = new QLabel(text.toUpper(), parent);
	label->setObjectName("ptzTitle");
	return label;
}

QLabel *hint(const QString &text, QWidget *parent)
{
	auto *label = new QLabel(text, parent);
	label->setObjectName("ptzHint");
	label->setWordWrap(true);
	return label;
}

// The arrow glyph turned to one of 8 directions (0 = up, then clockwise in 45° steps); -1 = Home.
QIcon arrowIcon(int eighths)
{
	QPixmap pm(64, 64);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	if (eighths < 0) {
		p.setPen(QPen(Qt::white, 3));
		p.setBrush(Qt::NoBrush);
		p.drawEllipse(QPointF(32, 32), 13, 13);
		p.setPen(Qt::NoPen);
		p.setBrush(Qt::white);
		p.drawEllipse(QPointF(32, 32), 5, 5);
	} else {
		p.translate(32, 32);
		p.rotate(45.0 * eighths);
		p.translate(-32, -32);
		Icons::paint(p, Icons::Glyph::ArrowUp, QRectF(10, 10, 44, 44));
	}
	return QIcon(pm);
}

// A button that acts while held down (moves the camera) and stops when let go.
QPushButton *holdButton(const QString &objectName, QWidget *parent, std::function<void()> press,
			std::function<void()> release)
{
	auto *b = new QPushButton(parent);
	b->setObjectName(objectName);
	b->setFocusPolicy(Qt::NoFocus);
	QObject::connect(b, &QPushButton::pressed, b, std::move(press));
	QObject::connect(b, &QPushButton::released, b, std::move(release));
	return b;
}

QSlider *speedSlider(double value, QWidget *parent)
{
	auto *s = new QSlider(Qt::Horizontal, parent);
	s->setRange(1, 100);
	s->setValue(int(std::lround(value * 100)));
	return s;
}

// Holds the picture at exactly its aspect: as tall as its width asks, so what is under it follows
// right below (no empty band inside the picture's box).
QFrame *panel(QWidget *parent)
{
	auto *f = new QFrame(parent);
	f->setObjectName("ptzPanel");
	return f;
}

} // namespace

QWidget *InputSettingsDialog::ptzPage()
{
	PtzManager *ptz = engine->ptz();

	auto *page = new QWidget;
	page->setObjectName("form");
	page->setStyleSheet(QString::fromLatin1(PageStyle));
	auto *outer = new QVBoxLayout(page);
	outer->setContentsMargins(16, 12, 16, 12);
	outer->setSpacing(10);

	// The camera input, looked up each time: it can be removed while the window is open.
	const int selfId = input->id;
	auto cameraInput = [this, selfId]() -> Input * { return engine->findInput(selfId); };
	auto camera = [ptz, cameraInput]() -> Ptz::Camera * {
		Input *cam = cameraInput();
		return cam ? ptz->camera(cam) : nullptr;
	};
	auto current = [ptz, cameraInput] { return ptz->settings(cameraInput()); };
	auto handMove = [ptz, cameraInput] {
		if (Input *cam = cameraInput())
			ptz->movedByHand(cam);
	};

	// --- Connection (one row) --------------------------------------------------------------------
	auto *connection = new QHBoxLayout;
	connection->setSpacing(8);
	outer->addLayout(connection);

	auto *protocol = new QComboBox(page);
	for (Ptz::Protocol p : {Ptz::Protocol::None, Ptz::Protocol::ViscaSony, Ptz::Protocol::ViscaUdp,
				Ptz::Protocol::ViscaTcp, Ptz::Protocol::Ndi}) {
		if (p == Ptz::Protocol::Ndi && input->type != InputType::NDI)
			continue;
		protocol->addItem(Ptz::protocolName(p), int(p));
	}
	auto *host = new QLineEdit(page);
	host->setPlaceholderText(tr("Camera IP"));
	host->setFixedWidth(150);
	auto *port = new QSpinBox(page);
	port->setRange(1, 65535);
	port->setButtonSymbols(QAbstractSpinBox::NoButtons);
	port->setFixedWidth(68);
	auto *status = new QLabel(page);
	status->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred); // a long state never widens the window
	status->setMinimumWidth(120);
	auto *reconnect = new QPushButton(tr("Reconnect"), page);
	reconnect->setObjectName("ptzSmall");

	connection->addWidget(protocol);
	connection->addWidget(host);
	connection->addWidget(new QLabel(tr("Port"), page));
	connection->addWidget(port);
	connection->addSpacing(8);
	connection->addWidget(status, 1);
	connection->addWidget(reconnect);

	// Fields from the saved settings. A camera never set up starts on VISCA over IP with the NDI
	// sender's address (an NDI PTZ camera is usually also a VISCA one), tried at once.
	Ptz::Settings initial = current();
	bool suggested = false;
	if (initial.protocol == Ptz::Protocol::None && initial.host.isEmpty()) {
		initial.host = ptz->suggestedHost(input);
		if (!initial.host.isEmpty()) {
			initial.protocol = Ptz::Protocol::ViscaSony;
			suggested = true;
		}
		initial.port = Ptz::defaultPort(Ptz::Protocol::ViscaSony);
	}
	protocol->setCurrentIndex(std::max(0, protocol->findData(int(initial.protocol))));
	host->setText(initial.host);
	port->setValue(initial.port > 0 ? initial.port : Ptz::defaultPort(Ptz::Protocol::ViscaSony));

	// Saves the connection fields (connects / reconnects when they changed).
	auto apply = [this, ptz, protocol, host, port, selfId](Ptz::Settings s) {
		if (!engine->findInput(selfId))
			return;
		s.protocol = Ptz::Protocol(protocol->currentData().toInt());
		s.host = host->text().trimmed();
		s.port = port->value();
		if (s.protocol != Ptz::Protocol::None && s.protocol != Ptz::Protocol::Ndi && s.host.isEmpty())
			s.protocol = Ptz::Protocol::None; // nothing to talk to yet
		ptz->setSettings(input, s);
	};
	connect(protocol, &QComboBox::currentIndexChanged, this, [protocol, port, apply, current] {
		const int p = Ptz::defaultPort(Ptz::Protocol(protocol->currentData().toInt()));
		if (p > 0) {
			const QSignalBlocker block(port);
			port->setValue(p);
		}
		apply(current());
	});
	connect(host, &QLineEdit::editingFinished, this, [apply, current] { apply(current()); });
	connect(port, &QSpinBox::editingFinished, this, [apply, current] { apply(current()); });
	connect(reconnect, &QPushButton::clicked, this, [camera, apply, current] {
		if (Ptz::Camera *cam = camera())
			cam->reconnect();
		else
			apply(current());
	});

	// --- Below the connection: two tabs, the controls and the camera's picture settings ---------------
	auto *tabs = new QTabWidget(page);
	tabs->setObjectName("ptzTabs");
	outer->addWidget(tabs, 1);
	auto *controlTab = new QWidget(tabs);
	auto *control = new QVBoxLayout(controlTab);
	control->setContentsMargins(10, 10, 10, 10);
	control->setSpacing(10);
	tabs->addTab(controlTab, tr("PTZ Control"));
	tabs->addTab(ptzPictureTab([host] { return host->text().trimmed(); }), tr("PTZ Picture"));

	// --- Middle: picture + speeds | controls -------------------------------------------------------
	auto *middle = new QHBoxLayout;
	middle->setSpacing(14);
	control->addLayout(middle, 1);

	auto *left = new QVBoxLayout;
	left->setSpacing(8);
	middle->addLayout(left, 1);

	ObsDisplay *display = nullptr;
	Input *shown = cameraInput();
	QWidget *picture = previewOf(engine, shown ? shown : input, page, &display);
	picture->setMinimumSize(0, 0);
	left->addWidget(new PictureHolder(picture, engine, page));
	display->setCursor(Qt::OpenHandCursor);
	left->addWidget(hint(tr("Drag the picture to move the camera (further = faster) · mouse wheel = zoom"), page));

	const Ptz::Settings s0 = current();
	auto *speeds = new QGridLayout;
	speeds->setHorizontalSpacing(10);
	speeds->setVerticalSpacing(4);
	auto *panSpeed = speedSlider(s0.panSpeed, page);
	auto *zoomSpeed = speedSlider(s0.zoomSpeed, page);
	auto *focusSpeed = speedSlider(s0.focusSpeed, page);
	auto *positionSpeed = speedSlider(s0.positionSpeed, page);
	speeds->addWidget(new QLabel(tr("Pan / Tilt speed"), page), 0, 0);
	speeds->addWidget(panSpeed, 0, 1);
	speeds->addWidget(new QLabel(tr("Zoom speed"), page), 0, 2);
	speeds->addWidget(zoomSpeed, 0, 3);
	speeds->addWidget(new QLabel(tr("Focus speed"), page), 1, 0);
	speeds->addWidget(focusSpeed, 1, 1);
	speeds->addWidget(new QLabel(tr("To a position"), page), 1, 2);
	speeds->addWidget(positionSpeed, 1, 3);
	speeds->setColumnStretch(1, 1);
	speeds->setColumnStretch(3, 1);
	left->addLayout(speeds);
	auto *tally = new QCheckBox(tr("Tally light on the camera while it is on air"), page);
	tally->setChecked(s0.tally);
	left->addWidget(tally);
	left->addStretch(1);

	auto saveSpeeds = [ptz, cameraInput, panSpeed, zoomSpeed, focusSpeed, positionSpeed, tally] {
		Input *cam = cameraInput();
		if (!cam)
			return;
		Ptz::Settings s = ptz->settings(cam);
		s.panSpeed = panSpeed->value() / 100.0;
		s.zoomSpeed = zoomSpeed->value() / 100.0;
		s.focusSpeed = focusSpeed->value() / 100.0;
		s.positionSpeed = positionSpeed->value() / 100.0;
		s.tally = tally->isChecked();
		ptz->setSettings(cam, s);
	};
	for (QSlider *slider : {panSpeed, zoomSpeed, focusSpeed, positionSpeed})
		connect(slider, &QSlider::valueChanged, this, saveSpeeds);
	connect(tally, &QCheckBox::toggled, this, saveSpeeds);

	// Controls panel.
	QFrame *controls = panel(page);
	controls->setFixedWidth(3 * PadButton + 2 * 8 + 2 * 18);
	middle->addWidget(controls);
	auto *cl = new QVBoxLayout(controls);
	cl->setContentsMargins(18, 14, 18, 14);
	cl->setSpacing(8);

	cl->addWidget(sectionTitle(tr("Pan / Tilt"), controls));
	auto *pad = new QGridLayout;
	pad->setSpacing(8);
	const int dirs[3][3][2] = {{{-1, 1}, {0, 1}, {1, 1}}, {{-1, 0}, {0, 0}, {1, 0}}, {{-1, -1}, {0, -1}, {1, -1}}};
	const int turn[3][3] = {{7, 0, 1}, {6, -1, 2}, {5, 4, 3}};
	for (int r = 0; r < 3; r++)
		for (int c = 0; c < 3; c++) {
			const int dx = dirs[r][c][0], dy = dirs[r][c][1];
			QPushButton *b;
			if (dx == 0 && dy == 0) {
				b = holdButton(QStringLiteral("ptzHome"), controls, [camera, handMove] {
					if (Ptz::Camera *cam = camera()) {
						cam->home();
						handMove();
					}
				}, [] {});
			} else {
				b = holdButton(QStringLiteral("ptzPad"), controls, [camera, current, handMove, dx, dy] {
					if (Ptz::Camera *cam = camera()) {
						const double v = std::max(0.05, current().panSpeed);
						cam->move(dx * v, dy * v);
						handMove();
					}
				}, [camera] {
					if (Ptz::Camera *cam = camera())
						cam->move(0, 0);
				});
			}
			b->setIcon(arrowIcon(turn[r][c]));
			b->setIconSize(QSize(34, 34));
			pad->addWidget(b, r, c);
		}
	cl->addLayout(pad);
	cl->addSpacing(6);

	auto zoomAt = [camera, current, handMove](double dir) {
		if (Ptz::Camera *cam = camera()) {
			cam->zoom(dir * std::max(0.05, current().zoomSpeed));
			if (dir != 0)
				handMove();
		}
	};
	auto focusAt = [camera, current, handMove](double dir) {
		if (Ptz::Camera *cam = camera()) {
			cam->focus(dir * std::max(0.05, current().focusSpeed));
			if (dir != 0)
				handMove();
		}
	};
	auto wideRow = [](QPushButton *a, QPushButton *b) {
		auto *row = new QHBoxLayout;
		row->setSpacing(10);
		row->addWidget(a, 1);
		row->addWidget(b, 1);
		return row;
	};
	cl->addWidget(sectionTitle(tr("Zoom"), controls));
	auto *zoomOut = holdButton(QStringLiteral("ptzWide"), controls, [zoomAt] { zoomAt(-1); }, [zoomAt] { zoomAt(0); });
	auto *zoomIn = holdButton(QStringLiteral("ptzWide"), controls, [zoomAt] { zoomAt(1); }, [zoomAt] { zoomAt(0); });
	zoomOut->setIcon(Icons::icon(Icons::Glyph::Minus));
	zoomOut->setText(tr(" Wide"));
	zoomIn->setIcon(Icons::icon(Icons::Glyph::Plus));
	zoomIn->setText(tr(" Tele"));
	cl->addLayout(wideRow(zoomOut, zoomIn));
	cl->addSpacing(6);

	auto *focusHeader = new QHBoxLayout;
	focusHeader->addWidget(sectionTitle(tr("Focus"), controls));
	focusHeader->addStretch(1);
	auto *autoFocus = new QCheckBox(tr("Auto"), controls);
	focusHeader->addWidget(autoFocus);
	cl->addLayout(focusHeader);
	auto *nearer = holdButton(QStringLiteral("ptzWide"), controls, [focusAt] { focusAt(-1); }, [focusAt] { focusAt(0); });
	auto *far = holdButton(QStringLiteral("ptzWide"), controls, [focusAt] { focusAt(1); }, [focusAt] { focusAt(0); });
	nearer->setText(tr("Near"));
	far->setText(tr("Far"));
	cl->addLayout(wideRow(nearer, far));
	cl->addStretch(1);
	connect(autoFocus, &QCheckBox::toggled, this, [camera, far, nearer](bool on) {
		if (Ptz::Camera *cam = camera())
			cam->setAutoFocus(on);
		far->setEnabled(!on);
		nearer->setEnabled(!on);
	});

	// --- Saved positions (one row of cards; all of them in the Positions window) -----------------------
	auto *positionsHeader = new QHBoxLayout;
	positionsHeader->addWidget(sectionTitle(tr("Saved positions"), page));
	positionsHeader->addSpacing(10);
	auto *positionsNote = hint(tr("Click a position to send the camera there."), page);
	positionsNote->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	positionsHeader->addWidget(positionsNote, 1);
	auto *save = new QPushButton(tr("+  Save Position"), page);
	save->setObjectName("ptzSmall");
	positionsHeader->addWidget(save);
	control->addLayout(positionsHeader);
	auto *positions = new PtzPositionsView(engine, selfId, true, page);
	control->addWidget(positions);
	connect(positions, &PtzPositionsView::message, positionsNote, [positionsNote](const QString &text, bool error) {
		positionsNote->setStyleSheet(error ? QStringLiteral("color: #F0A040;") : QString());
		positionsNote->setText(text);
	});
	connect(save, &QPushButton::clicked, this, [ptz, cameraInput, save, positionsNote] {
		Input *cam = cameraInput();
		if (!cam)
			return;
		save->setEnabled(false);
		positionsNote->setStyleSheet(QString());
		positionsNote->setText(tr("Reading the camera's position..."));
		QPointer<QLabel> note(positionsNote);
		QPointer<QPushButton> button(save);
		ptz->savePosition(cam, [note, button](const QString &id, const QString &error) {
			if (button)
				button->setEnabled(true);
			if (note)
				note->setText(id.isEmpty() ? error : tr("Saved. Move the camera and save the next one."));
		});
	});

	// --- The picture as a joystick -----------------------------------------------------------------
	auto anchor = std::make_shared<QPointF>(-1, -1);
	connect(display, &ObsDisplay::clickedAt, this, [anchor](const QPointF &at) { *anchor = at; });
	connect(display, &ObsDisplay::draggedTo, this, [anchor, camera, handMove](const QPointF &at) {
		if (anchor->x() < 0)
			return;
		auto axis = [](double d) {
			d = std::clamp(d * 3.0, -1.0, 1.0);
			return std::abs(d) < 0.04 ? 0.0 : d; // a small dead zone
		};
		if (Ptz::Camera *cam = camera()) {
			const double pan = axis(at.x() - anchor->x()), tilt = axis(anchor->y() - at.y());
			cam->move(pan, tilt);
			if (pan != 0.0 || tilt != 0.0)
				handMove();
		}
	});
	connect(display, &ObsDisplay::released, this, [anchor, camera] {
		*anchor = QPointF(-1, -1);
		if (Ptz::Camera *cam = camera())
			cam->move(0, 0);
	});
	auto *zoomStop = new QTimer(page);
	zoomStop->setSingleShot(true);
	zoomStop->setInterval(250);
	connect(zoomStop, &QTimer::timeout, this, [zoomAt] { zoomAt(0); });
	connect(display, &ObsDisplay::wheelTurned, this, [zoomAt, zoomStop](double notches, bool) {
		if (notches == 0)
			return;
		zoomAt(notches > 0 ? 1 : -1);
		zoomStop->start(); // stops a moment after the wheel does
	});

	// --- State ---------------------------------------------------------------------------------
	auto refresh = [camera, status, reconnect, controls, save, autoFocus, far, nearer] {
		Ptz::Camera *cam = camera();
		const bool connected = cam && cam->state() == Ptz::Camera::State::Connected;
		QString colour = QStringLiteral("#8A949E");
		if (connected)
			colour = QStringLiteral("#3CC864");
		else if (cam && cam->state() == Ptz::Camera::State::NoAnswer)
			colour = QStringLiteral("#E8A33C");
		status->setStyleSheet(QStringLiteral("color: %1; font-weight: 600;").arg(colour));
		status->setText(cam ? QStringLiteral("●  ") + cam->stateText() : tr("PTZ off: choose the protocol and the camera's IP"));
		reconnect->setEnabled(cam != nullptr);
		controls->setEnabled(cam != nullptr);
		save->setEnabled(connected);
		{
			const QSignalBlocker block(autoFocus);
			autoFocus->setChecked(!cam || cam->autoFocus());
		}
		far->setEnabled(cam && !cam->autoFocus());
		nearer->setEnabled(cam && !cam->autoFocus());
	};
	connect(ptz, &PtzManager::changed, page, refresh);
	if (suggested)
		apply(current());
	refresh();
	return page;
}
