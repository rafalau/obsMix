#include "LevelMeter.hpp"

#include <QPainter>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <vector>

namespace {

constexpr float Floor = -60.0f;        // dBFS at the bottom
constexpr float FallPerTick = 1.2f;    // dB per 50 ms: about 24 dB a second, like a meter's ballistics
constexpr int IntervalMs = 50;

// One timer for every meter (a window may have dozens of inputs).
struct Ticker {
	QTimer timer;
	std::vector<LevelMeter *> meters;
	std::function<void(LevelMeter *)> tick;
};

Ticker &ticker()
{
	static Ticker *t = [] {
		auto *t = new Ticker;
		t->timer.setInterval(IntervalMs);
		QObject::connect(&t->timer, &QTimer::timeout, [t] {
			for (LevelMeter *m : std::vector<LevelMeter *>(t->meters))
				t->tick(m);
		});
		return t;
	}();
	return *t;
}

float position(float db) // 0 (floor) .. 1 (0 dBFS)
{
	return std::clamp((db - Floor) / -Floor, 0.0f, 1.0f);
}

} // namespace

LevelMeter::LevelMeter(QWidget *parent) : QWidget(parent)
{
	setAttribute(Qt::WA_OpaquePaintEvent, false);
	Ticker &t = ticker();
	if (!t.tick)
		t.tick = [](LevelMeter *m) { m->tick(); };
	t.meters.push_back(this);
	if (!t.timer.isActive())
		t.timer.start();
}

LevelMeter::~LevelMeter()
{
	Ticker &t = ticker();
	t.meters.erase(std::remove(t.meters.begin(), t.meters.end(), this), t.meters.end());
	if (t.meters.empty())
		t.timer.stop();
}

void LevelMeter::setSource(Source s)
{
	source = std::move(s);
}

void LevelMeter::setDimmed(bool on)
{
	if (dimmed == on)
		return;
	dimmed = on;
	update();
}

void LevelMeter::tick()
{
	if (!isVisible())
		return;
	float level[2] = {-100.0f, -100.0f};
	if (source) {
		const auto [l, r] = source();
		level[0] = l;
		level[1] = r;
	}
	bool changed = false;
	for (int i = 0; i < 2; i++) {
		// Up at once, down slowly; nothing drawn when it would not move a pixel.
		const float next = level[i] >= shown[i] ? level[i] : std::max(level[i], shown[i] - FallPerTick);
		const int length = std::max(width(), height());
		const int before = int(position(shown[i]) * length), after = int(position(next) * length);
		shown[i] = next;
		changed = changed || before != after;
	}
	if (changed)
		update();
}

void LevelMeter::setBackground(const QColor &colour)
{
	background = colour;
	setAttribute(Qt::WA_OpaquePaintEvent, colour.isValid());
	update();
}

void LevelMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	if (background.isValid())
		p.fillRect(rect(), background); // every pixel each time: nothing of an older picture stays
	// Standing (taller than wide): bars fill upwards, left and right side by side. Lying (wider than tall,
	// under an input's picture): bars fill rightwards, left above right.
	const bool lying = width() > height();
	const int length = lying ? width() : height();
	const int thickness = lying ? height() : width();
	const int gap = thickness >= 8 ? 2 : 1;
	const int barThickness = std::max(1, (thickness - gap) / 2);
	const int yellowAt = int(position(-18.0f) * length), redAt = int(position(-6.0f) * length);
	for (int i = 0; i < 2; i++) {
		const int across = i * (barThickness + gap);
		// A piece of bar from `from` to `to` along its length (0 = silence end).
		auto rect = [&](int from, int to) {
			return lying ? QRect(from, across, to - from, barThickness)
				     : QRect(across, length - to, barThickness, to - from);
		};
		p.fillRect(rect(0, length), QColor(0, 0, 0, 140)); // the empty track
		const int lit = int(position(shown[i]) * length);
		if (lit <= 0)
			continue;
		// Green to -18, yellow to -6, red above (dBFS), as the levels of a mix are read.
		auto fill = [&](int from, int to, const QColor &colour) {
			to = std::min(to, lit);
			if (to > from)
				p.fillRect(rect(from, to), colour);
		};
		if (dimmed) {
			fill(0, length, QColor(0x80, 0x88, 0x90));
		} else {
			fill(0, yellowAt, QColor(0x2E, 0xCC, 0x40));
			fill(yellowAt, redAt, QColor(0xF2, 0xC2, 0x1B));
			fill(redAt, length, QColor(0xE8, 0x2A, 0x2A));
		}
	}
}
