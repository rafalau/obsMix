#include "Multiview.hpp"

#include <obs-module.h>

#include <QFont>
#include <QImage>
#include <QPainter>
#include <QRectF>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <thread>

namespace {

std::atomic<int> activeWorkers{0};

struct Rect {
	float x, y, w, h;
};

// Where everything goes for a canvas of cx x cy.
struct Geometry {
	bool previewShown = true, programShown = true;
	Rect preview{}, program{};
	std::vector<Rect> tiles;
};

Geometry geometryFor(Multiview::Layout layout, float cx, float cy)
{
	Geometry g;
	switch (layout) {
	case Multiview::Layout::ProgramOnly:
		g.previewShown = false;
		g.program = {0, 0, cx, cy};
		return g;
	case Multiview::Layout::PreviewProgram:
		g.preview = {0, cy / 4, cx / 2, cy / 2};
		g.program = {cx / 2, cy / 4, cx / 2, cy / 2};
		return g;
	case Multiview::Layout::Inputs8:
	case Multiview::Layout::Inputs18:
		break;
	}
	g.preview = {0, 0, cx / 2, cy / 2};
	g.program = {cx / 2, 0, cx / 2, cy / 2};
	const int cols = layout == Multiview::Layout::Inputs8 ? 4 : 6;
	const int rows = layout == Multiview::Layout::Inputs8 ? 2 : 3;
	const float w = cx / float(cols), h = (cy / 2) / float(rows);
	for (int r = 0; r < rows; r++)
		for (int c = 0; c < cols; c++)
			g.tiles.push_back({float(c) * w, cy / 2 + float(r) * h, w, h});
	return g;
}

struct State {
	std::mutex mutex;
	Multiview::Frame frame;
	// Names picture: made on a worker thread, uploaded on the graphics thread.
	QImage labels;
	uint64_t labelsGeneration = 0, uploaded = 0;
	gs_texture_t *texture = nullptr;
	std::atomic<uint64_t> wanted{0}; // newest labels asked for (older workers give up)
	uint32_t cx = 1920, cy = 1080;
};

struct Source {
	std::shared_ptr<State> state = std::make_shared<State>();
};

QImage paintLabels(const Multiview::Frame &frame, uint32_t cx, uint32_t cy)
{
	QImage image(int(cx), int(cy), QImage::Format_RGBA8888_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHint(QPainter::Antialiasing);
	p.setRenderHint(QPainter::TextAntialiasing);
	const Geometry g = geometryFor(frame.layout, float(cx), float(cy));
	auto label = [&](const Rect &r, const QString &text) {
		if (text.isEmpty())
			return;
		const float bar = std::max(18.0f, r.h * 0.11f);
		QFont font;
		font.setPixelSize(int(bar * 0.62f));
		font.setBold(true);
		p.setFont(font);
		const QRectF box(r.x + 6, r.y + r.h - bar - 6, r.w - 12, bar);
		p.fillRect(box, QColor(0, 0, 0, 150));
		p.setPen(Qt::white);
		p.drawText(box.adjusted(8, 0, -8, 0), Qt::AlignVCenter | Qt::AlignLeft,
			   p.fontMetrics().elidedText(text, Qt::ElideRight, int(box.width() - 16)));
	};
	if (g.previewShown)
		label(g.preview, frame.previewLabel);
	label(g.program, frame.programLabel);
	for (size_t i = 0; i < g.tiles.size() && i < frame.tiles.size(); i++)
		label(g.tiles[i], frame.tiles[i].label);
	return image;
}

bool sameLabels(const Multiview::Frame &a, const Multiview::Frame &b)
{
	if (a.layout != b.layout || a.previewLabel != b.previewLabel || a.programLabel != b.programLabel ||
	    a.tiles.size() != b.tiles.size())
		return false;
	for (size_t i = 0; i < a.tiles.size(); i++)
		if (a.tiles[i].label != b.tiles[i].label)
			return false;
	return true;
}

// ---------------------------------------------------------------------------
// Drawing (graphics thread)

void drawRect(const Rect &r, uint32_t argb)
{
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	struct vec4 colour;
	vec4_from_rgba(&colour, ((argb & 0xFF) << 16) | (argb & 0xFF00) | ((argb >> 16) & 0xFF) | (argb & 0xFF000000));
	gs_effect_set_vec4(gs_effect_get_param_by_name(solid, "color"), &colour);
	gs_matrix_push();
	gs_matrix_translate3f(r.x, r.y, 0);
	while (gs_effect_loop(solid, "Solid"))
		gs_draw_sprite(nullptr, 0, uint32_t(r.w), uint32_t(r.h));
	gs_matrix_pop();
}

void drawFrameAround(const Rect &r, uint32_t argb, float t)
{
	drawRect({r.x, r.y, r.w, t}, argb);
	drawRect({r.x, r.y + r.h - t, r.w, t}, argb);
	drawRect({r.x, r.y, t, r.h}, argb);
	drawRect({r.x + r.w - t, r.y, t, r.h}, argb);
}

// A source (canvas-sized) shrunk into r.
void drawSource(obs_source_t *source, const Rect &r, uint32_t cx, uint32_t cy)
{
	if (!source)
		return;
	gs_matrix_push();
	gs_matrix_translate3f(r.x, r.y, 0);
	gs_matrix_scale3f(r.w / float(cx), r.h / float(cy), 1);
	obs_source_video_render(source);
	gs_matrix_pop();
}

void drawTexture(gs_texture_t *texture, const Rect &r)
{
	if (!texture)
		return;
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), texture);
	gs_matrix_push();
	gs_matrix_translate3f(r.x, r.y, 0);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(texture, 0, uint32_t(r.w), uint32_t(r.h));
	gs_matrix_pop();
}

constexpr uint32_t Grey = 0xFF3A4048, Red = 0xFFE02020, Green = 0xFF20C040;

const char *mvName(void *)
{
	return "obsMix MultiView";
}

void *mvCreate(obs_data_t *, obs_source_t *)
{
	return new Source;
}

void mvDestroy(void *data)
{
	auto *s = static_cast<Source *>(data);
	gs_texture_t *texture = nullptr;
	{
		std::lock_guard<std::mutex> lock(s->state->mutex);
		texture = s->state->texture;
		s->state->texture = nullptr;
	}
	if (texture) {
		obs_enter_graphics();
		gs_texture_destroy(texture);
		obs_leave_graphics();
	}
	delete s;
}

uint32_t mvWidth(void *)
{
	obs_video_info ovi;
	return obs_get_video_info(&ovi) ? ovi.base_width : 1920;
}

uint32_t mvHeight(void *)
{
	obs_video_info ovi;
	return obs_get_video_info(&ovi) ? ovi.base_height : 1080;
}

void mvRender(void *data, gs_effect_t *)
{
	State *st = static_cast<Source *>(data)->state.get();
	const uint32_t cx = mvWidth(nullptr), cy = mvHeight(nullptr);
	Multiview::Frame frame;
	{
		std::lock_guard<std::mutex> lock(st->mutex);
		frame = st->frame;
		// New names: upload them (only when they changed).
		if (st->labelsGeneration != st->uploaded && !st->labels.isNull()) {
			if (st->texture)
				gs_texture_destroy(st->texture);
			const uint8_t *bits = st->labels.constBits();
			st->texture = gs_texture_create(uint32_t(st->labels.width()), uint32_t(st->labels.height()), GS_RGBA, 1,
							&bits, 0);
			st->uploaded = st->labelsGeneration;
		}
	}
	const Geometry g = geometryFor(frame.layout, float(cx), float(cy));
	drawRect({0, 0, float(cx), float(cy)}, 0xFF000000);

	const float t = std::max(2.0f, float(cy) / 360.0f); // frame thickness
	auto inset = [t](const Rect &r) { return Rect{r.x + t, r.y + t, r.w - 2 * t, r.h - 2 * t}; };
	if (g.previewShown) {
		OBSSourceAutoRelease preview = obs_weak_source_get_source(frame.preview);
		drawSource(preview, inset(g.preview), cx, cy);
		drawFrameAround(g.preview, Green, t);
	}
	// Program: the picture the Output already made this frame.
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	drawTexture(obs_get_main_texture(), inset(g.program));
	gs_blend_state_pop();
	drawFrameAround(g.program, Red, t);
	for (size_t i = 0; i < g.tiles.size(); i++) {
		const Multiview::Tile *tile = i < frame.tiles.size() ? &frame.tiles[i] : nullptr;
		if (tile) {
			OBSSourceAutoRelease source = obs_weak_source_get_source(tile->source);
			drawSource(source, inset(g.tiles[i]), cx, cy);
		}
		const uint32_t colour = !tile ? Grey : tile->tally == 2 ? Red : tile->tally == 1 ? Green : Grey;
		drawFrameAround(g.tiles[i], colour, tile && tile->tally ? t : std::max(1.0f, t / 2));
	}

	gs_texture_t *labels = nullptr;
	{
		std::lock_guard<std::mutex> lock(st->mutex);
		labels = st->texture;
		if (labels) {
			gs_blend_state_push();
			gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
			drawTexture(labels, {0, 0, float(cx), float(cy)});
			gs_blend_state_pop();
		}
	}
}

State *stateOf(obs_source_t *source)
{
	if (!source || qstrcmp(obs_source_get_unversioned_id(source), Multiview::SourceId) != 0)
		return nullptr;
	auto *s = static_cast<Source *>(obs_obj_get_data(source));
	return s ? s->state.get() : nullptr;
}

} // namespace

int Multiview::tileCount(Layout layout)
{
	return layout == Layout::Inputs8 ? 8 : layout == Layout::Inputs18 ? 18 : 0;
}

void Multiview::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
	info.get_name = mvName;
	info.create = mvCreate;
	info.destroy = mvDestroy;
	info.get_width = mvWidth;
	info.get_height = mvHeight;
	info.video_render = mvRender;
	obs_register_source(&info);
}

void Multiview::waitForWorkers()
{
	for (int i = 0; i < 300 && activeWorkers > 0; i++)
		std::this_thread::sleep_for(std::chrono::milliseconds(10));
}

void Multiview::setFrame(obs_source_t *multiview, const Frame &frame)
{
	State *st = stateOf(multiview);
	if (!st)
		return;
	const uint32_t cx = mvWidth(nullptr), cy = mvHeight(nullptr);
	bool relabel = false;
	{
		std::lock_guard<std::mutex> lock(st->mutex);
		relabel = !sameLabels(st->frame, frame) || st->cx != cx || st->cy != cy || st->labelsGeneration == 0;
		st->frame = frame;
		st->cx = cx;
		st->cy = cy;
	}
	if (!relabel)
		return;
	// Names painted off the interface thread; the newest request wins.
	auto keep = static_cast<Source *>(obs_obj_get_data(multiview))->state;
	const uint64_t generation = ++keep->wanted;
	activeWorkers++;
	std::thread([keep, frame, cx, cy, generation] {
		QImage image = paintLabels(frame, cx, cy);
		if (keep->wanted == generation) {
			std::lock_guard<std::mutex> lock(keep->mutex);
			keep->labels = std::move(image);
			keep->labelsGeneration = generation;
		}
		activeWorkers--;
	}).detach();
}
