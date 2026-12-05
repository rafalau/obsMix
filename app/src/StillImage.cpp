#include "StillImage.hpp"

#include <obs-module.h>

#include <QImage>
#include <QImageIOHandler>
#include <QImageReader>
#include <QPainter>

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

std::atomic<int> activeLoaders{0};

// Shared with the loader threads, which may outlive the source.
struct State {
	std::mutex mutex;
	gs_texture_t *texture = nullptr; // guarded by mutex; created/destroyed on the video thread
	QImage pending;			 // decoded, waiting for the video thread to upload it
	QString pendingPath;
	uint64_t pendingGeneration = 0;
	uint32_t cx = 0, cy = 0;
	QString shown;
	QString requested;
	int fit = 0; // StillImage::Fit of the file asked for
	std::atomic<uint64_t> generation{0};
	std::atomic<bool> alive{true};
	uint32_t maxCx = 1920, maxCy = 1080;
};

struct Still {
	std::shared_ptr<State> state = std::make_shared<State>();
};

// The GPU work is done on the video thread itself, in a render callback: entering obs graphics
// from another thread makes the OpenGL context current there and back, and the video thread paid
// for that switch (Linux: ~1.5 lost frames per picture at 60 fps, even with the picture off
// screen). One upload per frame (1-8 ms for a 1080p picture).
std::mutex queueMutex;
std::vector<std::weak_ptr<State>> uploads; // guarded by queueMutex
std::vector<gs_texture_t *> graveyard;	   // likewise: textures to destroy
std::atomic<bool> renderCallback{false};   // the callback is running (not at start-up / shutdown)

void destroyTexture(gs_texture_t *texture)
{
	if (!texture)
		return;
	if (renderCallback) {
		std::lock_guard<std::mutex> lock(queueMutex);
		graveyard.push_back(texture);
		return;
	}
	obs_enter_graphics();
	gs_texture_destroy(texture);
	obs_leave_graphics();
}

// Puts a new texture in place (or drops it when another file was asked for meanwhile); returns
// the texture to destroy.
gs_texture_t *swapIn(State *state, gs_texture_t *texture, const QImage &image, const QString &path, uint64_t generation)
{
	std::lock_guard<std::mutex> lock(state->mutex);
	if (state->generation != generation || !state->alive)
		return texture;
	gs_texture_t *old = state->texture;
	state->texture = texture;
	state->cx = texture ? uint32_t(image.width()) : 0;
	state->cy = texture ? uint32_t(image.height()) : 0;
	state->shown = texture ? path : QString();
	return old;
}

void uploadOnVideoThread(void *, uint32_t, uint32_t)
{
	std::shared_ptr<State> state;
	std::vector<gs_texture_t *> dead;
	{
		std::lock_guard<std::mutex> lock(queueMutex);
		dead.swap(graveyard);
		while (!state && !uploads.empty()) {
			state = uploads.front().lock();
			uploads.erase(uploads.begin());
		}
	}
	for (gs_texture_t *texture : dead)
		gs_texture_destroy(texture);
	if (!state)
		return;
	QImage image;
	QString path;
	uint64_t generation;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		image = std::move(state->pending);
		state->pending = QImage();
		path = state->pendingPath;
		generation = state->pendingGeneration;
	}
	if (state->generation != generation || !state->alive)
		return; // another file was asked for meanwhile
	gs_texture_t *texture = nullptr;
	if (!image.isNull()) {
		const uint8_t *data = image.constBits();
		texture = gs_texture_create(uint32_t(image.width()), uint32_t(image.height()), GS_RGBA, 1, &data, 0);
	}
	if (gs_texture_t *old = swapIn(state.get(), texture, image, path, generation))
		gs_texture_destroy(old);
}

QImage decode(const QString &path, uint32_t maxCx, uint32_t maxCy, bool expand)
{
	QImageReader reader(path);
	reader.setAutoTransform(true); // camera photos: EXIF orientation
	QSize size = reader.size();
	if (size.isValid()) {
		// Decode straight to (at most) the canvas size: JPEG scales while decoding, which is far
		// faster than decoding 24 MP and shrinking. The scaled size is in the file's own
		// orientation, so swap the limits for photos stored sideways.
		QSize limit{int(maxCx), int(maxCy)};
		if (reader.transformation() & QImageIOHandler::TransformationRotate90)
			limit.transpose();
		const QSize scaled = size.scaled(limit, expand ? Qt::KeepAspectRatioByExpanding : Qt::KeepAspectRatio);
		if (scaled.width() < size.width())
			reader.setScaledSize(scaled);
	}
	QImage image = reader.read();
	if (image.isNull()) {
		blog(LOG_WARNING, "[obsMix still] could not read '%s': %s", path.toUtf8().constData(),
		     reader.errorString().toUtf8().constData());
		return {};
	}
	return image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
}

// A picture placed on a canvas-sized one (StillImage::Fit): centred, whole with bars around it,
// or filling it with its edges cut off.
QImage onCanvas(const QImage &image, int fit, uint32_t cx, uint32_t cy)
{
	QImage canvas(int(cx), int(cy), QImage::Format_RGBA8888_Premultiplied);
	canvas.fill(fit == int(StillImage::Fit::BlackBorders) ? Qt::black : Qt::transparent);
	if (image.isNull())
		return canvas;
	const QSize size = image.size().scaled(canvas.size(), fit == int(StillImage::Fit::Fill) ? Qt::KeepAspectRatioByExpanding
												: Qt::KeepAspectRatio);
	const QRect target((canvas.width() - size.width()) / 2, (canvas.height() - size.height()) / 2, size.width(),
			   size.height());
	QPainter p(&canvas);
	p.setRenderHint(QPainter::SmoothPixmapTransform);
	p.drawImage(target, image);
	return canvas;
}

void loadImage(std::shared_ptr<State> state, QString path, int fit, uint64_t generation);

void load(std::shared_ptr<State> state, QString path, int fit, uint64_t generation)
{
	loadImage(std::move(state), std::move(path), fit, generation);
	activeLoaders--;
}

void loadImage(std::shared_ptr<State> state, QString path, int fit, uint64_t generation)
{
	QImage image = decode(path, state->maxCx, state->maxCy, fit == int(StillImage::Fit::Fill));
	if (fit != int(StillImage::Fit::None) && !image.isNull())
		image = onCanvas(image, fit, state->maxCx, state->maxCy);
	if (state->generation != generation || !state->alive)
		return; // another file was asked for meanwhile

	if (renderCallback) {
		{
			std::lock_guard<std::mutex> lock(state->mutex);
			if (state->generation != generation || !state->alive)
				return;
			state->pending = std::move(image);
			state->pendingPath = path;
			state->pendingGeneration = generation;
		}
		std::lock_guard<std::mutex> lock(queueMutex);
		uploads.push_back(state);
		return;
	}
	// No render callback (start-up / shutdown): upload here.
	gs_texture_t *texture = nullptr;
	if (!image.isNull()) {
		const uint8_t *data = image.constBits();
		obs_enter_graphics();
		texture = gs_texture_create(uint32_t(image.width()), uint32_t(image.height()), GS_RGBA, 1, &data, 0);
		obs_leave_graphics();
	}
	destroyTexture(swapIn(state.get(), texture, image, path, generation));
}

const char *stillName(void *)
{
	return "obsMix Still Image";
}

void stillUpdate(void *data, obs_data_t *settings)
{
	auto *still = static_cast<Still *>(data);
	std::shared_ptr<State> state = still->state;
	const QString path = QString::fromUtf8(obs_data_get_string(settings, "file"));
	const int fit = int(obs_data_get_int(settings, "fit"));

	obs_video_info ovi;
	if (obs_get_video_info(&ovi)) {
		state->maxCx = ovi.base_width;
		state->maxCy = ovi.base_height;
	}

	uint64_t generation;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		if (path == state->requested && fit == state->fit)
			return;
		state->requested = path;
		state->fit = fit;
		generation = ++state->generation;
	}
	if (path.isEmpty())
		return;
	// The decode runs on its own thread; this callback runs on the video thread.
	activeLoaders++;
	std::thread(load, state, path, fit, generation).detach();
}

void *stillCreate(obs_data_t *settings, obs_source_t *)
{
	auto *still = new Still;
	stillUpdate(still, settings);
	return still;
}

void stillDestroy(void *data)
{
	auto *still = static_cast<Still *>(data);
	gs_texture_t *texture = nullptr;
	{
		std::lock_guard<std::mutex> lock(still->state->mutex);
		still->state->alive = false;
		texture = still->state->texture;
		still->state->texture = nullptr;
	}
	destroyTexture(texture);
	delete still;
}

uint32_t stillWidth(void *data)
{
	auto *state = static_cast<Still *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->cx;
}

uint32_t stillHeight(void *data)
{
	auto *state = static_cast<Still *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->cy;
}

void stillRender(void *data, gs_effect_t *effect)
{
	auto *state = static_cast<Still *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex); // only contended for the instant of a swap
	if (!state->texture)
		return;

	// Same drawing as OBS's image_source.
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), state->texture);
	gs_draw_sprite(state->texture, 0, state->cx, state->cy);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previous);
}

State *stateOf(obs_source_t *source)
{
	if (!source || qstrcmp(obs_source_get_unversioned_id(source), StillImage::SourceId) != 0)
		return nullptr;
	auto *still = static_cast<Still *>(obs_obj_get_data(source));
	return still ? still->state.get() : nullptr;
}

} // namespace

void StillImage::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	info.get_name = stillName;
	info.create = stillCreate;
	info.destroy = stillDestroy;
	info.update = stillUpdate;
	info.get_width = stillWidth;
	info.get_height = stillHeight;
	info.video_render = stillRender;
	obs_register_source(&info);
	obs_add_main_render_callback(uploadOnVideoThread, nullptr);
	renderCallback = true;
}

void StillImage::waitForLoaders()
{
	for (int i = 0; i < 300 && activeLoaders > 0; i++)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	// From here the sources go with libobs: their textures are destroyed at once.
	obs_remove_main_render_callback(uploadOnVideoThread, nullptr);
	renderCallback = false;
	std::vector<gs_texture_t *> dead;
	{
		std::lock_guard<std::mutex> lock(queueMutex);
		dead.swap(graveyard);
		uploads.clear();
	}
	obs_enter_graphics();
	for (gs_texture_t *texture : dead)
		gs_texture_destroy(texture);
	obs_leave_graphics();
}

QString StillImage::requestedFile(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return {};
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->requested;
}

QString StillImage::shownFile(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return {};
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->shown;
}
