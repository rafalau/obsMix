#include "PtzView.hpp"

#include <obs-module.h>
#include <obs.hpp>

#include <QByteArray>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>

namespace {

// Shared with the decoding thread, which may outlive the source.
struct Decoded {
	std::mutex mutex;
	QImage image;
	bool ready = false;
};

struct View {
	std::mutex mutex; // camera, capture request
	OBSWeakSourceAutoRelease camera;
	std::function<void(const QImage &)> captureDone;
	bool captureWanted = false;
	std::atomic<bool> live{false};
	std::atomic<uint32_t> cx{1920}, cy{1080};
	std::shared_ptr<Decoded> decoded = std::make_shared<Decoded>();
	QByteArray snapshotText; // the one decoded last (UI thread: update)

	// Graphics thread only.
	gs_texture_t *loaded = nullptr;     // a saved picture, decoded
	gs_texrender_t *taken = nullptr;    // a picture taken now (shown instead of `loaded`)
	gs_stagesurf_t *stage = nullptr;    // `taken`, on its way to the CPU
	std::function<void(const QImage &)> stageDone;
	uint32_t stageCx = 0, stageCy = 0;
};

constexpr uint32_t SnapshotWidth = 640;

obs_source_t *cameraOf(View *v)
{
	std::lock_guard<std::mutex> lock(v->mutex);
	return v->camera ? obs_weak_source_get_source(v->camera) : nullptr;
}

const char *viewName(void *)
{
	return "obsMix PTZ view";
}

void viewUpdate(void *data, obs_data_t *settings)
{
	auto *v = static_cast<View *>(data);
	const QByteArray text = obs_data_get_string(settings, "ptz_snapshot");
	if (text == v->snapshotText)
		return;
	v->snapshotText = text;
	if (text.isEmpty())
		return;
	// Decoding a JPEG is never done on the UI or graphics thread.
	std::thread([decoded = v->decoded, text] {
		QImage image = QImage::fromData(QByteArray::fromBase64(text), "JPG");
		if (image.isNull())
			return;
		image = image.convertToFormat(QImage::Format_RGBA8888);
		std::lock_guard<std::mutex> lock(decoded->mutex);
		decoded->image = std::move(image);
		decoded->ready = true;
	}).detach();
}

void *viewCreate(obs_data_t *settings, obs_source_t *)
{
	auto *v = new View;
	viewUpdate(v, settings);
	return v;
}

void viewDestroy(void *data)
{
	auto *v = static_cast<View *>(data);
	obs_enter_graphics();
	gs_texture_destroy(v->loaded);
	gs_texrender_destroy(v->taken);
	gs_stagesurface_destroy(v->stage);
	obs_leave_graphics();
	delete v;
}

uint32_t viewWidth(void *data)
{
	return static_cast<View *>(data)->cx;
}

uint32_t viewHeight(void *data)
{
	return static_cast<View *>(data)->cy;
}

void drawTexture(gs_texture_t *texture, uint32_t cx, uint32_t cy)
{
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), texture);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(texture, 0, cx, cy);
}

// The picture taken last frame reaches the CPU now (no waiting for the GPU in the same frame).
void finishReadback(View *v)
{
	if (!v->stage)
		return;
	QImage image;
	uint8_t *bits = nullptr;
	uint32_t lineSize = 0;
	if (gs_stagesurface_map(v->stage, &bits, &lineSize)) {
		image = QImage(int(v->stageCx), int(v->stageCy), QImage::Format_RGBA8888);
		for (uint32_t y = 0; y < v->stageCy; y++)
			memcpy(image.scanLine(int(y)), bits + size_t(y) * lineSize, size_t(v->stageCx) * 4);
		gs_stagesurface_unmap(v->stage);
		image = image.convertToFormat(QImage::Format_RGB888); // a camera picture: no transparency
	}
	gs_stagesurface_destroy(v->stage);
	v->stage = nullptr;
	auto done = std::move(v->stageDone);
	v->stageDone = nullptr;
	if (done)
		done(image);
}

void takePicture(View *v, obs_source_t *camera, std::function<void(const QImage &)> done)
{
	const uint32_t w = camera ? obs_source_get_width(camera) : 0, h = camera ? obs_source_get_height(camera) : 0;
	if (!w || !h) {
		done({});
		return;
	}
	const uint32_t tw = SnapshotWidth, th = std::max<uint32_t>(2, SnapshotWidth * h / w);
	gs_texrender_t *render = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	if (!gs_texrender_begin(render, tw, th)) {
		gs_texrender_destroy(render);
		done({});
		return;
	}
	vec4 clear;
	vec4_zero(&clear);
	gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
	gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	obs_source_video_render(camera);
	gs_blend_state_pop();
	gs_texrender_end(render);

	gs_texrender_destroy(v->taken);
	v->taken = render;
	gs_stagesurface_destroy(v->stage);
	v->stage = gs_stagesurface_create(tw, th, GS_RGBA);
	v->stageCx = tw;
	v->stageCy = th;
	gs_stage_texture(v->stage, gs_texrender_get_texture(render));
	v->stageDone = std::move(done);
}

void uploadDecoded(View *v)
{
	std::lock_guard<std::mutex> lock(v->decoded->mutex);
	if (!v->decoded->ready)
		return;
	const QImage &img = v->decoded->image;
	const uint8_t *bits = img.constBits();
	gs_texture_destroy(v->loaded);
	v->loaded = gs_texture_create(uint32_t(img.width()), uint32_t(img.height()), GS_RGBA, 1, &bits, 0);
	gs_texrender_destroy(v->taken); // the saved picture is the newer one
	v->taken = nullptr;
	v->decoded->ready = false;
	v->decoded->image = QImage();
}

void viewTick(void *data, float)
{
	auto *v = static_cast<View *>(data);
	OBSSourceAutoRelease camera = cameraOf(v);
	if (camera) {
		const uint32_t w = obs_source_get_width(camera), h = obs_source_get_height(camera);
		if (w && h) {
			v->cx = w;
			v->cy = h;
		}
	}
	bool upload;
	{
		std::lock_guard<std::mutex> lock(v->decoded->mutex);
		upload = v->decoded->ready;
	}
	std::function<void(const QImage &)> capture;
	{
		std::lock_guard<std::mutex> lock(v->mutex);
		if (v->captureWanted) {
			capture = std::move(v->captureDone);
			v->captureDone = nullptr;
			v->captureWanted = false;
		}
	}
	if (!upload && !capture && !v->stage)
		return;
	// Here (the graphics thread, once per frame), not in video_render: a view nobody draws (tile
	// hidden) still takes its picture.
	obs_enter_graphics();
	if (upload)
		uploadDecoded(v);
	finishReadback(v);
	if (capture)
		takePicture(v, camera, std::move(capture));
	obs_leave_graphics();
}

void viewRender(void *data, gs_effect_t *)
{
	auto *v = static_cast<View *>(data);
	if (v->live) {
		OBSSourceAutoRelease camera = cameraOf(v);
		if (camera) {
			obs_source_video_render(camera);
			return;
		}
	}
	gs_texture_t *texture = v->taken ? gs_texrender_get_texture(v->taken) : v->loaded;
	if (texture)
		drawTexture(texture, v->cx, v->cy);
}

View *viewOf(obs_source_t *source)
{
	if (!source || qstrcmp(obs_source_get_unversioned_id(source), PtzView::SourceId) != 0)
		return nullptr;
	return static_cast<View *>(obs_obj_get_data(source));
}

} // namespace

void PtzView::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
	info.get_name = viewName;
	info.create = viewCreate;
	info.destroy = viewDestroy;
	info.update = viewUpdate;
	info.get_width = viewWidth;
	info.get_height = viewHeight;
	info.video_tick = viewTick;
	info.video_render = viewRender;
	obs_register_source(&info);
}

void PtzView::setCamera(obs_source_t *view, obs_source_t *camera)
{
	if (View *v = viewOf(view)) {
		std::lock_guard<std::mutex> lock(v->mutex);
		v->camera = camera ? obs_source_get_weak_source(camera) : nullptr;
	}
}

void PtzView::setLive(obs_source_t *view, bool live)
{
	if (View *v = viewOf(view))
		v->live = live;
}

void PtzView::capture(obs_source_t *view, std::function<void(const QImage &)> done)
{
	View *v = viewOf(view);
	if (!v) {
		done({});
		return;
	}
	std::lock_guard<std::mutex> lock(v->mutex);
	if (v->captureDone)
		v->captureDone({}); // replaced by this one
	v->captureDone = std::move(done);
	v->captureWanted = true;
}
