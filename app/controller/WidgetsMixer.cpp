// Volume (a fader or a round knob) and T-Bar (drawn like obsMix's).
#include "Connection.hpp"
#include "Controls.hpp"
#include "Icons.hpp"
#include "PageDialog.hpp"
#include "Theme.hpp"
#include "Widgets.hpp"

#include <QComboBox>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

// ---- Volume: an input's (or the Master's) fader or knob and its sound on / off.

class VolumeWidget : public ControlWidget {
public:
	VolumeWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::Volume, c, parent)
	{
		value = new QLabel(this);
		value->setAlignment(Qt::AlignCenter);
		nameUnder = new QLabel(this); // without the box there is no name bar: the name goes under the number
		nameUnder->setAlignment(Qt::AlignCenter);
		nameUnder->setStyleSheet(QStringLiteral("font-weight: 700; color: #E9ECF2;"));
		nameUnder->hide();
		mute = new QPushButton(tr("Audio"), this);
		mute->setObjectName(QStringLiteral("audio"));
		mute->setCheckable(true);
		mute->setStyleSheet(QStringLiteral("QPushButton#audio:checked { background: #0F766E; color: #FFFFFF; }"));
		bodyLayout()->addWidget(value);
		bodyLayout()->addWidget(nameUnder);
		bodyLayout()->addWidget(mute);
		throttle = new QTimer(this);
		throttle->setSingleShot(true);
		throttle->setInterval(50);
		connect(throttle, &QTimer::timeout, this, [this] { sendVolume(); });
		connect(mute, &QPushButton::clicked, this, [this] {
			if (master())
				connection->send(QStringLiteral("MasterAudio"));
			else
				connection->send(QStringLiteral("Audio"), {{QStringLiteral("Input"), input.apiValue(connection)}});
		});
		setCaption(tr("Master"));
		makeControl();
		refresh();
	}
	QSize defaultSize() const override { return {110, 280}; }
	QVector<DeckAction> deckActions() const override
	{
		return {{QStringLiteral("audio"), tr("Audio on / off")}, {QStringLiteral("up"), tr("Volume +10")}, {QStringLiteral("down"), tr("Volume -10")}};
	}
	void deckPress(const QString &action) override
	{
		if (action == QLatin1String("audio"))
			mute->click();
		else
			control->setValue(control->value() + (action == QLatin1String("up") ? 10 : -10));
	}

protected:
	bool master() const { return input.isEmpty(); }
	// The fader or the knob, above the number.
	void makeControl()
	{
		const int v = control ? control->value() : 0;
		delete control;
		if (knob)
			control = new Knob(this);
		else
			control = new QSlider(Qt::Vertical, this);
		control->setRange(0, 100);
		control->setValue(v);
		if (knob)
			control->setMinimumSize(48, 48);
		bodyLayout()->insertWidget(0, control, 1, knob ? Qt::Alignment() : Qt::AlignHCenter);
		connect(control, &QAbstractSlider::valueChanged, this, [this](int x) {
			value->setText(QString::number(x));
			if (!updating && !throttle->isActive())
				throttle->start();
		});
		connect(control, &QAbstractSlider::sliderReleased, this, [this] { sendVolume(); });
	}
	void sendVolume()
	{
		const QString v = QString::number(control->value());
		if (master())
			connection->send(QStringLiteral("SetMasterVolume"), {{QStringLiteral("Value"), v}});
		else
			connection->send(QStringLiteral("SetVolume"), {{QStringLiteral("Input"), input.apiValue(connection)}, {QStringLiteral("Value"), v}});
	}
	void refresh() override
	{
		const ControllerState &s = connection->state();
		const ControllerInput *in = input.resolve(connection);
		const int v = master() ? s.masterVolume : in ? in->volume : 0;
		const bool muted = master() ? s.masterMuted : in ? in->muted : true;
		if (!control->isSliderDown() && !throttle->isActive()) {
			updating = true;
			control->setValue(v);
			updating = false;
		}
		value->setText(QString::number(control->value()));
		if (nameUnder->text() != caption())
			nameUnder->setText(caption());
		mute->setChecked(!muted); // green while the sound is on, as on an input tile
		mute->setIcon(Icons::icon(muted ? Icons::Glyph::SpeakerMuted : Icons::Glyph::Speaker));
	}
	void saveOwn(QJsonObject &o) const override
	{
		if (!input.isEmpty())
			o[QStringLiteral("input")] = input.save();
		if (knob)
			o[QStringLiteral("style")] = QStringLiteral("knob");
	}
	void loadOwn(const QJsonObject &o) override
	{
		input = InputRef::load(o.value(QStringLiteral("input")));
		const bool k = o.value(QStringLiteral("style")).toString() == QLatin1String("knob");
		if (k != knob) {
			knob = k;
			makeControl();
		}
	}
	void ownProperties(FormPage *page, ApplyList &apply) override
	{
		QComboBox *box = Pickers::input(connection, input, false, true, page);
		box->setItemText(0, tr("Master"));
		page->addRow(tr("Sound of:"), box, true);
		auto *style = new QComboBox(page);
		style->addItem(tr("Fader"));
		style->addItem(tr("Round knob"));
		style->setCurrentIndex(knob ? 1 : 0);
		page->addRow(tr("Style:"), style);
		page->addNote(tr("The knob turns by dragging up / down (Shift for fine steps) or with the mouse wheel."));
		apply.push_back([this, box, style] {
			input = Pickers::pickedInput(box);
			if ((style->currentIndex() == 1) != knob) {
				knob = style->currentIndex() == 1;
				makeControl();
			}
		});
	}
	InputRef tallyInput() const override { return input; }
	void boxlessChanged() override
	{
		nameUnder->setText(caption());
		nameUnder->setVisible(boxless());
	}

private:
	QAbstractSlider *control = nullptr;
	QLabel *nameUnder;
	QLabel *value;
	QPushButton *mute;
	QTimer *throttle;
	InputRef input;
	bool knob = false;
	bool updating = false;
};

// ---- T-Bar: drawn like obsMix's (dark track, the distance travelled in purple, a light handle), lying down when
// the widget is wider than tall. Dragged by its handle from where it is (never jumps to the click).

class TBarSlider : public QSlider {
public:
	explicit TBarSlider(QWidget *parent) : QSlider(Qt::Vertical, parent)
	{
		setRange(0, 255);
		setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); // the whole widget, either way
	}
	int restAt = 0; // where this move started (0 or 255): the purple part runs from here to the handle

protected:
	static constexpr int Handle = 40, Thick = 12;
	int length() const { return (orientation() == Qt::Vertical ? height() : width()) - Handle; }
	// Vertical: 0 at the top, as a T-bar pulled down; horizontal: 0 on the left.
	double posOf(int v) const { return Handle / 2.0 + length() * double(v - minimum()) / std::max(1, maximum() - minimum()); }
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.setRenderHint(QPainter::Antialiasing);
		const bool vertical = orientation() == Qt::Vertical;
		const double across = (vertical ? width() : height()) / 2.0;
		const auto rect = [vertical, across](double from, double to, double thick) {
			const double a = std::min(from, to), b = std::max(from, to);
			return vertical ? QRectF(across - thick / 2, a, thick, b - a) : QRectF(a, across - thick / 2, b - a, thick);
		};
		p.setPen(QPen(QColor(0x4A, 0x51, 0x63), 1));
		p.setBrush(QColor(0x1B, 0x1D, 0x23));
		p.drawRoundedRect(rect(Handle / 2.0, Handle / 2.0 + length(), Thick), Thick / 2.0, Thick / 2.0);
		p.setPen(Qt::NoPen);
		p.setBrush(Theme::TBar);
		p.drawRoundedRect(rect(posOf(restAt), posOf(value()), Thick), Thick / 2.0, Thick / 2.0);
		// Handle: a light bar across the track with grip lines.
		const double at = posOf(value());
		const double wide = std::min<double>(vertical ? width() - 8 : height() - 8, 64);
		const QRectF h = vertical ? QRectF(across - wide / 2, at - 13, wide, 26) : QRectF(at - 13, across - wide / 2, 26, wide);
		p.setPen(QPen(isSliderDown() ? QColor(0xFF, 0xFF, 0xFF) : Theme::TBar, 2));
		p.setBrush(QColor(0xE7, 0xEA, 0xF0));
		p.drawRoundedRect(h, 6, 6);
		p.setPen(QPen(QColor(0x8A, 0x90, 0x9C), 1.5));
		for (int i = -1; i <= 1; i++) {
			const double o = i * 5.0;
			if (vertical)
				p.drawLine(QPointF(h.left() + 8, at + o), QPointF(h.right() - 8, at + o));
			else
				p.drawLine(QPointF(at + o, h.top() + 8), QPointF(at + o, h.bottom() - 8));
		}
	}
	double along(QMouseEvent *e) const { return orientation() == Qt::Vertical ? e->position().y() : e->position().x(); }
	void mousePressEvent(QMouseEvent *e) override
	{
		pressAt = along(e);
		pressValue = value();
		setSliderDown(true);
		update();
		e->accept();
	}
	void mouseMoveEvent(QMouseEvent *e) override
	{
		if (!isSliderDown())
			return;
		const double moved = (along(e) - pressAt) * (maximum() - minimum()) / std::max(1, length());
		setValue(std::clamp(int(std::lround(pressValue + moved)), minimum(), maximum()));
		e->accept();
	}
	void mouseReleaseEvent(QMouseEvent *e) override
	{
		setSliderDown(false);
		update();
		e->accept();
	}
	void wheelEvent(QWheelEvent *e) override { e->ignore(); } // a wheel never starts a transition on air

private:
	double pressAt = 0;
	int pressValue = 0;
};

// What is sent is always the distance travelled (SetFader 0-255); left at the end, the next move goes back the other
// way, like a real T-bar.
class TBarWidget : public ControlWidget {
public:
	TBarWidget(Connection *c, QWidget *parent) : ControlWidget(Kind::TBar, c, parent)
	{
		slider = new TBarSlider(this);
		bodyLayout()->addWidget(slider, 1);
		throttle = new QTimer(this);
		throttle->setSingleShot(true);
		throttle->setInterval(40);
		connect(throttle, &QTimer::timeout, this, [this] { sendNow(); });
		connect(slider, &QSlider::valueChanged, this, [this] {
			if (!throttle->isActive())
				throttle->start();
		});
		connect(slider, &QSlider::sliderReleased, this, [this] {
			throttle->stop();
			sendNow();
		});
		setCaption(tr("T-Bar"));
	}
	QSize defaultSize() const override { return {100, 300}; }

protected:
	void resizeEvent(QResizeEvent *e) override
	{
		ControlWidget::resizeEvent(e);
		slider->setOrientation(width() > height() ? Qt::Horizontal : Qt::Vertical);
	}
	void sendNow()
	{
		const int v = slider->value();
		const int travelled = fromEnd ? 255 - v : v;
		if (travelled == lastSent)
			return;
		lastSent = travelled;
		connection->send(QStringLiteral("SetFader"), {{QStringLiteral("Value"), QString::number(travelled)}});
		if (travelled >= 255) {
			fromEnd = !fromEnd; // done: the bar stays where it is and starts the next one from here
			lastSent = 0;
			slider->restAt = v;
			slider->update();
		}
		else if (travelled <= 0)
			lastSent = 0;
	}
	void saveOwn(QJsonObject &) const override {}
	void loadOwn(const QJsonObject &) override {}
	void ownProperties(FormPage *page, ApplyList &) override
	{
		page->addNote(tr("Moves the transition by hand, like obsMix's T-Bar (Transition 1's effect). Make the widget "
				 "wider than tall for a T-Bar lying down."));
	}

private:
	TBarSlider *slider;
	QTimer *throttle;
	bool fromEnd = false;
	int lastSent = 0;
};

} // namespace

ControlWidget *makeVolumeWidget(Connection *c, QWidget *parent)
{
	return new VolumeWidget(c, parent);
}
ControlWidget *makeTBarWidget(Connection *c, QWidget *parent)
{
	return new TBarWidget(c, parent);
}
