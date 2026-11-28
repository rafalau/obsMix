#include "CaptionSource.hpp"

#include <obs-module.h>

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
	QString drawnText;             // in `texture`
	uint32_t drawnCx = 0, drawnCy = 0;
	gs_texture_t *texture = nullptr;
	uint32_t textureCx = 0, textureCy = 0;
};

struct CaptionData {
	std::shared_ptr<State> state = std::make_shared<State>();
};

// The box: white bold text on a dark, slightly see-through rounded box, sized to the text.
// Straight (not premultiplied) alpha: the texture is sampled as sRGB and blended in linear light.
QImage drawCaption(const QString &text, uint32_t cx, uint32_t cy)
{
	const double pixels = std::max(12.0, cy * 0.042); // 45 px at 1080
	QFont font;
	font.setFamilies({QStringLiteral("Roboto"), QStringLiteral("Arial"), QStringLiteral("Helvetica"),
			  QStringLiteral("Liberation Sans"), QStringLiteral("DejaVu Sans")});
	font.setWeight(QFont::Bold);
	font.setPixelSize(int(std::lround(pixels)));
	const QFontMetricsF fm(font);
	const double padX = pixels * 0.8, padY = pixels * 0.32;
	const double room = cx * 0.9 - 2 * padX;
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
		uint32_t cx, cy;
		{
			std::unique_lock<std::mutex> lock(state->mutex);
			state->wake.wait(lock, [&] {
				return !state->alive || state->text != state->drawnText || state->cx != state->drawnCx ||
				       state->cy != state->drawnCy;
			});
			if (!state->alive)
				break;
			text = state->text;
			cx = state->cx;
			cy = state->cy;
		}
		const QImage image = text.isEmpty() ? QImage() : drawCaption(text, cx, cy);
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
			state->drawnCx = cx;
			state->drawnCy = cy;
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

// A new output format: the box is drawn again for it.
void captionTick(void *data, float)
{
	State *state = static_cast<CaptionData *>(data)->state.get();
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi) || !ovi.base_width || !ovi.base_height)
		return;
	bool changed = false;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		changed = state->cx != ovi.base_width || state->cy != ovi.base_height;
		state->cx = ovi.base_width;
		state->cy = ovi.base_height;
	}
	if (changed)
		state->wake.notify_one();
}

void captionRender(void *data, gs_effect_t *)
{
	State *state = static_cast<CaptionData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex); // the worker holds it only to swap the texture
	if (!state->texture || state->drawnCx != state->cx || state->drawnCy != state->cy)
		return;
	const float x = std::floor((float(state->cx) - float(state->textureCx)) / 2.0f);
	const float y = std::floor(float(state->cy) - float(state->cy) * 0.05f - float(state->textureCy));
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

void CaptionSource::waitForWorkers()
{
	for (int i = 0; i < 300 && activeWorkers > 0; i++)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
}
