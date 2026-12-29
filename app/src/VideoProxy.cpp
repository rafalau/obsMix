#include "VideoProxy.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <mutex>

namespace {

constexpr const char *TypeId = "obsmix_video_proxy";

// Crop (an antialiased rectangle), rounded corners and a border inside or outside the edge, on
// some or all sides, on a picture rendered with premultiplied alpha. Coordinates in the picture's
// pixels; the canvas is the picture plus the room an outside border needs (offset = its left/top).
constexpr const char *FrameEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float2 size;
uniform float2 canvas;
uniform float2 offset;
uniform float4 cropRect;
uniform float radius;
uniform float thickness;
uniform float4 border;
uniform float4 sides;
uniform float outside;
uniform float2 perspective;

sampler_state pictureSampler {
	Filter = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};

struct VertData {
	float4 pos : POSITION;
	float2 uv : TEXCOORD0;
};

VertData VSFrame(VertData v_in)
{
	VertData v_out;
	v_out.pos = mul(float4(v_in.pos.xyz, 1.0), ViewProj);
	v_out.uv = v_in.uv;
	return v_out;
}

// 1 when 0 <= o <= t (antialiased): a band of width t.
float band(float o, float t)
{
	return saturate(o + 0.5) * saturate(t - o + 0.5);
}

// Trapezoid with perspective (a picture turned in 3D): from a point of the drawn picture (0..1)
// back to the point of the source picture. x > 0: the right side taller (it comes closer), < 0 the
// left; y > 0: the bottom wider, < 0 the top. Texture x follows the depth (perspective-correct).
float2 unwarp(float2 t)
{
	if (perspective.x != 0.0) {
		float hl = 1.0 - perspective.x;
		float hr = 1.0 + perspective.x;
		float h = (1.0 - t.x) * hl + t.x * hr;
		t = float2(t.x * hr / h, 0.5 + (t.y - 0.5) * max(hl, hr) / h);
	}
	if (perspective.y != 0.0) {
		float wt = 1.0 - perspective.y;
		float wb = 1.0 + perspective.y;
		float w = (1.0 - t.y) * wt + t.y * wb;
		t = float2(0.5 + (t.x - 0.5) * max(wt, wb) / w, t.y * wb / w);
	}
	return t;
}

float4 PSFrame(VertData v_in) : TARGET
{
	float2 p = unwarp((v_in.uv * canvas - offset) / size) * size;
	float2 centre = (cropRect.xy + cropRect.zw) * 0.5;
	float2 half_size = (cropRect.zw - cropRect.xy) * 0.5;
	float r = min(radius, min(half_size.x, half_size.y));
	float2 q = abs(p - centre) - half_size + r;
	float d = length(max(q, float2(0.0, 0.0))) + min(max(q.x, q.y), 0.0) - r;
	float shape = saturate(0.5 - d);
	float4 c = image.Sample(pictureSampler, p / size) * shape;
	float t = thickness;
	if (t <= 0.0)
		return c;

	float all_sides = step(3.5, dot(sides, float4(1.0, 1.0, 1.0, 1.0)));
	// Distances from each edge of the visible part, positive inwards.
	float L = p.x - cropRect.x;
	float T = p.y - cropRect.y;
	float R = cropRect.z - p.x;
	float B = cropRect.w - p.y;

	// Inside: a ring along the rounded edge (all sides) or straight bands on the chosen sides.
	float ring_in = 1.0 - saturate(0.5 - (d + t));
	float bands_in = max(max(sides.x * saturate(t - L + 0.5), sides.y * saturate(t - T + 0.5)),
			     max(sides.z * saturate(t - R + 0.5), sides.w * saturate(t - B + 0.5)));
	float b_in = lerp(bands_in, ring_in, all_sides);
	float4 inner = lerp(c, border * shape, b_in);

	// Outside: the same shape grown by t (all sides), or bands out of the chosen sides that also
	// cover a corner when the next side has a border too.
	float ring_out = saturate(0.5 - (d - t));
	float bl = sides.x * band(-L, t) * saturate(T + t * sides.y + 0.5) * saturate(B + t * sides.w + 0.5);
	float bt = sides.y * band(-T, t) * saturate(L + t * sides.x + 0.5) * saturate(R + t * sides.z + 0.5);
	float br = sides.z * band(-R, t) * saturate(T + t * sides.y + 0.5) * saturate(B + t * sides.w + 0.5);
	float bb = sides.w * band(-B, t) * saturate(L + t * sides.x + 0.5) * saturate(R + t * sides.z + 0.5);
	float b_out = lerp(max(max(bl, bt), max(br, bb)), ring_out, all_sides) * (1.0 - shape);
	float4 outer = c + border * b_out;

	return lerp(inner, outer, outside);
}

technique Draw
{
	pass
	{
		vertex_shader = VSFrame(v_in);
		pixel_shader = PSFrame(v_in);
	}
}
)";

// Compiled once when the type is registered (at startup, before anything is on air): compiling
// a shader takes long enough to drop frames if it happened on the video thread while on air.
gs_effect_t *frameEffect = nullptr;

struct Proxy {
	std::mutex mutex; // target and frame change on the UI thread while the graphics thread renders
	OBSSource target;
	VideoProxy::Frame frame;
	// Graphics thread only.
	gs_texrender_t *texrender = nullptr;

	// What to draw: the target, or the content of a target that is itself a proxy.
	OBSSource content()
	{
		OBSSource t;
		{
			std::lock_guard<std::mutex> lock(mutex);
			t = target;
		}
		if (t && std::strcmp(obs_source_get_unversioned_id(t), TypeId) == 0) {
			auto *inner = static_cast<Proxy *>(obs_obj_get_data(t));
			if (!inner || inner == this)
				return nullptr;
			std::lock_guard<std::mutex> lock(inner->mutex);
			return inner->target;
		}
		return t;
	}

	VideoProxy::Frame currentFrame()
	{
		std::lock_guard<std::mutex> lock(mutex);
		return frame;
	}
};

const char *proxyName(void *)
{
	return "obsMix Video";
}

void *proxyCreate(obs_data_t *, obs_source_t *)
{
	return new Proxy;
}

void proxyDestroy(void *data)
{
	auto *p = static_cast<Proxy *>(data);
	if (p->texrender) {
		obs_enter_graphics();
		gs_texrender_destroy(p->texrender);
		obs_leave_graphics();
	}
	delete p;
}

// The picture's size after the stretch, how much the scene scales it to fit its box, and the room an
// outside border adds on each side (in the proxy's pixels, so it is `thickness` output pixels).
struct Geometry {
	float pw = 0, ph = 0, fit = 1;
	float left = 0, top = 0, right = 0, bottom = 0;
	float width() const { return pw + left + right; }
	float height() const { return ph + top + bottom; }
};

Geometry geometryOf(const VideoProxy::Frame &f, uint32_t w, uint32_t h)
{
	Geometry g;
	g.pw = float(w) * std::max(0.0f, f.stretchX);
	g.ph = float(h) * std::max(0.0f, f.stretchY);
	if (f.boxWidth > 0.0f && f.boxHeight > 0.0f && g.pw > 0.0f && g.ph > 0.0f)
		g.fit = std::max(0.0001f, std::min(f.boxWidth / g.pw, f.boxHeight / g.ph));
	if (f.outside && f.thickness > 0.0f) {
		const float m = f.thickness / g.fit;
		g.left = m * f.sides[0];
		g.top = m * f.sides[1];
		g.right = m * f.sides[2];
		g.bottom = m * f.sides[3];
	}
	return g;
}

uint32_t proxyWidth(void *data)
{
	auto *p = static_cast<Proxy *>(data);
	OBSSource t = p->content();
	if (!t)
		return 0;
	const VideoProxy::Frame f = p->currentFrame();
	return uint32_t(std::lround(geometryOf(f, obs_source_get_width(t), obs_source_get_height(t)).width()));
}

uint32_t proxyHeight(void *data)
{
	auto *p = static_cast<Proxy *>(data);
	OBSSource t = p->content();
	if (!t)
		return 0;
	const VideoProxy::Frame f = p->currentFrame();
	return uint32_t(std::lround(geometryOf(f, obs_source_get_width(t), obs_source_get_height(t)).height()));
}

// Draws the target the way libobs draws an sRGB-aware source: with sRGB writes on, so a picture
// libobs keeps linear (10-bit video: HEVC Main 10, P010) is encoded back to sRGB instead of being
// stored as is - which showed it much darker and more saturated.
// A plain source that is not sRGB-aware (Linux PipeWire screen capture) samples its texture as is:
// libobs draws it with sRGB writes off, or its colours are encoded twice (washed out, desaturated).
void renderSrgb(obs_source_t *t)
{
	const uint32_t flags = obs_source_get_output_flags(t);
	const bool plain = !(flags & (OBS_SOURCE_SRGB | OBS_SOURCE_ASYNC | OBS_SOURCE_CUSTOM_DRAW));
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(!plain);
	obs_source_video_render(t);
	gs_enable_framebuffer_srgb(previous);
}

void renderFramed(Proxy *p, obs_source_t *t, const VideoProxy::Frame &f, uint32_t w, uint32_t h)
{
	if (!frameEffect) {
		renderSrgb(t);
		return;
	}
	if (!p->texrender)
		p->texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);

	// The picture at its own size, premultiplied (like libobs renders a scene item to a texture).
	gs_texrender_reset(p->texrender);
	if (!gs_texrender_begin(p->texrender, w, h))
		return;
	vec4 clear;
	vec4_zero(&clear);
	gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
	gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
	gs_blend_state_push();
	gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	renderSrgb(t);
	gs_blend_state_pop();
	gs_texrender_end(p->texrender);

	// Border and corners are given in output pixels; the scene scales this picture to fit its box.
	const Geometry g = geometryOf(f, w, h);
	const float pw = g.pw, ph = g.ph, fit = g.fit;

	vec2 size, canvas, offset;
	vec2_set(&size, pw, ph);
	vec2_set(&canvas, g.width(), g.height());
	vec2_set(&offset, g.left, g.top);
	vec4 sides;
	vec4_set(&sides, f.sides[0], f.sides[1], f.sides[2], f.sides[3]);
	vec4 crop;
	vec4_set(&crop, f.cropLeft * pw, f.cropTop * ph, f.cropRight * pw, f.cropBottom * ph);
	vec4 border;
	const float a = f.borderRgba[3];
	vec4_set(&border, f.borderRgba[0] * a, f.borderRgba[1] * a, f.borderRgba[2] * a, a);

	gs_effect_t *e = frameEffect;
	gs_effect_set_texture(gs_effect_get_param_by_name(e, "image"), gs_texrender_get_texture(p->texrender));
	gs_effect_set_vec2(gs_effect_get_param_by_name(e, "size"), &size);
	gs_effect_set_vec2(gs_effect_get_param_by_name(e, "canvas"), &canvas);
	gs_effect_set_vec2(gs_effect_get_param_by_name(e, "offset"), &offset);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, "sides"), &sides);
	gs_effect_set_float(gs_effect_get_param_by_name(e, "outside"), f.outside ? 1.0f : 0.0f);
	vec2 perspective;
	vec2_set(&perspective, f.perspectiveX, f.perspectiveY);
	gs_effect_set_vec2(gs_effect_get_param_by_name(e, "perspective"), &perspective);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, "cropRect"), &crop);
	gs_effect_set_float(gs_effect_get_param_by_name(e, "radius"), f.radius / fit);
	gs_effect_set_float(gs_effect_get_param_by_name(e, "thickness"), f.thickness / fit);
	gs_effect_set_vec4(gs_effect_get_param_by_name(e, "border"), &border);

	// The picture is sampled as stored (already sRGB-encoded bytes): written as is, with sRGB writes off.
	// With them on (the scene draws this source sRGB-aware) it was encoded a second time - washed out,
	// whiter, banded in the dark parts (seen on Linux/GL, 2026-12-05).
	const bool previousSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	while (gs_effect_loop(e, "Draw"))
		gs_draw_sprite(gs_texrender_get_texture(p->texrender), 0, uint32_t(std::lround(g.width())),
			       uint32_t(std::lround(g.height())));
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previousSrgb);
}

void proxyRender(void *data, gs_effect_t *)
{
	auto *p = static_cast<Proxy *>(data);
	OBSSource t = p->content();
	if (!t)
		return;
	const VideoProxy::Frame f = p->currentFrame();
	const uint32_t w = obs_source_get_width(t), h = obs_source_get_height(t);
	if (!w || !h || f.stretchX <= 0.0f || f.stretchY <= 0.0f)
		return;
	if (!f.plain()) {
		renderFramed(p, t, f, w, h);
		return;
	}
	const bool stretched = f.stretchX != 1.0f || f.stretchY != 1.0f;
	if (stretched) {
		gs_matrix_push();
		gs_matrix_scale3f(f.stretchX, f.stretchY, 1.0f);
	}
	renderSrgb(t);
	if (stretched)
		gs_matrix_pop();
}

gs_color_space proxyColorSpace(void *data, size_t count, const gs_color_space *preferred)
{
	auto *p = static_cast<Proxy *>(data);
	OBSSource t = p->content();
	if (!t || !p->currentFrame().plain())
		return GS_CS_SRGB; // the framed path draws through an 8-bit sRGB texture
	return obs_source_get_color_space(t, count, preferred);
}

Proxy *proxyOf(obs_source_t *proxy)
{
	return proxy ? static_cast<Proxy *>(obs_obj_get_data(proxy)) : nullptr;
}

} // namespace

namespace VideoProxy {

bool snapshot(obs_source_t *source, Snapshot *result)
{
	if (!source || !result || std::strcmp(obs_source_get_unversioned_id(source), TypeId)) {
		return false;
	}
	auto *proxy = static_cast<Proxy *>(obs_obj_get_data(source));
	if (!proxy) {
		return false;
	}
	result->content = proxy->content();
	result->frame = proxy->currentFrame();
	const auto g = geometryOf(result->frame, obs_source_get_width(result->content),
				  obs_source_get_height(result->content));
	result->offsetX = g.left;
	result->offsetY = g.top;
	return true;
}

void registerType()
{
	obs_source_info info = {};
	info.id = TypeId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	info.get_name = proxyName;
	info.create = proxyCreate;
	info.destroy = proxyDestroy;
	info.get_width = proxyWidth;
	info.get_height = proxyHeight;
	info.video_render = proxyRender;
	info.video_get_color_space = proxyColorSpace;
	obs_register_source(&info);

	const uint64_t start = os_gettime_ns();
	char *errors = nullptr;
	obs_enter_graphics();
	frameEffect = gs_effect_create(FrameEffect, "obsmix_frame.effect", &errors);
	obs_leave_graphics();
	if (!frameEffect)
		blog(LOG_WARNING, "obsMix: frame effect failed: %s", errors ? errors : "?");
	else
		blog(LOG_INFO, "obsMix: frame effect compiled in %.0f ms", double(os_gettime_ns() - start) / 1e6);
	bfree(errors);
}

obs_source_t *create(obs_source_t *target, const char *name)
{
	obs_source_t *proxy = obs_source_create_private(TypeId, name, nullptr);
	if (proxy)
		setTarget(proxy, target);
	return proxy;
}

void setTarget(obs_source_t *proxy, obs_source_t *target)
{
	if (Proxy *p = proxyOf(proxy)) {
		std::lock_guard<std::mutex> lock(p->mutex);
		p->target = target;
	}
}

void setFrame(obs_source_t *proxy, const Frame &frame)
{
	if (Proxy *p = proxyOf(proxy)) {
		std::lock_guard<std::mutex> lock(p->mutex);
		p->frame = frame;
	}
}

} // namespace VideoProxy
