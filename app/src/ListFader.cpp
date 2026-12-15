#include "ListFader.hpp"

#include <obs-module.h>

#include <algorithm>
#include <mutex>
#include <utility>

namespace {

// Both pictures are premultiplied, as drawn.
constexpr const char *Effect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform texture2d previous;
uniform float amount;

sampler_state pictureSampler {
	Filter = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct VertData {
	float4 pos : POSITION;
	float2 uv : TEXCOORD0;
};

VertData VSFade(VertData v_in)
{
	VertData v_out;
	v_out.pos = mul(float4(v_in.pos.xyz, 1.0), ViewProj);
	v_out.uv = v_in.uv;
	return v_out;
}

float4 PSFade(VertData v_in) : TARGET
{
	return lerp(previous.Sample(pictureSampler, v_in.uv), image.Sample(pictureSampler, v_in.uv), amount);
}

technique Draw
{
	pass
	{
		vertex_shader = VSFade(v_in);
		pixel_shader = PSFade(v_in);
	}
}
)";

gs_effect_t *effect = nullptr; // compiled at startup (compiling on air would drop frames)

struct Fader {
	std::mutex mutex; // what the UI thread sets
	OBSSource target;
	bool wantCapture = false, captured = false, wantReset = false;
	uint64_t startNs = 0;
	int ms = 500;
	// Graphics thread only.
	gs_texrender_t *now = nullptr, *old = nullptr, *spare = nullptr;
	bool hasOld = false, drawn = false;
	uint64_t frame = 0;
	float amount = 1.0f;
};

uint32_t canvas(bool height)
{
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi))
		return 0;
	return height ? ovi.base_height : ovi.base_width;
}

bool begin(gs_texrender_t *&texture, uint32_t w, uint32_t h)
{
	if (!texture)
		texture = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_texrender_reset(texture);
	if (!gs_texrender_begin(texture, w, h))
		return false;
	vec4 clear;
	vec4_zero(&clear);
	gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
	gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
	return true;
}

// The picture fitted to the canvas, as the List's scene fits it.
bool drawPicture(gs_texrender_t *&texture, obs_source_t *picture, uint32_t w, uint32_t h)
{
	if (!begin(texture, w, h))
		return false;
	const uint32_t pw = picture ? obs_source_get_width(picture) : 0, ph = picture ? obs_source_get_height(picture) : 0;
	if (pw && ph) {
		const float scale = std::min(float(w) / float(pw), float(h) / float(ph));
		gs_blend_state_push();
		gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		gs_matrix_push();
		gs_matrix_translate3f((float(w) - float(pw) * scale) / 2.0f, (float(h) - float(ph) * scale) / 2.0f, 0.0f);
		gs_matrix_scale3f(scale, scale, 1.0f);
		const bool previous = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(true);
		obs_source_video_render(picture);
		gs_enable_framebuffer_srgb(previous);
		gs_matrix_pop();
		gs_blend_state_pop();
	}
	gs_texrender_end(texture);
	return true;
}

void drawMix(Fader *f, uint32_t w, uint32_t h, bool replace)
{
	gs_texture_t *now = gs_texrender_get_texture(f->now);
	gs_texture_t *old = f->hasOld ? gs_texrender_get_texture(f->old) : now;
	if (!effect || !now)
		return;
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), now);
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "previous"), old ? old : now);
	gs_effect_set_float(gs_effect_get_param_by_name(effect, "amount"), f->hasOld ? f->amount : 1.0f);
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false); // the bytes are sRGB already (see VideoProxy)
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, replace ? GS_BLEND_ZERO : GS_BLEND_INVSRCALPHA);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(now, 0, w, h);
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previous);
}

// Once per output frame, however many places show the List.
void compose(Fader *f, uint32_t w, uint32_t h)
{
	OBSSource picture;
	bool capture, reset;
	uint64_t start;
	int ms;
	{
		std::lock_guard<std::mutex> lock(f->mutex);
		picture = f->target;
		capture = std::exchange(f->wantCapture, false);
		reset = std::exchange(f->wantReset, false);
		start = f->startNs;
		ms = std::max(1, f->ms);
	}
	const uint64_t frame = obs_get_video_frame_time();
	if (f->drawn && frame == f->frame && !capture && !reset)
		return;
	f->frame = frame;
	if (reset)
		f->hasOld = false;
	f->drawn = drawPicture(f->now, picture, w, h);
	if (!f->drawn)
		return;
	if (capture) {
		// In the middle of a fade: the mix on screen is what dissolves into the next item.
		if (f->hasOld && begin(f->spare, w, h)) {
			drawMix(f, w, h, true);
			gs_texrender_end(f->spare);
			std::swap(f->old, f->spare);
		} else {
			std::swap(f->old, f->now);
			f->drawn = drawPicture(f->now, picture, w, h);
		}
		f->hasOld = true;
		start = 0;
		std::lock_guard<std::mutex> lock(f->mutex);
		f->captured = true;
	}
	f->amount = start && frame > start ? std::min(1.0f, float(double(frame - start) / (double(ms) * 1e6))) : 0.0f;
}

void render(void *data, gs_effect_t *)
{
	auto *f = static_cast<Fader *>(data);
	const uint32_t w = canvas(false), h = canvas(true);
	if (!w || !h)
		return;
	compose(f, w, h);
	if (f->drawn)
		drawMix(f, w, h, false);
}

Fader *of(obs_source_t *source)
{
	return source ? static_cast<Fader *>(obs_obj_get_data(source)) : nullptr;
}

} // namespace

void ListFader::registerSource()
{
	obs_source_info info = {};
	info.id = "obsmix_list_fader";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	info.get_name = [](void *) { return "obsMix List Fade"; };
	info.create = [](obs_data_t *, obs_source_t *) -> void * { return new Fader; };
	info.destroy = [](void *data) {
		auto *f = static_cast<Fader *>(data);
		obs_enter_graphics();
		for (gs_texrender_t *t : {f->now, f->old, f->spare})
			gs_texrender_destroy(t);
		obs_leave_graphics();
		delete f;
	};
	info.get_width = [](void *) { return canvas(false); };
	info.get_height = [](void *) { return canvas(true); };
	info.video_render = render;
	obs_register_source(&info);

	char *errors = nullptr;
	obs_enter_graphics();
	effect = gs_effect_create(Effect, "obsmix_list_fade.effect", &errors);
	obs_leave_graphics();
	if (!effect)
		blog(LOG_WARNING, "[obsMix] List fade effect: %s", errors ? errors : "?");
	bfree(errors);
}

obs_source_t *ListFader::create()
{
	return obs_source_create_private("obsmix_list_fader", "List fade", nullptr);
}

void ListFader::setTarget(obs_source_t *fader, obs_source_t *picture)
{
	if (Fader *f = of(fader)) {
		std::lock_guard<std::mutex> lock(f->mutex);
		f->target = picture;
	}
}

void ListFader::capture(obs_source_t *fader)
{
	if (Fader *f = of(fader)) {
		std::lock_guard<std::mutex> lock(f->mutex);
		f->wantCapture = true;
		f->captured = false;
	}
}

bool ListFader::captured(obs_source_t *fader)
{
	Fader *f = of(fader);
	if (!f)
		return true;
	std::lock_guard<std::mutex> lock(f->mutex);
	return f->captured;
}

void ListFader::start(obs_source_t *fader, uint64_t atNs, int ms)
{
	if (Fader *f = of(fader)) {
		std::lock_guard<std::mutex> lock(f->mutex);
		f->startNs = atNs;
		f->ms = ms;
	}
}

void ListFader::reset(obs_source_t *fader)
{
	if (Fader *f = of(fader)) {
		std::lock_guard<std::mutex> lock(f->mutex);
		f->wantReset = true;
		f->wantCapture = f->captured = false;
		f->startNs = 0;
	}
}
