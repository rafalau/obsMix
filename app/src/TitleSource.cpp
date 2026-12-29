#include "TitleSource.hpp"

#include "TitleAnim.hpp"

#include <obs-module.h>
#include <graphics/matrix4.h>
#include <util/platform.h>

#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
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
uniform float4 atlas; // frame count, first frame, blend, vertical half texel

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
	if (atlas.x > 1.0) {
		float v = clamp(vert_in.uv.y, atlas.w, 1.0-atlas.w);
		float next = atlas.y+1.0 >= atlas.x ? 0.0 : atlas.y+1.0;
		float4 a = image.Sample(def_sampler, float2(vert_in.uv.x, (v + atlas.y) / atlas.x));
		float4 b = image.Sample(def_sampler, float2(vert_in.uv.x, (v + next) / atlas.x));
		return lerp(a, b, atlas.z) * opacity;
	}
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

struct Texture {
	gs_texture_t *value = nullptr;
	~Texture()
	{
		obs_enter_graphics();
		gs_texture_destroy(value);
		obs_leave_graphics();
	}
};

// One piece of the title on the GPU (Title::Sprite).
struct Piece {
	QString object;
	gs_texture_t *texture = nullptr;
	std::shared_ptr<Texture> owner;
	qint64 imageKey = 0;
	int part = -1;
	int atlasFrames = 1;
	double fillPeriod = 1.0;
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
	std::condition_variable wake, fillWake;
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
	QHash<QString, QString> committedValues;
	uint64_t committed = 0;
	QHash<QString, QImage> fills; // FillOffset pictures waiting to be sent to their textures
	// The animation clock
	uint64_t startNs = os_gettime_ns();
	TitleAnim::Phase phase = TitleAnim::Phase::Still;
	uint64_t phaseNs = 0;
	std::vector<Change> changes;
	bool showing = false;
	bool freezeUpdates = false;
	QHash<QString, QString> pendingValues;
	bool hasPendingValues = false;
	int fps = 30;
	uint64_t fillRequestNs = 0;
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
	return image.convertToFormat(QImage::Format_RGBA8888_Premultiplied); // premultiplied: filtered edges stay clean
}

struct FillAtlas {
	QImage image;
	int frames = 1;
	double period = 1.0;
};

FillAtlas bakeFill(const Title::Document &doc, const QHash<QString, QString> &values, const Title::Sprite &sprite)
{
	const Title::Element *element = nullptr;
	std::function<void(const QVector<Title::Element> &)> find = [&](const auto &elements) {
		for (const auto &e : elements) {
			if (e.name == sprite.object) {
				element = &e;
			}
			find(e.children);
		}
	};
	find(doc.elements);
	if (!element || element->kind == Title::Element::Text || !element->children.isEmpty() || sprite.isTicker ||
	    element->fill.kind != Title::Brush::Linear) {
		return {};
	}
	const QPointF gradient((element->fill.end.x() - element->fill.start.x()) * element->rect.width(),
			       (element->fill.end.y() - element->fill.start.y()) * element->rect.height());
	const double squared = gradient.x() * gradient.x() + gradient.y() * gradient.y();
	const double projection = squared > 0 ? element->rect.width() * gradient.x() / squared : 0;
	if (std::abs(projection) < 1e-9 || sprite.image.isNull()) {
		return {};
	}
	const int w = sprite.image.width(), h = sprite.image.height();
	if (w > 4096 || h > 512) {
		return {};
	}
	const int count = std::min({128, 8192 / h, int((64LL * 1024 * 1024) / (int64_t(w) * h * 4))});
	if (count < 16) {
		return {};
	}
	FillAtlas result;
	result.frames = count;
	result.period = 2.0 / std::abs(projection);
	result.image = QImage(w, h * count, QImage::Format_RGBA8888_Premultiplied);
	if (result.image.isNull()) {
		return {};
	}
	const QRect area(sprite.origin, sprite.image.size());
	for (int i = 0; i < count; ++i) {
		const auto frame = gpuImage(
			Title::spriteImage(doc, values, sprite.object, result.period * (i + 1e-7) / count, area));
		for (int y = 0; y < h; ++y) {
			std::memcpy(result.image.scanLine(i * h + y), frame.constScanLine(y), size_t(w) * 4);
		}
	}
	return result;
}

void setAtlas(const Piece &piece, double shift)
{
	vec4 atlas;
	vec4_set(&atlas, 1, 0, 0, 0);
	if (piece.atlasFrames > 1) {
		double cycle = std::fmod(shift / piece.fillPeriod, 1.0);
		if (cycle < 0) {
			cycle += 1;
		}
		const double frame = cycle * piece.atlasFrames;
		vec4_set(&atlas, float(piece.atlasFrames), float(std::floor(frame)), float(frame - std::floor(frame)),
			 0.5f / float(piece.cy));
	}
	gs_effect_set_vec4(gs_effect_get_param_by_name(spriteEffect, "atlas"), &atlas);
}

// Draws the moving fills (FillOffset) for the time they will be shown.
void renderFills(State *state, const Title::Document &doc, const TitleAnim::Plan &plan,
		 const QHash<QString, QString> &values, const std::vector<Piece> &pieces, uint64_t generation,
		 uint64_t atNs)
{
	const double clock = seconds(state->startNs, atNs);
	for (const Piece &p : pieces) {
		if (!p.fillMoves)
			continue;
		const double shift = plan.pose(p.object, p.box, TitleAnim::Phase::Still, 0.0, clock).fillShift;
		QImage image = gpuImage(Title::spriteImage(doc, values, p.object, shift,
							   QRect(p.origin, QSize(int(p.cx), int(p.cy)))));
		std::lock_guard<std::mutex> lock(state->mutex);
		if (state->alive && state->committed == generation) {
			state->fills.insert(p.object, image);
		}
	}
}

// A separate clock: rendering a changed logo or text never postpones the moving fill.
void fillWork(std::shared_ptr<State> state)
{
	struct Done {
		~Done() { activeWorkers--; }
	} finished;
	uint64_t done = 0;
	for (;;) {
		std::shared_ptr<const Title::Document> doc;
		std::shared_ptr<const TitleAnim::Plan> plan;
		QHash<QString, QString> values;
		std::vector<Piece> moving;
		uint64_t generation, atNs;
		{
			std::unique_lock<std::mutex> lock(state->mutex);
			state->fillWake.wait(lock, [&] { return !state->alive || state->fillRequestNs != done; });
			if (!state->alive) {
				break;
			}
			atNs = done = state->fillRequestNs;
			if (!state->showing || !state->frame || !state->doc) {
				continue;
			}
			doc = state->doc;
			plan = state->plan;
			values = state->committedValues;
			generation = state->committed;
			for (const Piece &p : state->frame->pieces) {
				if (p.fillMoves) {
					moving.push_back(p);
				}
			}
		}
		renderFills(state.get(), *doc, *plan, values, moving, generation, atNs);
	}
}

void work(std::shared_ptr<State> state)
{
	struct Done {
		~Done() { activeWorkers--; }
	} finished;
	uint64_t done = 0;
	QString loadedFile;
	std::shared_ptr<const Title::Document> doc;
	std::shared_ptr<const TitleAnim::Plan> plan;
	QString error;
	QHash<QString, QString> shownValues;
	QVector<Title::Sprite> cachedSprites;
	FramePtr cachedFrame;
	for (;;) {
		QString file;
		QHash<QString, QString> values;
		uint64_t generation;
		bool reloaded = false;
		{
			std::unique_lock<std::mutex> lock(state->mutex);
			state->wake.wait(lock, [&] {
				return !state->alive || (!state->freezeUpdates && state->requested != done);
			});
			if (!state->alive) {
				break;
			}
			file = state->file;
			values = state->values;
			generation = state->requested;
			if (state->reload) {
				state->reload = false;
				loadedFile.clear();
			}
		}

		if (file != loadedFile) {
			reloaded = true;
			cachedSprites.clear();
			cachedFrame.reset();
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

		if (doc) {
			frame = FramePtr(new Frame, destroyFrame);
			QSet<QString> dirty;
			for (auto it = values.cbegin(); it != values.cend(); ++it) {
				if (!shownValues.contains(it.key()) || shownValues.value(it.key()) != it.value()) {
					dirty.insert(it.key());
				}
			}
			for (auto it = shownValues.cbegin(); it != shownValues.cend(); ++it) {
				if (!values.contains(it.key())) {
					dirty.insert(it.key());
				}
			}
			const QVector<Title::Sprite> sprites =
				Title::sprites(*doc, values, plan->animated(),
					       reloaded || !cachedFrame ? nullptr : &cachedSprites, dirty);
			std::vector<const Piece *> reused;
			std::vector<QImage> images;
			std::vector<FillAtlas> atlases;
			const double clock = seconds(state->startNs, os_gettime_ns());
			for (const Title::Sprite &s : sprites) {
				const Piece *old = nullptr;
				if (cachedFrame) {
					for (const Piece &p : cachedFrame->pieces) {
						if (p.part == s.part && p.imageKey == s.image.cacheKey()) {
							old = &p;
							break;
						}
					}
				}
				reused.push_back(old);
				atlases.emplace_back();
				if (old) {
					images.emplace_back();
					continue;
				}
				if (!s.object.isEmpty() && plan->fillMoves(s.object)) {
					atlases.back() = bakeFill(*doc, values, s);
					if (!atlases.back().image.isNull()) {
						images.push_back(atlases.back().image);
						continue;
					}
					const double shift =
						plan->pose(s.object, s.box, TitleAnim::Phase::Still, 0.0, clock)
							.fillShift;
					images.push_back(gpuImage(Title::spriteImage(*doc, values, s.object, shift,
										     QRect(s.origin, s.image.size()))));
				} else {
					images.push_back(gpuImage(s.image));
				}
			}
			obs_enter_graphics();
			for (int i = 0; i < sprites.size(); i++) {
				if (reused[size_t(i)]) {
					frame->pieces.push_back(*reused[size_t(i)]);
					continue;
				}
				const QImage &image = images[size_t(i)];
				const uint8_t *bits = image.constBits();
				Piece piece;
				piece.object = sprites[i].object;
				piece.part = sprites[i].part;
				piece.imageKey = sprites[i].image.cacheKey();
				piece.atlasFrames = atlases[size_t(i)].frames;
				piece.fillPeriod = atlases[size_t(i)].period;
				piece.fillMoves = !piece.object.isEmpty() && plan->fillMoves(piece.object) &&
						  piece.atlasFrames == 1;
				piece.cx = uint32_t(sprites[i].image.width());
				piece.cy = uint32_t(sprites[i].image.height());
				piece.origin = sprites[i].origin;
				piece.box = sprites[i].box;
				piece.depth = sprites[i].depth;
				if (sprites[i].isTicker) {
					piece.ticker = sprites[i];
					piece.ticker.image = QImage(); // the texture has it
				}
				piece.texture = gs_texture_create(uint32_t(image.width()), uint32_t(image.height()),
								  GS_RGBA, 1, &bits, piece.fillMoves ? GS_DYNAMIC : 0);
				if (piece.texture) {
					piece.owner = std::make_shared<Texture>();
					piece.owner->value = piece.texture;
					frame->pieces.push_back(piece);
				}
			}
			obs_leave_graphics();
			cachedSprites = sprites;
			cachedFrame = frame;
		}
		shownValues = values;

		FramePtr drop; // released below, outside the lock
		{
			std::lock_guard<std::mutex> lock(state->mutex);
			if (!state->alive || state->freezeUpdates) {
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
				state->committedValues = values;
				state->committed = generation;
				state->fills.clear();
			}
		}
		drop.reset();
		frame.reset();
		done = generation;
	}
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
		if (file == state->file && state->freezeUpdates) {
			state->pendingValues = values;
			state->hasPendingValues = true;
			return;
		}
		if (file != state->file) {
			state->freezeUpdates = false;
			state->hasPendingValues = false;
		}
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
	activeWorkers += 2;
	std::thread(work, title->state).detach();
	std::thread(fillWork, title->state).detach();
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
	title->state->fillWake.notify_one();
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

void titleTick(void *data, float)
{
	State *state = static_cast<TitleData *>(data)->state.get();
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		if (!state->alive || !state->showing || !state->plan || !state->frame) {
			return;
		}
		bool moving = false;
		for (const auto &piece : state->frame->pieces) {
			if (piece.fillMoves) {
				moving = true;
				break;
			}
		}
		if (!moving) {
			return;
		}
		// Prepare the following frame against OBS's clock, avoiding two independent timers beating.
		const uint64_t frameNs = obs_get_video_frame_time();
		state->fillRequestNs = (frameNs ? frameNs : os_gettime_ns()) + obs_get_frame_interval_ns();
	}
	state->fillWake.notify_one();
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

void applyInherited(const QTransform &transform)
{
	if (transform.isIdentity()) {
		return;
	}
	matrix4 matrix;
	matrix4_identity(&matrix);
	matrix.x.x = float(transform.m11());
	matrix.x.y = float(transform.m12());
	matrix.y.x = float(transform.m21());
	matrix.y.y = float(transform.m22());
	matrix.t.x = float(transform.dx());
	matrix.t.y = float(transform.dy());
	gs_matrix_mul(&matrix);
}

// A convex clip produced by intersecting the animated groups' wipe rectangles.
// Keep texture coordinates in the original sprite, including rotated/scaled groups.
void drawClipped(const Piece &piece, const QPolygonF &polygon, const QPointF &localOffset, const QPointF &textureOffset)
{
	auto vertex = [&](const QPointF &point) {
		gs_vertex2f(float(point.x() - localOffset.x()), float(point.y() - localOffset.y()));
		gs_texcoord(float((point.x() - textureOffset.x()) / piece.cx),
			    float((point.y() - textureOffset.y()) / piece.cy), 0);
	};
	gs_render_start(true);
	for (int i = 1; i + 1 < polygon.size(); i++) {
		vertex(polygon[0]);
		vertex(polygon[i]);
		vertex(polygon[i + 1]);
	}
	gs_render_stop(GS_TRIS);
}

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
		setAtlas(piece, pose.fillShift);
		gs_effect_set_texture_srgb(image, piece.texture); // set again for every draw, like the cube's faces
		gs_effect_set_float(opacity, float(std::min(pose.opacity, 1.0)));
		QPolygonF polygon;
		if (pose.clipping) {
			polygon = QPolygonF(QRectF(seg.x, piece.origin.y(), x1 - x0, piece.cy)).intersected(pose.clip);
			if (polygon.size() < 3) {
				continue;
			}
		}
		gs_matrix_push();
		applyInherited(pose.inherited);
		gs_matrix_translate3f(float(seg.x + pose.dx), float(piece.origin.y() + pose.dy), 0.0f);
		while (gs_effect_loop(spriteEffect, "Draw")) {
			if (pose.clipping) {
				drawClipped(piece, polygon, QPointF(seg.x, piece.origin.y()),
					    QPointF(seg.x - x0, piece.origin.y()));
			} else {
				gs_draw_sprite_subregion(piece.texture, 0, x0, 0, x1 - x0, piece.cy);
			}
		}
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
	QPolygonF polygon;
	if (pose.clipping) {
		polygon = QPolygonF(QRectF(piece.origin.x() + x0, piece.origin.y() + y0, x1 - x0, y1 - y0))
				  .intersected(pose.clip);
		if (polygon.size() < 3) {
			return;
		}
	}
	const QRectF reference = pose.referenceBox.isEmpty() ? piece.box : pose.referenceBox;
	const float ax = float(reference.left() + pose.ax * reference.width());
	const float ay = float(reference.top() + pose.ay * reference.height());
	gs_matrix_push();
	applyInherited(pose.inherited);
	gs_matrix_translate3f(ax + float(pose.dx), ay + float(pose.dy), 0.0f);
	if (pose.rotate != 0.0)
		gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, float(pose.rotate * 3.14159265358979323846 / 180.0));
	gs_matrix_scale3f(float(pose.sx), float(pose.sy), 1.0f);
	gs_matrix_translate3f(float(piece.origin.x()) - ax + float(x0), float(piece.origin.y()) - ay + float(y0), 0.0f);
	setAtlas(piece, pose.fillShift);
	gs_effect_set_texture_srgb(image, piece.texture);
	gs_effect_set_float(opacity, float(std::min(pose.opacity, 1.0)));
	while (gs_effect_loop(spriteEffect, "Draw")) {
		if (pose.clipping) {
			drawClipped(piece, polygon, QPointF(piece.origin.x() + x0, piece.origin.y() + y0),
				    piece.origin);
		} else if (piece.atlasFrames > 1) {
			drawClipped(piece,
				    QPolygonF(QRectF(piece.origin.x() + x0, piece.origin.y() + y0, x1 - x0, y1 - y0)),
				    QPointF(piece.origin.x() + x0, piece.origin.y() + y0), piece.origin);
		} else {
			gs_draw_sprite_subregion(piece.texture, 0, x0, y0, x1 - x0, y1 - y0);
		}
	}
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

	const uint64_t videoNs = obs_get_video_frame_time();
	const uint64_t now = videoNs ? videoNs : os_gettime_ns();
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
	info.video_tick = titleTick;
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
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		state->freezeUpdates = false;
		if (state->hasPendingValues) {
			state->values = std::move(state->pendingValues);
			state->hasPendingValues = false;
		}
		if (state->values != state->committedValues || state->requested != state->committed) {
			state->requested++;
		}
		state->phase = TitleAnim::Phase::In;
		state->phaseNs = os_gettime_ns();
		ended.swap(state->changes);
	}
	state->wake.notify_one();
}

void TitleSource::seekAnimation(obs_source_t *source, bool out, double time)
{
	State *state = stateOf(source);
	if (!state) {
		return;
	}
	std::lock_guard<std::mutex> lock(state->mutex);
	state->phase = out ? TitleAnim::Phase::Out : TitleAnim::Phase::In;
	const uint64_t now = os_gettime_ns(), elapsed = uint64_t(std::max(0.0, time) * 1e9);
	state->phaseNs = now > elapsed ? now - elapsed : 0;
}

bool TitleSource::animationLengths(obs_source_t *source, double *in, double *out)
{
	State *state = stateOf(source);
	if (!state) {
		return false;
	}
	std::lock_guard<std::mutex> lock(state->mutex);
	if (!state->plan) {
		return false;
	}
	*in = state->plan->inLength();
	*out = state->plan->outLength();
	return true;
}

void TitleSource::offAir(obs_source_t *source)
{
	State *state = stateOf(source);
	if (!state)
		return;
	std::vector<Change> ended; // released after the lock
	{
		std::lock_guard<std::mutex> lock(state->mutex);
		state->phase = TitleAnim::Phase::Still;
		ended.swap(state->changes);
		if (state->freezeUpdates) { // its TransitionOut is over: what came meanwhile shows now (Preview)
			state->freezeUpdates = false;
			if (state->hasPendingValues) {
				state->values = std::move(state->pendingValues);
				state->hasPendingValues = false;
			}
			if (state->values != state->committedValues || state->requested != state->committed) {
				state->requested++;
			}
		}
	}
	state->wake.notify_one();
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
	// While it plays, new values (a data source, a logo changing) wait: they do not replace the picture going out.
	// They come in when it is off air (offAir) or on air again (playIn).
	state->freezeUpdates = true;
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
