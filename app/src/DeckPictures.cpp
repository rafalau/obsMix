#include "DeckPictures.hpp"

#include <util/platform.h>

#include <QBuffer>
#include <QImage>
#include <QPainter>

#include <algorithm>
#include <cstring>

namespace {
constexpr uint64_t Interval = 250000000; // ns: about 4 pictures a second
}

struct DeckPictures::Slot {
	QString key;
	OBSWeakSource source;
	Tally tally = Idle;
	gs_texrender_t *texrender = nullptr;
	gs_stagesurf_t *stage = nullptr;
	bool staged = false;

	~Slot() // graphics thread (or inside obs_enter_graphics)
	{
		gs_texrender_destroy(texrender);
		gs_stagesurface_destroy(stage);
	}
};

DeckPictures::DeckPictures()
{
	worker = std::thread([this] { work(); });
}

DeckPictures::~DeckPictures()
{
	if (registered && obs_initialized())
		obs_remove_main_rendered_callback(&DeckPictures::rendered, this); // waits for a running one
	{
		std::lock_guard<std::mutex> lock(mutex);
		quit = true;
	}
	wake.notify_all();
	if (worker.joinable())
		worker.join();
	if (!items.empty() && obs_initialized()) {
		obs_enter_graphics();
		items.clear();
		obs_leave_graphics();
	}
}

void DeckPictures::setWanted(const QVector<Wanted> &list)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		const bool same = list.size() == wanted.size() &&
				  std::equal(list.begin(), list.end(), wanted.begin(), [](const Wanted &a, const Wanted &b) {
					  return a.key == b.key && a.tally == b.tally && a.source == b.source;
				  });
		if (same)
			return;
		wanted = list;
		wantedChanged = true;
		// Pictures of inputs no longer wanted are dropped.
		for (auto it = pictures.begin(); it != pictures.end();) {
			const bool keep = std::any_of(list.begin(), list.end(), [&](const Wanted &w) { return w.key == it.key(); });
			it = keep ? std::next(it) : pictures.erase(it);
		}
	}
	// Only while some key wants a picture: nothing at all is done on the graphics thread otherwise.
	if (!list.isEmpty() && !registered) {
		obs_add_main_rendered_callback(&DeckPictures::rendered, this);
		registered = true;
	} else if (list.isEmpty() && registered) {
		obs_remove_main_rendered_callback(&DeckPictures::rendered, this);
		registered = false;
		obs_enter_graphics();
		items.clear();
		obs_leave_graphics();
	}
}

QByteArray DeckPictures::picture(const QString &key, quint64 *serial) const
{
	lastAsked = os_gettime_ns();
	std::lock_guard<std::mutex> lock(mutex);
	const auto it = pictures.constFind(key);
	if (it == pictures.constEnd())
		return {};
	if (serial)
		*serial = it->serial;
	return it->jpeg;
}

quint64 DeckPictures::made() const
{
	std::lock_guard<std::mutex> lock(mutex);
	return count;
}

void DeckPictures::rendered(void *param)
{
	static_cast<DeckPictures *>(param)->capture();
}

// Graphics thread, after the main picture (once per video mix: the time decides, not the call).
void DeckPictures::capture()
{
	const uint64_t now = os_gettime_ns();
	if (now - lastCapture < Interval || now - lastAsked > 3000000000ull)
		return; // not yet, or no Stream Deck asking (plugin closed): nothing done
	lastCapture = now;

	std::unique_lock<std::mutex> lock(mutex, std::try_to_lock);
	if (!lock.owns_lock())
		return; // the UI thread is changing the list: next time
	if (wantedChanged) {
		wantedChanged = false;
		std::vector<std::unique_ptr<Slot>> next;
		for (const Wanted &w : wanted) {
			auto same = std::find_if(items.begin(), items.end(), [&](const auto &s) { return s && s->key == w.key; });
			std::unique_ptr<Slot> slot = same != items.end() ? std::move(*same) : std::make_unique<Slot>();
			slot->key = w.key;
			slot->source = w.source;
			slot->tally = w.tally;
			next.push_back(std::move(slot));
		}
		items = std::move(next); // the ones left over are destroyed here, in the graphics thread
	}

	// Last pass's copies reached the CPU by now: to the worker (the newest replaces one not taken yet).
	bool handed = false;
	for (auto &slot : items) {
		if (!slot->staged)
			continue;
		slot->staged = false;
		uint8_t *data = nullptr;
		uint32_t lineSize = 0;
		if (!gs_stagesurface_map(slot->stage, &data, &lineSize))
			continue;
		Frame frame{slot->key, slot->tally, std::vector<uint8_t>(size_t(Size) * Size * 4)};
		for (int y = 0; y < Size; y++)
			std::memcpy(frame.rgba.data() + size_t(y) * Size * 4, data + size_t(y) * lineSize, size_t(Size) * 4);
		gs_stagesurface_unmap(slot->stage);
		pending.erase(std::remove_if(pending.begin(), pending.end(), [&](const Frame &f) { return f.key == frame.key; }),
			      pending.end());
		pending.push_back(std::move(frame));
		handed = true;
	}
	lock.unlock();
	if (handed)
		wake.notify_one();

	// This pass: each input small, fitted in the square, black around.
	for (auto &slot : items) {
		OBSSourceAutoRelease source = obs_weak_source_get_source(slot->source);
		const uint32_t sw = source ? obs_source_get_width(source) : 0, sh = source ? obs_source_get_height(source) : 0;
		if (!sw || !sh)
			continue;
		if (!slot->texrender)
			slot->texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		if (!slot->stage)
			slot->stage = gs_stagesurface_create(Size, Size, GS_RGBA);
		if (!slot->texrender || !slot->stage)
			continue;
		const double scale = std::min(double(Size) / sw, double(Size) / sh);
		const int dw = std::max(1, int(sw * scale)), dh = std::max(1, int(sh * scale));
		gs_texrender_reset(slot->texrender);
		if (!gs_texrender_begin(slot->texrender, Size, Size))
			continue;
		vec4 black;
		vec4_set(&black, 0.0f, 0.0f, 0.0f, 1.0f);
		gs_clear(GS_CLEAR_COLOR, &black, 0.0f, 0);
		gs_viewport_push();
		gs_set_viewport((Size - dw) / 2, (Size - dh) / 2, dw, dh);
		gs_ortho(0.0f, float(sw), 0.0f, float(sh), -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		obs_source_video_render(source);
		gs_blend_state_pop();
		gs_viewport_pop();
		gs_texrender_end(slot->texrender);
		gs_stage_texture(slot->stage, gs_texrender_get_texture(slot->texrender));
		slot->staged = true;
	}
}

// Worker: the tally border and the JPEG.
void DeckPictures::work()
{
	for (;;) {
		std::vector<Frame> mine;
		{
			std::unique_lock<std::mutex> lock(mutex);
			wake.wait(lock, [this] { return quit || !pending.empty(); });
			if (quit)
				return;
			mine.swap(pending);
		}
		for (Frame &f : mine) {
			QImage img(f.rgba.data(), Size, Size, Size * 4, QImage::Format_RGBA8888);
			QImage picture = img.convertToFormat(QImage::Format_RGB888);
			if (f.tally != Idle) {
				QPainter p(&picture);
				const int w = 10;
				p.setPen(QPen(f.tally == Program ? QColor(230, 20, 20) : QColor(20, 190, 60), w));
				p.setBrush(Qt::NoBrush);
				p.drawRect(QRect(w / 2, w / 2, Size - w, Size - w));
			}
			QByteArray jpeg;
			QBuffer buffer(&jpeg);
			buffer.open(QIODevice::WriteOnly);
			picture.save(&buffer, "JPG", 80);
			std::lock_guard<std::mutex> lock(mutex);
			// Only if still wanted (setWanted drops the others).
			if (!std::any_of(wanted.begin(), wanted.end(), [&](const Wanted &w) { return w.key == f.key; }))
				continue;
			Picture &stored = pictures[f.key];
			stored.jpeg = jpeg.toBase64();
			stored.serial = ++count;
		}
	}
}
