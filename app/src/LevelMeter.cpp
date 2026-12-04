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
		const int before = int(position(shown[i]) * height()), after = int(position(next) * height());
		shown[i] = next;
		changed = changed || before != after;
	}
	if (changed)
		update();
}

void LevelMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	const int h = height();
	const int gap = width() >= 8 ? 2 : 1;
	const int barWidth = std::max(1, (width() - gap) / 2);
	for (int i = 0; i < 2; i++) {
		const QRect bar(i * (barWidth + gap), 0, barWidth, h);
		p.fillRect(bar, QColor(0, 0, 0, 90)); // the empty track, barely there
		const int lit = int(position(shown[i]) * h);
		if (lit <= 0)
			continue;
		// Green to -18, yellow to -6, red above (dBFS), as the levels of a mix are read.
		const int yellowAt = h - int(position(-18.0f) * h), redAt = h - int(position(-6.0f) * h);
		const int top = h - lit;
		auto fill = [&](int from, int to, const QColor &colour) {
			from = std::max(from, top);
			if (to > from)
				p.fillRect(QRect(bar.x(), from, bar.width(), to - from), colour);
		};
		if (dimmed) {
			fill(0, h, QColor(0x80, 0x88, 0x90));
		} else {
			fill(yellowAt, h, QColor(0x2E, 0xCC, 0x40));
			fill(redAt, yellowAt, QColor(0xF2, 0xC2, 0x1B));
			fill(0, redAt, QColor(0xE8, 0x2A, 0x2A));
		}
	}
}
