#include "Widgets.hpp"

#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QTimer>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {
constexpr int TickCount = 21;
constexpr int HandleWidth = 10;
constexpr int ScrubIntervalMs = 60;
constexpr qint64 PendingSeekMs = 2000;
} // namespace

SeekBar::SeekBar(QWidget *parent) : QWidget(parent)
{
	setMinimumHeight(30);
	setCursor(Qt::PointingHandCursor);
}

bool SeekBar::pendingSeek(double *fraction) const
{
	if (dragging) {
		*fraction = position;
		return true;
	}
	if (pendingTarget < 0.0)
		return false;
	*fraction = pendingTarget;
	return true;
}

void SeekBar::setPosition(double fraction, bool mediaPlaying)
{
	fraction = std::clamp(fraction, 0.0, 1.0);
	if (dragging)
		return;
	if (pendingTarget >= 0.0) {
		// Hold the requested position until the media reports a time near it. A paused media
		// keeps reporting its old time, so give up only once it plays and still disagrees.
		const bool caughtUp = std::fabs(fraction - pendingTarget) < 0.02;
		if (!caughtUp && (!mediaPlaying || pendingTimer.elapsed() <= PendingSeekMs))
			return;
		pendingTarget = -1.0;
	}
	if (std::fabs(fraction - position) < 0.0005)
		return;
	position = fraction;
	update();
}

QRect SeekBar::track() const
{
	return rect().adjusted(HandleWidth / 2 + 2, 0, -(HandleWidth / 2 + 2), 0);
}

double SeekBar::fractionAt(int x) const
{
	const QRect t = track();
	return std::clamp(double(x - t.left()) / double(std::max(1, t.width())), 0.0, 1.0);
}

void SeekBar::scrubTo(int x, bool force)
{
	position = fractionAt(x);
	update();
	// Throttle while scrubbing so the decoder is not flooded with seeks.
	if (force || !lastSeek.isValid() || lastSeek.elapsed() >= ScrubIntervalMs) {
		lastSeek.restart();
		emit seekRequested(position);
	}
}

void SeekBar::setMarks(double in, double out)
{
	if (std::fabs(in - markIn) < 1e-6 && std::fabs(out - markOut) < 1e-6)
		return;
	markIn = in;
	markOut = out;
	update();
}

void SeekBar::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::RightButton) {
		emit marksMenuRequested(event->globalPosition().toPoint());
		return;
	}
	if (event->button() != Qt::LeftButton)
		return;
	dragging = true;
	moved = false;
	pressX = int(event->position().x());
	emit scrubStarted();
	scrubTo(int(event->position().x()), true);
}

void SeekBar::mouseMoveEvent(QMouseEvent *event)
{
	if (!dragging)
		return;
	const int x = int(event->position().x());
	if (!moved && std::abs(x - pressX) >= 3) { // a little jitter during a click is not a drag
		moved = true;
		emit dragStarted();
	}
	if (moved)
		scrubTo(x, false);
}

void SeekBar::mouseReleaseEvent(QMouseEvent *event)
{
	if (!dragging || event->button() != Qt::LeftButton)
		return;
	scrubTo(int(event->position().x()), true);
	dragging = false;
	pendingTarget = position;
	pendingTimer.restart();
	emit scrubFinished();
}

void SeekBar::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	const QRect t = track();
	const int midY = height() / 2;

	// Tick marks above the track
	p.setPen(QPen(QColor(0xD0, 0xD0, 0xD0), 1));
	for (int i = 0; i < TickCount; i++) {
		const int x = t.left() + int(std::round(double(i) * t.width() / (TickCount - 1)));
		p.drawLine(x, midY - 11, x, midY - 8);
	}

	// Track
	p.fillRect(QRect(t.left(), midY - 2, t.width(), 4), QColor(0x56, 0x5D, 0x6E));

	// In / out marks (green square = start, red square = end), at the ends when not set
	const int inX = markIn >= 0.0 ? t.left() + int(std::round(markIn * t.width())) : t.left();
	const int outX = markOut >= 0.0 ? t.left() + int(std::round(markOut * t.width())) : t.right();
	if (markIn >= 0.0 || markOut >= 0.0)
		p.fillRect(QRect(inX, midY - 2, std::max(0, outX - inX), 4), QColor(0x5A, 0x6B, 0x7C)); // played range
	p.fillRect(QRect(inX - 3, midY + 6, 6, 6), QColor(0x00, markIn >= 0.0 ? 0xB4 : 0x64, 0x00));
	p.fillRect(QRect(outX - 3, midY + 6, 6, 6), markOut >= 0.0 ? QColor(0xE0, 0x20, 0x20) : QColor(0xB0, 0x10, 0x10));

	// Handle
	const int x = t.left() + int(std::round(position * t.width()));
	const QRect handle(x - HandleWidth / 2, midY - 9, HandleWidth, 18);
	p.fillRect(handle, QColor(0x56, 0x5D, 0x6E));
	p.setPen(QPen(Qt::white, 1));
	p.drawRect(handle.adjusted(0, 0, -1, -1));
}

Knob::Knob(QWidget *parent) : QDial(parent)
{
	setWrapping(false);
	setCursor(Qt::SizeVerCursor);
}

void Knob::mousePressEvent(QMouseEvent *event)
{
	if (event->button() != Qt::LeftButton) {
		event->ignore();
		return;
	}
	pressPos = event->globalPosition();
	pressValue = value();
	setSliderDown(true);
	event->accept();
}

void Knob::mouseMoveEvent(QMouseEvent *event)
{
	if (!isSliderDown()) {
		event->ignore();
		return;
	}
	// Up and right raise; the distance from where it was pressed sets the value (no jumps).
	const QPointF d = event->globalPosition() - pressPos;
	double moved = d.x() - d.y();
	if (event->modifiers() & Qt::ShiftModifier)
		moved *= 0.2;
	const double span = maximum() - minimum();
	const int v = int(std::lround(std::clamp(pressValue + moved * span / DragRange, double(minimum()), double(maximum()))));
	if (v != value())
		setValue(v);
	event->accept();
}

void Knob::mouseReleaseEvent(QMouseEvent *event)
{
	if (isSliderDown())
		setSliderDown(false);
	event->accept();
}

void Knob::wheelEvent(QWheelEvent *event)
{
	const int notches = event->angleDelta().y() / 120;
	if (notches) {
		const int step = std::max(1, (maximum() - minimum()) / 100); // 1 % a notch
		setValue(std::clamp(value() + notches * step, minimum(), maximum()));
		}
	event->accept();
}

void Knob::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	const qreal size = std::min(width(), height()) - 2;
	const QRectF disc((width() - size) / 2.0, (height() - size) / 2.0, size, size);
	p.setPen(QPen(QColor(0x4A, 0x51, 0x63), 1));
	p.setBrush(QColor(0x2A, 0x31, 0x38));
	p.drawEllipse(disc);

	// Pointer sweeps 270 degrees, from bottom-left (min) to bottom-right (max).
	const double span = maximum() - minimum();
	const double t = span > 0 ? double(value() - minimum()) / span : 0.0;
	const double angle = (225.0 - 270.0 * t) * 3.14159265358979 / 180.0;
	const QPointF c = disc.center();
	const qreal r = size / 2.0;
	p.setPen(QPen(Qt::white, 2, Qt::SolidLine, Qt::RoundCap));
	p.drawLine(c + QPointF(std::cos(angle) * r * 0.25, -std::sin(angle) * r * 0.25),
		   c + QPointF(std::cos(angle) * r * 0.8, -std::sin(angle) * r * 0.8));
}

void showMessage(QWidget *parent, const QString &title, const QString &text)
{
	QMessageBox box(QMessageBox::NoIcon, title, text, QMessageBox::Ok, parent);
	box.setStyleSheet(QStringLiteral("QLabel { font-size: 14px; margin: 6px 4px; }"
					 "QPushButton { min-width: 80px; min-height: 26px; font-size: 13px; }"));
	box.exec();
}

bool confirmDestructive(QWidget *parent, const QString &title, const QString &text, const QString &action,
			const QString &informative)
{
	QMessageBox box(QMessageBox::NoIcon, title, text, QMessageBox::NoButton, parent); // no "?" icon (user)
	if (!informative.isEmpty())
		box.setInformativeText(informative);
	QPushButton *ok = box.addButton(action, QMessageBox::AcceptRole);
	QPushButton *cancel = box.addButton(QObject::tr("Cancelar"), QMessageBox::RejectRole);
	ok->setStyleSheet(QStringLiteral("QPushButton { background: #c62828; color: white; border: 1px solid #8e0000;"
					 " border-radius: 3px; padding: 4px 14px; }"
					 "QPushButton:hover { background: #e53935; }"
					 "QPushButton:pressed { background: #8e0000; }"));
	// Big enough to read and hit at a glance during a live production.
	box.setStyleSheet(QStringLiteral("QLabel { font-size: 14px; margin: 6px 4px; }"
					 "QPushButton { min-width: 80px; min-height: 26px; font-size: 13px; }"));
	box.setDefaultButton(cancel);
	box.exec();
	return box.clickedButton() == ok;
}

AspectBox::AspectBox(QWidget *child_, int fixedHeight_, QWidget *parent)
	: QWidget(parent), child(child_), fixedHeight(fixedHeight_)
{
	child->setParent(this);
	setMinimumSize(child->minimumSizeHint().expandedTo(QSize(160, fixedHeight + 90)));
}

void AspectBox::setAspect(double widthOverHeight)
{
	if (widthOverHeight > 0.0 && std::abs(widthOverHeight - aspect) > 1e-6) {
		aspect = widthOverHeight;
		place();
	}
}

void AspectBox::resizeEvent(QResizeEvent *)
{
	place();
}

void AspectBox::place()
{
	const int pictureHeight = std::max(1, height() - fixedHeight);
	int w = std::min(width(), int(std::lround(pictureHeight * aspect)));
	int h = height();
	if (w == width()) // limited by the width: the picture's height follows it, top-aligned
		h = std::min(height(), int(std::lround(w / aspect)) + fixedHeight);
	w = std::max(w, 1);
	child->setGeometry((width() - w) / 2, centred ? (height() - h) / 2 : 0, w, h);
}

Spinner::Spinner(QWidget *parent, int size) : QWidget(parent), timer(new QTimer(this))
{
	setFixedSize(size, size);
	timer->setInterval(33);
	connect(timer, &QTimer::timeout, this, [this] {
		angle = (angle + 12) % 360;
		update();
	});
	QWidget::hide();
}

void Spinner::start()
{
	show();
	timer->start();
}

void Spinner::stop()
{
	timer->stop();
	hide();
}

void Spinner::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.setRenderHint(QPainter::Antialiasing);
	const qreal w = 2.5;
	const QRectF r = QRectF(rect()).adjusted(w, w, -w, -w);
	p.setPen(QPen(QColor(255, 255, 255, 40), w));
	p.drawEllipse(r); // the track
	QPen arc(QColor("#8B6CFF"), w);
	arc.setCapStyle(Qt::RoundCap);
	p.setPen(arc);
	p.drawArc(r, -angle * 16, 100 * 16); // a quarter-and-a-bit, turning
}
