#include "TitleSource.hpp"

#include "TitleAnim.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace {

std::atomic<int> activeWorkers{0};
gs_effect_t *spriteEffect = nullptr; // graphics thread only

// Draws a piece of a title (premultiplied) at an opacity.
constexpr const char *SpriteEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float opacity;

sampler_state def_sampler {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct VertInOut {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VertInOut VSDefault(VertInOut vert_in)
{
	VertInOut vert_out;
	vert_out.pos = mul(float4(vert_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = vert_in.uv;
	return vert_out;
}

float4 PSDraw(VertInOut vert_in) : TARGET
{
	return image.Sample(def_sampler, vert_in.uv) * opacity;
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(vert_in);
		pixel_shader  = PSDraw(vert_in);
	}
}
)";

// One piece of the title on the GPU (Title::Sprite).
struct Piece {
	QString object;
	gs_texture_t *texture = nullptr;
	uint32_t cx = 0, cy = 0;
	QPoint origin;
	QRectF box;
	bool fillMoves = false; // FillOffset: the worker sends new pictures while it is shown
	double depth = 0.0;     // a cube's depth (its side faces)
	Title::Sprite ticker;   // a ticker: its strip's numbers (no image kept), TitleTicker.cpp
};

// What the worker built for one set of values.
struct Frame {
	std::vector<Piece> pieces;
};

void destroyFrame(Frame *frame)
{
	if (!frame)
		return;
	obs_enter_graphics(); // re-entrant: also fine from the video thread
	for (Piece &p : frame->pieces)
		gs_texture_destroy(p.texture);
	obs_leave_graphics();
	delete frame;
}

// Frames are shared: the one on screen, and the one each value change keeps for its old value.
// The last holder destroys it (never while holding State::mutex outside the video thread: the video
// thread takes that mutex with the graphics context held).
using FramePtr = std::shared_ptr<Frame>;

// A value change being animated (changeOut with the old value, then changeIn with the new one).
struct Change {
	QString field;
	uint64_t ns;
	QSet<QString> objects;
	double length;
	FramePtr old; // the frame on screen when the change started: its pieces show the old value
};

// Shared by the source and its worker thread (which may outlive the source for a moment).
struct State {
	std::mutex mutex;
	std::condition_variable wake;
	bool alive = true;
	// What to show (written by update)
	QString file;
	QHash<QString, QString> values;
	uint64_t requested = 0;
	bool reload = false; // read the file again (Reload)
	// What is shown (written by the worker)
	FramePtr frame;
	uint32_t cx = 0, cy = 0;
	std::shared_ptr<const Title::Document> doc;
	std::shared_ptr<const TitleAnim::Plan> plan;
	QString error;
	QHash<QString, QImage> fills; // FillOffset pictures waiting to be sent to their textures
	// The animation clock
	uint64_t startNs = os_gettime_ns();
	TitleAnim::Phase phase = TitleAnim::Phase::Still;
	uint64_t phaseNs = 0;
	std::vector<Change> changes;
	bool showing = false;
	int fps = 30;
};

struct TitleData {
	std::shared_ptr<State> state = std::make_shared<State>();
};

double seconds(uint64_t from, uint64_t to)
{
	return to > from ? double(to - from) / 1e9 : 0.0;
}

QImage gpuImage(const QImage &image)
{
	return image.convertToFormat(QImage::Format_RGBA8888_Premultiplied);
}

// Draws the moving fills (FillOffset) for the time they will be shown.
void renderFills(State *state, const Title::Document &doc, const TitleAnim::Plan &plan,
		 const QHash<QString, QString> &values, const std::vector<Piece> &pieces)
{
	const double clock = seconds(state->startNs, os_gettime_ns());
	for (const Piece &p : pieces) {
		if (!p.fillMoves)
			continue;
		const double shift = plan.pose(p.object, p.box, TitleAnim::Phase::Still, 0.0, clock).fillShift;
		QImage image = gpuImage(Title::spriteImage(doc, values, p.object, shift,
							   QRect(p.origin, QSize(int(p.cx), int(p.cy)))));
		std::lock_guard<std::mutex> lock(state->mutex);
		state->fills.insert(p.object, image);
	}
}

void work(std::shared_ptr<State> state)
{
	uint64_t done = 0;
	QString loadedFile;
	std::shared_ptr<const Title::Document> doc;
	std::shared_ptr<const TitleAnim::Plan> plan;
	QString error;
	QHash<QString, QString> shownValues;
	std::vector<Piece> moving; // copies of the pieces whose fill moves (textures not touched here)
	for (;;) {
		QString file;
		QHash<QString, QString> values;
		uint64_t generation;
		bool fillsDue = false;
		{
			std::unique_lock<std::mutex> lock(state->mutex);
			auto ready = [&] { return !state->alive || state->requested != done; };
			if (!moving.empty() && state->showing) {
				if (!state->wake.wait_for(lock, std::chrono::milliseconds(1000 / std::max(state->fps, 1)), ready))
					fillsDue = true;
			} else {
				state->wake.wait(lock, ready);
			}
			if (!state->alive)
				break;
			file = state->file;
			values = state->values;
			generation = state->requested;
			if (state->reload) {
				state->reload = false;
				loadedFile.clear();
			}
		}
		if (fillsDue) {
			renderFills(state.get(), *doc, *plan, shownValues, moving);
			continue;
		}

		if (file != loadedFile) {
			auto fresh = std::make_shared<Title::Document>();
			error.clear();
			if (file.isEmpty() || !Title::load(file, fresh.get(), &error)) {
				if (!file.isEmpty())
					blog(LOG_WARNING, "[obsMix title] '%s': %s", file.toUtf8().constData(),
					     error.toUtf8().constData());
				fresh.reset();
			}
			doc = fresh;
			plan = doc ? std::make_shared<TitleAnim::Plan>(*doc) : nullptr;
			loadedFile = file;
		}

		FramePtr frame;
		moving.clear();
		if (doc) {
			frame = FramePtr(new Frame, destroyFrame);
			const QVector<Title::Sprite> sprites = Title::sprites(*doc, values, plan->animated());
			std::vector<QImage> images;
			for (const Title::Sprite &s : sprites)
				images.push_back(gpuImage(s.image));
			obs_enter_graphics();
			for (int i = 0; i < sprites.size(); i++) {
				const QImage &image = images[size_t(i)];
				const uint8_t *bits = image.constBits();
				Piece piece;
				piece.object = sprites[i].object;
				piece.fillMoves = !piece.object.isEmpty() && plan->fillMoves(piece.object);
				piece.cx = uint32_t(image.width());
				piece.cy = uint32_t(image.height());
				piece.origin = sprites[i].origin;
				piece.box = sprites[i].box;
				piece.depth = sprites[i].depth;
				if (sprites[i].isTicker) {
					piece.ticker = sprites[i];
					piece.ticker.image = QImage(); // the texture has it
				}
				piece.texture = gs_texture_create(piece.cx, piece.cy, GS_RGBA, 1, &bits,
								  piece.fillMoves ? GS_DYNAMIC : 0);
				if (piece.texture)
					frame->pieces.push_back(piece);
			}
			obs_leave_graphics();
			for (const Piece &p : frame->pieces)
				if (p.fillMoves)
					moving.push_back(p);
		}
		shownValues = values;

		FramePtr drop; // released below, outside the lock
		{
			std::lock_guard<std::mutex> lock(state->mutex);
			if (!state->alive) {
				drop = std::move(frame);
			} else {
				// Each change keeps its own old frame (Change::old); this one just replaces the frame on screen.
				drop = std::move(state->frame);
				state->frame = frame;
				state->cx = frame ? uint32_t(doc->size.width()) : 0;
				state->cy = frame ? uint32_t(doc->size.height()) : 0;
				state->doc = doc;
				state->plan = plan;
				state->error = error;
				state->fills.clear();
			}
		}
		drop.reset();
		frame.reset();
		done = generation;
	}
	activeWorkers--;
}

const char *titleName(void *)
{
	return "obsMix Title";
}

void titleUpdate(void *data, obs_data_t *settings)
{
	State *state = static_cast<TitleData *>(data)->state.get();
	const QString file = QString::fromUtf8(obs_data_get_string(settings, "file"));
	const QHash<QString, QString> values = TitleSource::valuesFromJson(obs_data_get_string(settings, "values"));
	std::vector<Change> replaced; // released after the lock (frames need the graphics context)
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		if (file == state->file && values == state->values && state->requested)
			return;
		// A field with DataChangeOut/In animations changed while on air: play them.
		if (file == state->file && state->plan && state->phase != TitleAnim::Phase::Still) {
			QSet<QString> keys(state->values.keyBegin(), state->values.keyEnd());
			for (auto it = values.keyBegin(); it != values.keyEnd(); ++it)
				keys.insert(*it);
			const uint64_t now = os_gettime_ns();
			for (const QString &key : keys) {
				if (values.value(key) == state->values.value(key) || !state->plan->hasChange(key))
					continue;
				// Still fading the old value out (typing with Live on: a change per key): keep that
				// Out going; the newest value comes in after it.
				const double outLength = state->plan->changeOutLength(key);
				bool fadingOut = false;
				for (const Change &c : state->changes)
					if (c.field == key && seconds(c.ns, now) < outLength)
						fadingOut = true;
				if (fadingOut)
					continue;
				// Its old value: the frame on screen now, kept by this change alone (another change
				// starting later must not swap it for a frame that already has this new value).
				FramePtr old = state->frame;
				for (auto it = state->changes.begin(); it != state->changes.end();) {
					if (it->field == key) {
						replaced.push_back(std::move(*it));
						it = state->changes.erase(it);
					} else {
						++it;
					}
				}
				state->changes.push_back({key, now, state->plan->changeObjects(key),
							  state->plan->changeOutLength(key) + state->plan->changeInLength(key), old});
			}
		}
		state->file = file;
		state->values = values;
		state->requested++;
	}
	state->wake.notify_one();
}

void *titleCreate(obs_data_t *settings, obs_source_t *)
{
	auto *title = new TitleData;
	obs_video_info ovi;
	if (obs_get_video_info(&ovi) && ovi.fps_den)
		title->state->fps = std::clamp(int(ovi.fps_num / ovi.fps_den), 10, 60);
	activeWorkers++;
	std::thread(work, title->state).detach();
	titleUpdate(title, settings);
	return title;
}

void titleDestroy(void *data)
{
	auto *title = static_cast<TitleData *>(data);
	FramePtr frame;
	std::vector<Change> changes;
	{
		std::lock_guard<std::mutex> lock(title->state->mutex);
		title->state->alive = false;
		frame = std::move(title->state->frame);
		changes.swap(title->state->changes);
	}
	title->state->wake.notify_one();
	frame.reset();
	changes.clear();
	delete title;
}

void titleShow(void *data)
{
	State *state = static_cast<TitleData *>(data)->state.get();
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		state->showing = true;
	}
	state->wake.notify_one();
}

void titleHide(void *data)
{
	State *state = static_cast<TitleData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	state->showing = false;
}

uint32_t titleWidth(void *data)
{
	State *state = static_cast<TitleData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->cx;
}

uint32_t titleHeight(void *data)
{
	State *state = static_cast<TitleData *>(data)->state.get();
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->cy;
}

void drawPiece(const Piece &piece, const TitleAnim::Pose &pose, gs_eparam_t *image, gs_eparam_t *opacity);

// A turning cube (GT Geometry "Cube"): the picture on each face, the box turning around its vertical
// axis, seen straight on (each visible face squeezed to its width on screen).
void drawCube(const Piece &piece, const TitleAnim::Pose &pose, gs_eparam_t *image, gs_eparam_t *opacity)
{
	const double w = piece.box.width(), d = piece.depth > 0.0 ? piece.depth : w;
	for (int face = 0; face < 4; face++) {
		const double angle = pose.turn + face * 3.14159265358979323846 / 2.0;
		const double facing = std::cos(angle);
		if (facing <= 0.001)
			continue;
		const double faceWidth = face % 2 ? d : w;       // front/back: the box width; sides: its depth
		const double distance = face % 2 ? w / 2 : d / 2; // from the axis to the face
		TitleAnim::Pose faceAt = pose;
		faceAt.turning = false;
		faceAt.sx = pose.sx * faceWidth * facing / w;
		faceAt.ax = 0.5;
		faceAt.dx = pose.dx + distance * std::sin(angle);
		drawPiece(piece, faceAt, image, opacity);
	}
}

// A ticker: the parts of its strip inside the box, where they are at `clock`; the element's own
// animations still move / fade it.
void drawTicker(const Piece &piece, const TitleAnim::Pose &pose, double clock, gs_eparam_t *image, gs_eparam_t *opacity)
{
	if (pose.opacity <= 0.002)
		return;
	const QVector<Title::TickerSegment> segments = Title::tickerSegments(piece.ticker, clock);
	for (const Title::TickerSegment &seg : segments) {
		const uint32_t x0 = uint32_t(std::clamp(seg.from, 0.0, double(piece.cx)));
		const uint32_t x1 = uint32_t(std::clamp(std::ceil(seg.to), 0.0, double(piece.cx)));
		if (x1 <= x0)
			continue;
		gs_effect_set_texture_srgb(image, piece.texture); // set again for every draw, like the cube's faces
		gs_effect_set_float(opacity, float(std::min(pose.opacity, 1.0)));
		gs_matrix_push();
		gs_matrix_translate3f(float(seg.x + pose.dx), float(piece.origin.y() + pose.dy), 0.0f);
		while (gs_effect_loop(spriteEffect, "Draw"))
			gs_draw_sprite_subregion(piece.texture, 0, x0, 0, x1 - x0, piece.cy);
		gs_matrix_pop();
	}
}

void drawPiece(const Piece &piece, const TitleAnim::Pose &pose, gs_eparam_t *image, gs_eparam_t *opacity)
{
	if (pose.turning) {
		drawCube(piece, pose, image, opacity);
		return;
	}
	if (pose.opacity <= 0.002 || pose.sx == 0.0 || pose.sy == 0.0)
		return;
	const uint32_t x0 = uint32_t(std::clamp(pose.left, 0.0, 1.0) * piece.cx);
	const uint32_t x1 = uint32_t(std::clamp(pose.right, 0.0, 1.0) * piece.cx);
	const uint32_t y0 = uint32_t(std::clamp(pose.top, 0.0, 1.0) * piece.cy);
	const uint32_t y1 = uint32_t(std::clamp(pose.bottom, 0.0, 1.0) * piece.cy);
	if (x1 <= x0 || y1 <= y0)
		return;
	const float ax = float(piece.box.left() + pose.ax * piece.box.width());
	const float ay = float(piece.box.top() + pose.ay * piece.box.height());
	gs_matrix_push();
	gs_matrix_translate3f(ax + float(pose.dx), ay + float(pose.dy), 0.0f);
	if (pose.rotate != 0.0)
		gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, float(pose.rotate * 3.14159265358979323846 / 180.0));
	gs_matrix_scale3f(float(pose.sx), float(pose.sy), 1.0f);
	gs_matrix_translate3f(float(piece.origin.x()) - ax + float(x0), float(piece.origin.y()) - ay + float(y0), 0.0f);
	gs_effect_set_texture_srgb(image, piece.texture);
	gs_effect_set_float(opacity, float(std::min(pose.opacity, 1.0)));
	while (gs_effect_loop(spriteEffect, "Draw"))
		gs_draw_sprite_subregion(piece.texture, 0, x0, y0, x1 - x0, y1 - y0);
	gs_matrix_pop();
}

const Piece *findPiece(const Frame *frame, const QString &object)
{
	if (frame)
		for (const Piece &p : frame->pieces)
			if (p.object == object)
				return &p;
	return nullptr;
}

void titleRender(void *data, gs_effect_t *)
{
	State *state = static_cast<TitleData *>(data)->state.get();
	if (!spriteEffect) {
		char *errors = nullptr;
		spriteEffect = gs_effect_create(SpriteEffect, "obsmix_title_sprite.effect", &errors);
		if (!spriteEffect) {
			blog(LOG_WARNING, "[obsMix title] effect: %s", errors ? errors : "?");
			bfree(errors);
			return;
		}
	}
	gs_eparam_t *image = gs_effect_get_param_by_name(spriteEffect, "image");
	gs_eparam_t *opacity = gs_effect_get_param_by_name(spriteEffect, "opacity");

	std::lock_guard<std::mutex> lock(state->mutex); // contended only for the instant of a swap
	if (!state->frame)
		return;
	// Moving fills drawn by the worker go to their textures.
	if (!state->fills.isEmpty()) {
		for (Piece &p : state->frame->pieces) {
			auto it = state->fills.constFind(p.object);
			if (p.fillMoves && it != state->fills.constEnd() && uint32_t(it->width()) == p.cx &&
			    uint32_t(it->height()) == p.cy)
				gs_texture_set_image(p.texture, it->constBits(), uint32_t(it->bytesPerLine()), false);
		}
		state->fills.clear();
	}

	const uint64_t now = os_gettime_ns();
	const double clock = seconds(state->startNs, now);
	const double t = seconds(state->phaseNs, now);
	state->changes.erase(std::remove_if(state->changes.begin(), state->changes.end(),
					    [now](const Change &c) { return seconds(c.ns, now) > c.length + 0.1; }),
			     state->changes.end());
	const TitleAnim::Plan *plan = state->plan.get();

	const bool previousSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	for (const Piece &piece : state->frame->pieces) {
		if (piece.object.isEmpty() || !plan) {
			drawPiece(piece, TitleAnim::Pose(), image, opacity);
			continue;
		}
		const Change *change = nullptr;
		for (const Change &c : state->changes)
			if (c.objects.contains(piece.object))
				change = &c;
		if (change) {
			bool old = false;
			const TitleAnim::Pose pose =
				plan->changePose(piece.object, piece.box, change->field, seconds(change->ns, now), clock, &old);
			const Piece *shown = old ? findPiece(change->old.get(), piece.object) : nullptr;
			drawPiece(shown ? *shown : piece, pose, image, opacity);
		} else if (piece.ticker.isTicker) {
			drawTicker(piece, plan->pose(piece.object, piece.box, state->phase, t, clock), clock, image, opacity);
		} else {
			drawPiece(piece, plan->pose(piece.object, piece.box, state->phase, t, clock), image, opacity);
		}
	}
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previousSrgb);
}

State *stateOf(obs_source_t *source)
{
	if (!source || qstrcmp(obs_source_get_unversioned_id(source), TitleSource::SourceId) != 0)
		return nullptr;
	auto *title = static_cast<TitleData *>(obs_obj_get_data(source));
	return title ? title->state.get() : nullptr;
}

} // namespace

void TitleSource::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
	info.get_name = titleName;
	info.create = titleCreate;
	info.destroy = titleDestroy;
	info.update = titleUpdate;
	info.show = titleShow;
	info.hide = titleHide;
	info.get_width = titleWidth;
	info.get_height = titleHeight;
	info.video_render = titleRender;
	obs_register_source(&info);
}

void TitleSource::waitForWorkers()
{
	for (int i = 0; i < 300 && activeWorkers > 0; i++)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
	if (spriteEffect) {
		obs_enter_graphics();
		gs_effect_destroy(spriteEffect);
		spriteEffect = nullptr;
		obs_leave_graphics();
	}
}

void TitleSource::reload(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		state->reload = true;
		state->requested++;
	}
	state->wake.notify_one();
}

void TitleSource::playIn(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return;
	std::vector<Change> ended; // released after the lock
	std::lock_guard<std::mutex> lock(state->mutex);
	state->phase = TitleAnim::Phase::In;
	state->phaseNs = os_gettime_ns();
	ended.swap(state->changes);
}

void TitleSource::offAir(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return;
	std::vector<Change> ended; // released after the lock
	std::lock_guard<std::mutex> lock(state->mutex);
	state->phase = TitleAnim::Phase::Still;
	ended.swap(state->changes);
}

int TitleSource::playOut(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return 0;
	std::vector<Change> ended; // released after the lock
	std::lock_guard<std::mutex> lock(state->mutex);
	if (!state->plan || state->plan->outLength() <= 0.0)
		return 0;
	state->phase = TitleAnim::Phase::Out;
	state->phaseNs = os_gettime_ns();
	ended.swap(state->changes);
	return int(state->plan->outLength() * 1000.0 + 0.5);
}

bool TitleSource::hasChangeAnimation(obs_source_t *source, const QString &field)
{
	State *state = stateOf(source);
	if (!state)
		return false;
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->plan && state->plan->hasChange(field);
}

int TitleSource::outLengthMs(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return 0;
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->plan ? int(state->plan->outLength() * 1000.0 + 0.5) : 0;
}

QVector<Title::Field> TitleSource::fields(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return {};
	std::shared_ptr<const Title::Document> doc;
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		doc = state->doc;
	}
	return doc ? Title::fields(*doc) : QVector<Title::Field>{};
}

QString TitleSource::loadError(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return {};
	std::lock_guard<std::mutex> lock(state->mutex);
	return state->error;
}

QHash<QString, QString> TitleSource::valuesFromJson(const char *json)
{
	QHash<QString, QString> values;
	if (!json || !*json)
		return values;
	const QJsonObject o = QJsonDocument::fromJson(QByteArray(json)).object();
	for (auto it = o.begin(); it != o.end(); ++it)
		values.insert(it.key(), it.value().toString());
	return values;
}

QByteArray TitleSource::valuesToJson(const QHash<QString, QString> &values)
{
	QJsonObject o;
	for (auto it = values.begin(); it != values.end(); ++it)
		o.insert(it.key(), it.value());
	return QJsonDocument(o).toJson(QJsonDocument::Compact);
}
