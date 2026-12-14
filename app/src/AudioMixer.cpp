#include "AudioMixer.hpp"

#include "AudioDialogs.hpp"
#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "FlowLayout.hpp"
#include "Icons.hpp"
#include "Theme.hpp"
#include "Widgets.hpp"

#include <QDateTime>
#include <QDial>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace {

constexpr int StripWidth = 86;
constexpr int MiniWidth = 24; // a minimized channel, as wide as a minimized input
constexpr int StripHeight = 172;
constexpr float MeterFloorDb = -60.0f;
constexpr float DecayDbPerSecond = 24.0f;
constexpr qint64 PeakHoldMs = 1500;

const char *StripStyle = "QFrame#strip { background: #16181D; border: 1px solid #23262E; }"
			 "QPushButton { background: #343945; padding: 0; font-size: 8pt; min-height: 18px; }"
			 "QPushButton:checked { background: #006400; }"
			 "QPushButton#solo:checked { background: #C8A000; color: black; }"
			 "QPushButton#follow { color: #FF8C00; font-weight: 700; }"
			 "QPushButton#follow:checked { background: #FF8C00; color: black; }"
			 "QPushButton#mute { background: #8B0000; }"
			 "QPushButton#mute:checked { background: #006400; }"
			 "QLabel { background: transparent; font-size: 8pt; }"
			 "QSlider::groove:horizontal { height: 3px; background: #565D6E; }"
			 "QSlider::handle:horizontal { background: #C8C8C8; width: 6px; margin: -5px 0; }";

QPushButton *smallButton(const QString &text, QWidget *parent, const char *name = nullptr)
{
	auto *b = new QPushButton(text, parent);
	b->setFocusPolicy(Qt::NoFocus);
	b->setFixedSize(22, 20);
	if (name)
		b->setObjectName(name);
	return b;
}

QPushButton *glyphButton(Icons::Glyph glyph, QWidget *parent, const char *name = nullptr)
{
	auto *b = smallButton(QString(), parent, name);
	b->setIcon(Icons::icon(glyph));
	b->setIconSize(QSize(15, 15));
	return b;
}

// The minimized channel: the number at the top and the name going up; dark red while muted (the mute
// button's colour), so the operator still sees it.
class MiniStrip : public QWidget {
public:
	explicit MiniStrip(QWidget *parent) : QWidget(parent) {}
	QString number, name;
	bool muted = false;

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), muted ? QColor(0x8B, 0x00, 0x00) : QColor(0x34, 0x39, 0x45));
		p.setPen(Qt::white);
		p.drawText(QRect(0, 4, width(), 18), Qt::AlignCenter, number);
		p.translate(0, height() - 6);
		p.rotate(-90);
		const int length = height() - 34;
		p.drawText(QRect(0, 0, length, width()), Qt::AlignLeft | Qt::AlignVCenter,
			   fontMetrics().elidedText(name, Qt::ElideRight, length));
	}
};

} // namespace

// ---------------------------------------------------------------------------
// FaderMeter

FaderMeter::FaderMeter(QWidget *parent, bool withHandle) : QWidget(parent), handle(withHandle)
{
	setMinimumSize(withHandle ? 46 : 22, 90);
	setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &FaderMeter::tick);
	timer->start(33);
}

float FaderMeter::dbToDeflection(float db)
{
	// Inverse of AudioEngine::faderToDb (libobs log fader curve).
	constexpr float offset = 6.0f, range = 96.0f;
	if (db >= 0.0f)
		return 1.0f;
	if (db <= -range)
		return 0.0f;
	return -std::log((offset - db) / (range + offset)) / std::log((range + offset) / offset);
}

void FaderMeter::setValue(float deflection)
{
	deflection = std::clamp(deflection, 0.0f, 1.0f);
	if (deflection == val)
		return;
	val = deflection;
	update();
}

QRect FaderMeter::track() const
{
	return rect().adjusted(0, 6, 0, -6);
}

int FaderMeter::yFor(float deflection) const
{
	const QRect t = track();
	return t.bottom() - int(std::round(deflection * float(t.height())));
}

void FaderMeter::setFromY(int y)
{
	const QRect t = track();
	float d = float(t.bottom() - y) / float(std::max(1, t.height()));
	d = std::clamp(d, 0.0f, 1.0f);
	if (d != val) {
		val = d;
		update();
		emit valueChanged(val);
	}
}

void FaderMeter::mousePressEvent(QMouseEvent *event)
{
	if (handle && event->button() == Qt::LeftButton)
		setFromY(int(event->position().y()));
}

void FaderMeter::mouseMoveEvent(QMouseEvent *event)
{
	if (handle && (event->buttons() & Qt::LeftButton))
		setFromY(int(event->position().y()));
}

void FaderMeter::mouseDoubleClickEvent(QMouseEvent *)
{
	if (!handle)
		return;
	val = 1.0f;
	update();
	emit valueChanged(val);
}

void FaderMeter::wheelEvent(QWheelEvent *event)
{
	if (!handle || !wheel) {
		event->ignore();
		return;
	}
	float d = std::clamp(val + (event->angleDelta().y() > 0 ? 0.02f : -0.02f), 0.0f, 1.0f);
	if (d != val) {
		val = d;
		update();
		emit valueChanged(val);
	}
}

void FaderMeter::tick()
{
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	const float dt = lastTick ? float(now - lastTick) / 1000.0f : 0.0f;
	lastTick = now;

	auto [l, r] = levels ? levels() : std::pair<float, float>{-100.0f, -100.0f};
	auto follow = [&](float &shown, float &hold, qint64 &holdTime, float level) {
		shown = std::max(level, shown - DecayDbPerSecond * dt);
		if (level >= hold || now - holdTime > PeakHoldMs) {
			hold = level;
			holdTime = now;
		}
	};
	follow(shownL, holdL, holdTimeL, l);
	follow(shownR, holdR, holdTimeR, r);
	update();
}

void FaderMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.fillRect(rect(), QColor(0x16, 0x18, 0x1D));
	const QRect t = track();

	// Meter: two bars, on the same scale as the fader so the marks line up.
	const int meterW = 4;
	const int meterX = handle ? width() - 2 * meterW - 3 : (width() - 2 * meterW - 1) / 2;
	auto bar = [&](int x, float shown, float hold) {
		p.fillRect(x, t.top(), meterW, t.height(), QColor(0x18, 0x1E, 0x24));
		if (shown > MeterFloorDb) {
			const int top = yFor(dbToDeflection(shown));
			QLinearGradient g(0, t.bottom(), 0, t.top());
			g.setColorAt(0.0, QColor(40, 190, 60));
			g.setColorAt(dbToDeflection(-20.0f), QColor(40, 190, 60));
			g.setColorAt(dbToDeflection(-9.0f), QColor(230, 200, 40));
			g.setColorAt(1.0, QColor(225, 40, 40));
			p.fillRect(QRect(x, top, meterW, t.bottom() - top), g);
		}
		if (hold > MeterFloorDb) {
			const int y = yFor(dbToDeflection(hold));
			p.fillRect(x, y, meterW, 2, hold > -9.0f ? QColor(225, 40, 40) : QColor(220, 220, 220));
		}
	};
	bar(meterX, shownL, holdL);
	bar(meterX + meterW + 1, shownR, holdR);

	if (!handle)
		return;

	// dB scale and fader track
	const int trackX = 14;
	p.setPen(QColor(0x60, 0x6A, 0x74));
	QFont f = font();
	f.setPointSizeF(6.0);
	p.setFont(f);
	for (float db : {0.0f, -5.0f, -10.0f, -20.0f, -30.0f, -40.0f, -60.0f}) {
		const int y = yFor(dbToDeflection(db));
		p.drawLine(trackX - 3, y, trackX - 1, y);
		p.drawLine(trackX + 4, y, trackX + 6, y);
		p.drawText(QRect(trackX + 8, y - 5, 18, 10), Qt::AlignLeft | Qt::AlignVCenter,
			   QString::number(int(-db)));
	}
	p.fillRect(trackX, t.top(), 3, t.height(), QColor(0x56, 0x5D, 0x6E));

	// Fader cap
	const int y = yFor(val);
	const QRect cap(trackX - 7, y - 6, 17, 12);
	p.fillRect(cap, QColor(0xC8, 0xC8, 0xC8));
	p.fillRect(cap.left(), y - 1, cap.width(), 2, QColor(0x20, 0x20, 0x20));
}

// ---------------------------------------------------------------------------
// VolMeterTap

VolMeterTap::VolMeterTap(obs_source_t *source)
{
	meter = obs_volmeter_create(OBS_FADER_LOG);
	obs_volmeter_attach_source(meter, source);
	obs_volmeter_add_callback(meter, updated, this);
}

VolMeterTap::~VolMeterTap()
{
	obs_volmeter_remove_callback(meter, updated, this);
}

void VolMeterTap::updated(void *param, const float[MAX_AUDIO_CHANNELS], const float peak[MAX_AUDIO_CHANNELS],
			  const float[MAX_AUDIO_CHANNELS])
{
	auto *self = static_cast<VolMeterTap *>(param);
	self->left = peak[0];
	self->right = peak[1];
	self->lastUpdateMs = QDateTime::currentMSecsSinceEpoch();
}

std::pair<float, float> VolMeterTap::levels() const
{
	// The volmeter stops calling back when a source goes silent (paused, stopped), so treat
	// stale values as silence instead of freezing the meter.
	if (QDateTime::currentMSecsSinceEpoch() - lastUpdateMs.load() > 300)
		return {-100.0f, -100.0f};
	return {left.load(), right.load()};
}

// ---------------------------------------------------------------------------
// SectionTab

SectionTab::SectionTab(const QString &text, QWidget *parent) : QPushButton(text, parent)
{
	setCheckable(true);
	setChecked(true);
	setFocusPolicy(Qt::NoFocus);
	setFixedSize(20, StripHeight);
}

QSize SectionTab::sizeHint() const
{
	return {20, StripHeight};
}

void SectionTab::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.fillRect(rect(), isChecked() ? Theme::OutputsTab : Theme::Button);
	p.setPen(Qt::white);
	QFont f = font();
	f.setPointSizeF(7.5);
	f.setBold(true);
	p.setFont(f);
	p.translate(width() / 2.0, height() / 2.0);
	p.rotate(-90);
	p.drawText(QRect(-height() / 2, -width() / 2, height(), width()), Qt::AlignCenter, text());
}

// ---------------------------------------------------------------------------
// InputStrip

InputStrip::InputStrip(Engine *engine_, Input *input, QWidget *parent)
	: QFrame(parent),
	  engine(engine_),
	  audio(engine_->audio()),
	  in(input)
{
	setObjectName("strip");
	setFixedSize(StripWidth, StripHeight);
	setStyleSheet(StripStyle);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(2, 2, 2, 2);
	layout->setSpacing(2);

	title = new QLabel(this);
	layout->addWidget(title);
	mini = new MiniStrip(this);
	mini->hide();
	layout->addWidget(mini, 1);

	body = new QWidget(this);
	auto *middle = new QHBoxLayout(body);
	middle->setContentsMargins(0, 0, 0, 0);
	middle->setSpacing(2);
	auto *buttons = new QVBoxLayout;
	buttons->setSpacing(3);
	auto *gear = glyphButton(Icons::Glyph::Gear, this);
	solo = smallButton(QStringLiteral("S"), this, "solo");
	follow = glyphButton(Icons::Glyph::Follow, this,
			     "follow");
	mute = glyphButton(Icons::Glyph::Speaker, this, "mute");
	for (auto *b : {solo, follow, mute})
		b->setCheckable(true);
	buttons->addWidget(gear);
	buttons->addWidget(solo);
	buttons->addWidget(follow);
	buttons->addWidget(mute);
	buttons->addStretch();
	middle->addLayout(buttons);

	fader = new FaderMeter(this);
	fader->setValue(audio->fader(in->source));
	tap = new VolMeterTap(in->source);
	// The meter reads the source before the mixer: show what the channel mode makes of it (mono = both sides alike).
	fader->setLevelSource([this] {
		auto [l, r] = tap->levels();
		switch (audio->channelMode(in->source)) {
		case AudioEngine::ChannelMode::MonoLeft:
			return std::pair<float, float>{l, l};
		case AudioEngine::ChannelMode::MonoRight:
			return std::pair<float, float>{r, r};
		case AudioEngine::ChannelMode::MonoMix: {
			// (L + R) / 2: from the two peaks (exact when both sides carry the same sound).
			const float mix = 0.5f * (std::pow(10.0f, l / 20.0f) + std::pow(10.0f, r / 20.0f));
			const float db = mix > 0.0f ? 20.0f * std::log10(mix) : -100.0f;
			return std::pair<float, float>{db, db};
		}
		case AudioEngine::ChannelMode::Stereo:
			break;
		}
		return std::pair<float, float>{l, r};
	});
	middle->addWidget(fader, 1);
	layout->addWidget(body, 1);

	busArea = new QWidget(this);
	layout->addWidget(busArea);
	rebuildBusButtons();

	connect(gear, &QPushButton::clicked, this, [this] { emit settingsRequested(in); });
	connect(solo, &QPushButton::clicked, this, [this](bool on) { audio->setSolo(in->source, on); });
	connect(follow, &QPushButton::clicked, this, [this](bool on) { audio->setFollow(in->source, on); });
	connect(mute, &QPushButton::clicked, this, [this] { engine->toggleMute(in); });
	connect(fader, &FaderMeter::valueChanged, this, [this](float v) { audio->setFader(in->source, v); });

	title->installEventFilter(this);
	mini->installEventFilter(this);
	refresh();
}

bool InputStrip::eventFilter(QObject *watched, QEvent *event)
{
	if (watched != title && watched != mini)
		return QFrame::eventFilter(watched, event);
	if (event->type() == QEvent::MouseButtonPress && static_cast<QMouseEvent *>(event)->button() == Qt::RightButton) {
		engine->setAudioMinimized(in, !in->audioMinimized);
		return true;
	}
	return event->type() == QEvent::ContextMenu; // the right-click already minimized / restored
}

InputStrip::~InputStrip()
{
	inputGone();
}

void InputStrip::inputGone()
{
	fader->setLevelSource({});
	delete tap;
	tap = nullptr;
}

void InputStrip::rebuildBusButtons()
{
	delete busArea->layout();
	for (auto &[bit, button] : busButtons)
		delete button;
	busButtons.clear();

	auto *grid = new QGridLayout(busArea);
	grid->setContentsMargins(0, 0, 0, 0);
	grid->setSpacing(2);

	std::vector<std::pair<uint32_t, QString>> entries = {{AudioEngine::MasterBit, QStringLiteral("M")}};
	for (int b = 0; b < AudioEngine::BusCount; b++)
		if (audio->showAllBusButtons() || audio->bus(b).enabled)
			entries.push_back({1u << (b + 1), AudioEngine::busLetter(b)});

	int index = 0;
	for (auto &[bit, label] : entries) {
		auto *b = new QPushButton(label, busArea);
		b->setCheckable(true);
		b->setFocusPolicy(Qt::NoFocus);
		b->setFixedHeight(18);
		connect(b, &QPushButton::clicked, this, [this, bit = bit] { audio->toggleRoute(in->source, bit); });
		grid->addWidget(b, index / 4, index % 4);
		busButtons.push_back({bit, b});
		index++;
	}
	refresh();
}

void InputStrip::refresh()
{
	QString text = QStringLiteral("%1  %2").arg(engine->numberText(in)).arg(in->name);
	title->setText(title->fontMetrics().elidedText(text, Qt::ElideRight, StripWidth - 6));

	const bool on = !engine->isMuted(in);
	if (in->audioMinimized != miniShown) {
		miniShown = in->audioMinimized;
		title->setVisible(!miniShown);
		body->setVisible(!miniShown);
		busArea->setVisible(!miniShown);
		mini->setVisible(miniShown);
		layout()->setContentsMargins(miniShown ? QMargins(0, 0, 0, 0) : QMargins(2, 2, 2, 2));
		setFixedSize(miniShown ? MiniWidth : StripWidth, StripHeight);
		if (parentWidget() && parentWidget()->layout())
			parentWidget()->layout()->invalidate();
	}
	auto *strip = static_cast<MiniStrip *>(mini);
	if (miniShown && (strip->number != engine->numberText(in) || strip->name != in->name || strip->muted == on)) {
		strip->number = engine->numberText(in);
		strip->name = in->name;
		strip->muted = !on;
		strip->update();
	}
	mute->setChecked(on);
	mute->setIcon(Icons::icon(on ? Icons::Glyph::Speaker : Icons::Glyph::SpeakerMuted));
	solo->setChecked(audio->solo(in->source));
	follow->setChecked(audio->follow(in->source));

	const uint32_t routing = audio->routing(in->source);
	for (auto &[bit, button] : busButtons)
		button->setChecked(routing & bit);
	if (std::fabs(fader->value() - audio->fader(in->source)) > 0.0001f)
		fader->setValue(audio->fader(in->source));
}

// ---------------------------------------------------------------------------
// OutputStrip

OutputStrip::OutputStrip(AudioEngine *audio_, int bus, QWidget *parent) : QFrame(parent), audio(audio_), busIndex(bus)
{
	setObjectName("strip");
	setFixedSize(StripWidth, StripHeight);
	setStyleSheet(StripStyle);

	auto *layout = new QVBoxLayout(this);
	layout->setContentsMargins(2, 2, 2, 2);
	layout->setSpacing(2);

	title = new QLabel(this);
	title->setAlignment(Qt::AlignCenter);
	title->setFixedHeight(18);
	title->setStyleSheet("background: #006400; font-weight: 600;");
	layout->addWidget(title);

	auto *middle = new QHBoxLayout;
	middle->setSpacing(2);
	auto *buttons = new QVBoxLayout;
	buttons->setSpacing(3);
	auto *gear = glyphButton(Icons::Glyph::Gear, this);
	buttons->addWidget(gear);
	if (bus >= 0) {
		solo = smallButton(QStringLiteral("S"), this, "solo");
		solo->setCheckable(true);
		buttons->addWidget(solo);
	}
	auto *info = smallButton(QStringLiteral("i"), this);
	buttons->addWidget(info);
	mute = glyphButton(Icons::Glyph::Speaker, this, "mute");
	mute->setCheckable(true);
	buttons->addWidget(mute);
	buttons->addStretch();
	middle->addLayout(buttons);

	fader = new FaderMeter(this);
	const AudioEngine::Peak *peak = bus < 0 ? &audio->masterPeak() : &audio->busPeak(bus);
	fader->setLevelSource([peak] { return std::pair<float, float>{peak->left.load(), peak->right.load()}; });
	fader->setValue(bus < 0 ? audio->masterFader() : audio->bus(bus).fader);
	middle->addWidget(fader, 1);
	layout->addLayout(middle, 1);

	auto *bottom = new QHBoxLayout;
	bottom->setSpacing(2);
	if (bus < 0) {
		auto *icon = new QLabel(this);
		icon->setPixmap(Icons::icon(Icons::Glyph::Headphones, QColor(0xB0, 0xB8, 0xC0)).pixmap(QSize(18, 18), devicePixelRatioF()));
		phones = new Knob(this);
		phones->setRange(0, 1000); // 0.1 % steps
		phones->setFixedSize(28, 28);
		phones->setValue(int(std::lround(audio->headphonesVolume() * 1000.0f)));
		connect(phones, &QDial::valueChanged, this,
			[this](int v) { audio->setHeadphonesVolume(float(v) / 1000.0f); });
		bottom->addWidget(icon);
		bottom->addWidget(phones);
	} else {
		toMaster = new QPushButton(QStringLiteral("M"), this);
		toMaster->setCheckable(true);
		toMaster->setFocusPolicy(Qt::NoFocus);
		toMaster->setFixedHeight(18);
		connect(toMaster, &QPushButton::clicked, this, [this](bool on) { audio->setBusToMaster(busIndex, on); });
		bottom->addWidget(toMaster);
	}
	layout->addLayout(bottom);

	connect(gear, &QPushButton::clicked, this, &OutputStrip::settingsRequested);
	connect(info, &QPushButton::clicked, this, &OutputStrip::statsRequested);
	connect(mute, &QPushButton::clicked, this, [this](bool on) {
		if (busIndex < 0)
			audio->setMasterMuted(!on);
		else
			audio->setBusMuted(busIndex, !on);
	});
	if (solo)
		connect(solo, &QPushButton::clicked, this, [this](bool on) { audio->setBusSolo(busIndex, on); });
	connect(fader, &FaderMeter::valueChanged, this, [this](float v) {
		if (busIndex < 0)
			audio->setMasterFader(v);
		else
			audio->setBusFader(busIndex, v);
	});

	refresh();
}

void OutputStrip::refresh()
{
	if (busIndex < 0) {
		title->setText(tr("Master"));
		const bool on = !audio->masterMuted();
		mute->setChecked(on);
		mute->setIcon(Icons::icon(on ? Icons::Glyph::Speaker : Icons::Glyph::SpeakerMuted));
		return;
	}
	const AudioEngine::Bus bus = audio->bus(busIndex);
	title->setText(audio->busLabel(busIndex));
	mute->setChecked(!bus.muted);
	mute->setIcon(Icons::icon(!bus.muted ? Icons::Glyph::Speaker : Icons::Glyph::SpeakerMuted));
	solo->setChecked(bus.solo);
	toMaster->setChecked(bus.toMaster);
}

// ---------------------------------------------------------------------------
// AudioMixer

AudioMixer::AudioMixer(Engine *engine_, QWidget *parent) : QWidget(parent), engine(engine_), audio(engine_->audio())
{
	auto *outer = new QVBoxLayout(this);
	outer->setContentsMargins(0, 0, 0, 0);

	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	// Strips wrap to the width and scroll vertically; horizontal only when narrower than one strip.
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	content = new QWidget(scroll);
	content->setStyleSheet("background: #16181D;");
	flow = new FlowLayout(content, 3);
	scroll->setWidget(content);
	outer->addWidget(scroll);

	outputsTab = new SectionTab(tr("OUTPUTS"), content);
	inputsTab = new SectionTab(tr("INPUTS"), content);
	connect(outputsTab, &QPushButton::toggled, this, &AudioMixer::applyVisibility);
	connect(inputsTab, &QPushButton::toggled, this, &AudioMixer::applyVisibility);

	connect(audio, &AudioEngine::configChanged, this, &AudioMixer::onConfigChanged);
	connect(audio, &AudioEngine::inputVisibilityChanged, this, &AudioMixer::applyVisibility);

	rebuildOutputs();
}

void AudioMixer::rebuildOutputs()
{
	for (OutputStrip *s : outputStrips)
		delete s;
	outputStrips.clear();

	busSignature.clear();
	auto addStrip = [this](int bus) {
		auto *strip = new OutputStrip(audio, bus, content);
		connect(strip, &OutputStrip::settingsRequested, this, &AudioMixer::outputSettingsRequested);
		connect(strip, &OutputStrip::statsRequested, this, &AudioMixer::showStats);
		outputStrips.push_back(strip);
	};
	addStrip(-1);
	for (int b = 0; b < AudioEngine::BusCount; b++) {
		const bool enabled = audio->bus(b).enabled;
		busSignature += enabled ? '1' : '0';
		if (enabled)
			addStrip(b);
	}
	busSignature += audio->showAllBusButtons() ? 'a' : '-';
	relayout();
}

void AudioMixer::relayout()
{
	while (QLayoutItem *item = flow->takeAt(0))
		delete item;
	flow->addWidget(outputsTab);
	for (OutputStrip *s : outputStrips)
		flow->addWidget(s);
	flow->addWidget(inputsTab);
	for (Input *in : order)
		flow->addWidget(inputStrips[in]);
	applyVisibility();
}

void AudioMixer::applyVisibility()
{
	for (OutputStrip *s : outputStrips)
		s->setVisible(outputsTab->isChecked());
	for (auto &[input, strip] : inputStrips)
		strip->setVisible(inputsTab->isChecked() && audio->visibleInMixer(input->source));
	flow->invalidate();
	content->updateGeometry();
}

void AudioMixer::addInput(Input *input)
{
	if (inputStrips.count(input))
		return;
	auto *strip = new InputStrip(engine, input, content);
	connect(strip, &InputStrip::settingsRequested, this, &AudioMixer::inputSettingsRequested);
	inputStrips[input] = strip;
	order.push_back(input);
	relayout();
}

void AudioMixer::removeInput(Input *input)
{
	auto it = inputStrips.find(input);
	if (it == inputStrips.end())
		return;
	flow->removeWidget(it->second);
	it->second->hide();
	it->second->inputGone();
	it->second->deleteLater();
	inputStrips.erase(it);
	order.erase(std::remove(order.begin(), order.end(), input), order.end());
}

void AudioMixer::onConfigChanged()
{
	QString signature;
	for (int b = 0; b < AudioEngine::BusCount; b++)
		signature += audio->bus(b).enabled ? '1' : '0';
	signature += audio->showAllBusButtons() ? 'a' : '-';

	if (signature != busSignature) {
		rebuildOutputs();
		for (auto &[input, strip] : inputStrips)
			strip->rebuildBusButtons();
	}
	refresh();
}

void AudioMixer::refresh()
{
	for (OutputStrip *s : outputStrips)
		s->refresh();
	for (auto &[input, strip] : inputStrips)
		strip->refresh();
}

void AudioMixer::showStats()
{
	showAudioStats(engine, this);
}
