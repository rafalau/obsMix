#include "CaptionSource.hpp"

#include <obs-module.h>
#include <obs.hpp>

#include <QFont>
#include <QFontMetricsF>
#include <QImage>
#include <QPainter>
#include <QString>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

namespace {

std::atomic<int> activeWorkers{0};

// Shared by the source and its worker thread (which may outlive the source for a moment).
struct State {
	std::mutex mutex;
	std::condition_variable wake;
	bool alive = true;
	uint32_t cx = 1920, cy = 1080; // the output
	QString text;                  // wanted
	// Where the caption goes: the bottom of this box (output pixels). Without an anchor the whole
	// output; with one, the part of the anchor's box the picture fills (it keeps its aspect).
	bool anchored = false;
	double anchorX = 0, anchorY = 0, anchorW = 0, anchorH = 0; // the box's centre and size
	OBSWeakSourceAutoRelease anchorPicture;
	double rx = 0, ry = 0, rw = 1920, rh = 1080; // the box now (video thread)
	int wantPx = 0, wantMaxW = 0;  // the text size and the widest box for it
	QString drawnText;             // in `texture`
	int drawnPx = 0, drawnMaxW = 0;
	gs_texture_t *texture = nullptr;
	uint32_t textureCx = 0, textureCy = 0;
};

// The text size for a box: 8 % of its height, between 2.2 % and 4.2 % of the output's (45 px at
// 1080 for the whole output, still readable in a small picture-in-picture).
int captionPixels(double boxHeight, uint32_t cy)
{
	return int(std::lround(std::clamp(boxHeight * 0.08, cy * 0.022, cy * 0.042)));
}

struct CaptionData {
	std::shared_ptr<State> state = std::make_shared<State>();
};

// The box: white bold text on a dark, slightly see-through rounded box, sized to the text.
// Straight (not premultiplied) alpha: the texture is sampled as sRGB and blended in linear light.
QImage drawCaption(const QString &text, int fontPx, int maxWidth)
{
	const double pixels = std::max(10, fontPx);
	QFont font;
	font.setFamilies({QStringLiteral("Roboto"), QStringLiteral("Arial"), QStringLiteral("Helvetica"),
			  QStringLiteral("Liberation Sans"), QStringLiteral("DejaVu Sans")});
	font.setWeight(QFont::Bold);
	font.setPixelSize(int(std::lround(pixels)));
	const QFontMetricsF fm(font);
	const double padX = pixels * 0.8, padY = pixels * 0.32;
	const double room = std::max(pixels, maxWidth - 2 * padX);
	const QString shown = fm.elidedText(text, Qt::ElideRight, room);
	const double w = std::ceil(fm.horizontalAdvance(shown) + 2 * padX);
	const double h = std::ceil(fm.height() + 2 * padY);
	QImage image(int(w), int(h), QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	p.setPen(Qt::NoPen);
	// Blended in linear light, a see-through box looks much lighter than its alpha says: 240 here
	// shows about like 200 would in a paint program (a dark box, the picture barely behind it).
	p.setBrush(QColor(0x10, 0x14, 0x18, 240));
	const double radius = h * 0.3;
	p.drawRoundedRect(QRectF(0, 0, w, h), radius, radius);
	p.setFont(font);
	p.setPen(Qt::white);
	p.drawText(QRectF(0, 0, w, h), Qt::AlignCenter, shown);
	p.end();
	return image.convertToFormat(QImage::Format_RGBA8888);
}

void work(std::shared_ptr<State> state)
{
	for (;;) {
		QString text;
		int px, maxW;
		{
			std::unique_lock<std::mutex> lock(state->mutex);
			state->wake.wait(lock, [&] {
				return !state->alive || (state->wantPx > 0 && (state->text != state->drawnText || state->wantPx != state->drawnPx ||
									       state->wantMaxW != state->drawnMaxW));
			});
			if (!state->alive)
				break;
			text = state->text;
			px = state->wantPx;
			maxW = state->wantMaxW;
		}
		const QImage image = text.isEmpty() ? QImage() : drawCaption(text, px, maxW);
		gs_texture_t *texture = nullptr;
		if (!image.isNull()) {
			const uint8_t *bits = image.constBits();
			obs_enter_graphics();
			texture = gs_texture_create(uint32_t(image.width()), uint32_t(image.height()), GS_RGBA, 1, &bits, 0);
			obs_leave_graphics();
		}
		gs_texture_t *drop = nullptr;
		{
			std::lock_guard<std::mutex> lock(state->mutex);
			drop = state->texture;
			state->texture = texture;
			state->textureCx = uint32_t(image.width());
			state->textureCy = uint32_t(image.height());
			state->drawnText = text;
			state->drawnPx = px;
			state->drawnMaxW = maxW;
		}
		if (drop) {
			obs_enter_graphics();
			gs_texture_destroy(drop);
			obs_leave_graphics();
		}
	}
	gs_texture_t *drop = nullptr;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		drop = state->texture;
		state->texture = nullptr;
	}
	if (drop) {
		obs_enter_graphics();
		gs_texture_destroy(drop);
		obs_leave_graphics();
	}
	activeWorkers--;
}

const char *captionName(void *)
{
	return "obsMix Caption";
}

void captionUpdate(void *data, obs_data_t *settings)
{
	State *state = static_cast<CaptionData *>(data)->state.get();
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		state->text = QString::fromUtf8(obs_data_get_string(settings, "text")).simplified();
	}
	state->wake.notify_one();
}

void *captionCreate(obs_data_t *settings, obs_source_t *)
{
	auto *caption = new CaptionData;
	obs_video_info ovi;
	if (obs_get_video_info(&ovi) && ovi.base_width && ovi.base_height) {
		caption->state->cx = ovi.base_width;
		caption->state->cy = ovi.base_height;
	}
	activeWorkers++;
	std::thread(work, caption->state).detach();
	captionUpdate(caption, settings);
	return caption;
}

void captionDestroy(void *data)
{
	auto *caption = static_cast<CaptionData *>(data);
	{
		std::lock_guard<std::mutex> lock(caption->state->mutex);
		caption->state->alive = false;
	}
	caption->state->wake.notify_one();
	delete caption; // the worker keeps the state and frees the texture
}

uint32_t captionWidth(void *data)
{
	State *state = static_cast<CaptionData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->cx;
}

uint32_t captionHeight(void *data)
{
	State *state = static_cast<CaptionData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->cy;
}

// Where the box is this frame (the output format or the picture's size may change): a new text
// size or width draws the caption again.
void captionTick(void *data, float)
{
	State *state = static_cast<CaptionData *>(data)->state.get();
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi) || !ovi.base_width || !ovi.base_height)
		return;
	OBSWeakSource weak;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		weak = state->anchorPicture.Get();
	}
	// The picture's aspect (outside the lock: a source call).
	double aspect = 0;
	if (OBSSourceAutoRelease picture = obs_weak_source_get_source(weak)) {
		const uint32_t w = obs_source_get_width(picture), h = obs_source_get_height(picture);
		if (w && h)
			aspect = double(w) / double(h);
	}
	bool changed = false;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		state->cx = ovi.base_width;
		state->cy = ovi.base_height;
		if (state->anchored) {
			double w = state->anchorW, h = state->anchorH;
			if (aspect > 0 && w > 0 && h > 0) {
				if (w / h > aspect)
					w = h * aspect;
				else
					h = w / aspect;
			}
			state->rx = state->anchorX - w / 2;
			state->ry = state->anchorY - h / 2;
			state->rw = w;
			state->rh = h;
		} else {
			state->rx = state->ry = 0;
			state->rw = state->cx;
			state->rh = state->cy;
		}
		// A layer's caption a little smaller (the user, 2026-11-28): it labels one picture of several.
		const int px = int(std::lround(captionPixels(state->rh, state->cy) * (state->anchored ? 0.8 : 1.0)));
		const int maxW = int(std::lround(std::max(1.0, state->rw * 0.9)));
		changed = px != state->wantPx || maxW != state->wantMaxW;
		state->wantPx = px;
		state->wantMaxW = maxW;
	}
	if (changed)
		state->wake.notify_one();
}

void captionRender(void *data, gs_effect_t *)
{
	State *state = static_cast<CaptionData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex); // the worker holds it only to swap the texture
	if (!state->texture || state->drawnPx != state->wantPx || state->rh < state->textureCy)
		return; // being drawn again for a new size, or no room for it
	const float x = float(std::floor(state->rx + (state->rw - state->textureCx) / 2.0));
	const float y = float(std::floor(state->ry + state->rh - state->rh * 0.05 - state->textureCy));
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	const bool srgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), state->texture);
	gs_matrix_push();
	gs_matrix_translate3f(x, y, 0.0f);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(state->texture, 0, state->textureCx, state->textureCy);
	gs_matrix_pop();
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(srgb);
}

} // namespace

void CaptionSource::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
	info.get_name = captionName;
	info.create = captionCreate;
	info.destroy = captionDestroy;
	info.update = captionUpdate;
	info.get_width = captionWidth;
	info.get_height = captionHeight;
	info.video_tick = captionTick;
	info.video_render = captionRender;
	obs_register_source(&info);
}

void CaptionSource::setAnchor(obs_source_t *caption, double centreX, double centreY, double width, double height,
			      obs_source_t *picture)
{
	if (!caption || qstrcmp(obs_source_get_unversioned_id(caption), SourceId) != 0)
		return;
	State *state = static_cast<CaptionData *>(obs_obj_get_data(caption))->state.get();
	OBSWeakSourceAutoRelease weak = picture ? obs_source_get_weak_source(picture) : nullptr;
	std::lock_guard<std::mutex> lock(state->mutex);
	state->anchored = true;
	state->anchorX = centreX;
	state->anchorY = centreY;
	state->anchorW = width;
	state->anchorH = height;
	state->anchorPicture = std::move(weak);
}

void CaptionSource::waitForWorkers()
{
	for (int i = 0; i < 300 && activeWorkers > 0; i++)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
}
