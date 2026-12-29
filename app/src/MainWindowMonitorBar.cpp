// Under the Preview and the Program: what fits the input shown (docs/26).
//   media (video, List, Photos...)  -> time line + transport (built in MainWindow::buildMonitor)
//   a PTZ camera -> its state, analogue zoom, Save Position, Manage (the positions window)
//   anything else (a camera, a title, a colour...) -> nothing: there is nothing to play
// The three pages have the same height, so the monitor's picture never changes size.
#include "MainWindow.hpp"

#include "Engine.hpp"
#include "InputSettingsDialog.hpp"
#include "Ptz.hpp"
#include "PtzManager.hpp"
#include "PtzPositions.hpp"
#include "Toast.hpp"

#include <QDesktopServices>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

namespace {
enum Page { MediaPage = 0, PtzPage = 1, NothingPage = 2 };

// An analogue zoom: press, hold and pull sideways - left Wide, right Tele; a little is slow, far is
// fast; let go and it springs back to the middle and the zoom stops (like the joystick of NDI Studio
// Monitor). `drive(speed)`: -1 (wide, full) .. +1 (tele, full), 0 = stop; called only when it changes.
class ZoomStick : public QWidget {
public:
	ZoomStick(std::function<bool(double)> drive, QWidget *parent) : QWidget(parent), drive(std::move(drive))
	{
		// Narrower when the bar is short of room (Save Position, Manage Positions and Web Controller beside it).
		setFixedHeight(30);
		setMinimumWidth(110);
		setMaximumWidth(190);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
		setCursor(Qt::OpenHandCursor);
	}

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const QRectF track = QRectF(rect()).adjusted(1, 4, -1, -4);
		p.setPen(QPen(QColor(isEnabled() ? "#6A7285" : "#3A4048"), 1));
		p.setBrush(QColor("#1F2228"));
		p.drawRoundedRect(track, track.height() / 2, track.height() / 2);
		const double mid = track.center().x(), half = track.width() / 2 - track.height() / 2;
		// How far it is pulled: a bar from the middle, brighter the faster.
		if (offset != 0.0) {
			const double x = mid + offset * half;
			QColor c("#8B6CFF");
			c.setAlphaF(0.45 + 0.55 * std::abs(offset));
			p.setPen(Qt::NoPen);
			p.setBrush(c);
			p.drawRoundedRect(QRectF(QPointF(std::min(mid, x), track.top() + 5), QPointF(std::max(mid, x), track.bottom() - 5)), 3, 3);
		}
		QFont f = font();
		f.setBold(true);
		f.setPointSizeF(8.5);
		p.setFont(f);
		p.setPen(QColor(isEnabled() ? "#C8D0D8" : "#6A7285"));
		p.drawText(track.adjusted(10, 0, 0, 0), Qt::AlignVCenter | Qt::AlignLeft, QStringLiteral("W"));
		p.drawText(track.adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("T"));
		p.setFont(font());
		if (!pressed)
			p.drawText(track, Qt::AlignCenter, tr("ZOOM"));
		// The knob.
		const double r = track.height() / 2 - 2;
		const QPointF knob(mid + offset * half, track.center().y());
		p.setPen(Qt::NoPen);
		p.setBrush(QColor(isEnabled() ? (offset != 0.0 ? "#FFFFFF" : "#D5DBE1") : "#6A7285"));
		if (pressed)
			p.drawEllipse(knob, r, r); // only while held: at rest the word ZOOM shows
	}
	void mousePressEvent(QMouseEvent *e) override
	{
		if (e->button() != Qt::LeftButton || !isEnabled())
			return;
		pressed = true;
		pressX = e->position().x();
		setCursor(Qt::ClosedHandCursor);
	}
	void mouseMoveEvent(QMouseEvent *e) override
	{
		if (!pressed)
			return;
		const double half = width() / 2.0 - 12;
		double d = std::clamp((e->position().x() - pressX) / half, -1.0, 1.0);
		if (std::abs(d) < 0.06)
			d = 0.0; // a small dead zone: a click alone does not zoom
		set(d);
	}
	void mouseReleaseEvent(QMouseEvent *) override { release(); }
	void hideEvent(QHideEvent *) override { release(); }

private:
	void release()
	{
		if (!pressed)
			return;
		pressed = false;
		setCursor(Qt::OpenHandCursor);
		set(0.0);
	}
	void set(double d)
	{
		// Speed grows faster than the pull (fine control near the middle), in 16 steps: the camera
		// is only told when the step changes.
		const double speed = std::copysign(std::pow(std::abs(d), 1.6), d);
		const int step = int(std::lround(speed * 16));
		offset = d;
		update();
		if (step == sentStep)
			return;
		if (drive(step / 16.0))
			sentStep = step;
	}

	std::function<bool(double)> drive;
	bool pressed = false;
	double pressX = 0.0;
	double offset = 0.0;
	int sentStep = 0;
};

QPushButton *ptzButton(const QString &text, QWidget *parent)
{
	auto *b = new QPushButton(text, parent);
	b->setObjectName("barButton");
	b->setFocusPolicy(Qt::NoFocus);
	b->setCursor(Qt::PointingHandCursor);
	b->setMinimumHeight(30);
	return b;
}
} // namespace

QWidget *MainWindow::buildPtzBar(bool program, Monitor &m)
{
	auto *bar = new QWidget;
	auto *l = new QHBoxLayout(bar);
	l->setContentsMargins(8, 4, 6, 4);
	l->setSpacing(6);
	m.ptzState = new QLabel(bar);
	m.ptzState->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
	m.ptzSave = ptzButton(tr("Save Position"), bar);
	m.ptzManage = ptzButton(tr("Manage Positions"), bar);
	m.ptzWeb = ptzButton(tr("Web Controller"), bar);
	auto current = [this, program] { return program ? engine->program() : engine->preview(); };
	PtzManager *ptz = engine->ptz();
	// The camera it last zoomed: stopped even if the monitor changed input meanwhile.
	auto zoomed = std::make_shared<QPointer<Ptz::Camera>>();
	m.ptzZoom = new ZoomStick(
		[this, ptz, current, zoomed](double speed) {
			Input *in = current();
			Ptz::Camera *cam = in ? ptz->camera(in) : nullptr;
			if (*zoomed && *zoomed != cam)
				(*zoomed)->zoom(0.0);
			*zoomed = cam;
			if (!cam)
				return speed == 0.0;
			cam->zoom(speed);
			if (speed != 0.0)
				ptz->movedByHand(in);
			return true;
		},
		bar);
	l->addWidget(m.ptzState);
	l->addSpacing(10);
	l->addWidget(m.ptzZoom);
	l->addStretch(1);
	l->addWidget(m.ptzSave);
	l->addWidget(m.ptzManage);
	l->addWidget(m.ptzWeb);

	connect(m.ptzSave, &QPushButton::clicked, this, [this, ptz, current] {
		Input *cam = current();
		if (!cam)
			return;
		ptz->savePosition(cam, [this](const QString &id, const QString &error) {
			if (!id.isEmpty())
				Toast::show(this, tr("Position saved"));
			else if (!error.isEmpty())
				Toast::show(this, error, Toast::Kind::Error, 3000);
		});
	});
	connect(m.ptzManage, &QPushButton::clicked, this, [this, current] {
		if (Input *cam = current())
			showPtzPositions(cam);
	});
	connect(m.ptzWeb, &QPushButton::clicked, this, [ptz, current] {
		const QUrl page = ptz->webPage(current());
		if (page.isValid())
			QDesktopServices::openUrl(page); // the system's browser; returns at once
	});
	return bar;
}

void MainWindow::updateMonitorBar(Monitor &m, Input *in)
{
	PtzManager *ptz = engine->ptz();
	const bool media = in && (in->isMedia() || in->photos || in->type == InputType::List);
	Ptz::Camera *camera = in && InputSettingsDialog::hasPtzPage(in) ? ptz->camera(in) : nullptr;
	const bool isPtz = !media && camera;
	const int page = media ? MediaPage : isPtz ? PtzPage : NothingPage;
	if (m.bottom->currentIndex() != page)
		m.bottom->setCurrentIndex(page);
	if (page != PtzPage)
		return;

	const bool connected = camera && camera->state() == Ptz::Camera::State::Connected;
	QString colour = QStringLiteral("#8A949E");
	// Short, to leave room for the buttons: the colour says the rest (green on, orange no answer, grey off).
	const QString text = connected ? tr("●  PTZ On") : tr("●  PTZ Off");
	if (connected)
		colour = QStringLiteral("#3CC864");
	else if (camera->state() == Ptz::Camera::State::NoAnswer)
		colour = QStringLiteral("#E8A33C");
	if (m.ptzState->text() != text) {
		m.ptzState->setText(text);
		m.ptzState->setStyleSheet(QStringLiteral("color: %1; font-weight: 600; background: transparent;").arg(colour));
	}
	m.ptzSave->setEnabled(connected);
	m.ptzWeb->setVisible(ptz->webPage(in).isValid());
	m.ptzZoom->setEnabled(connected);
}
