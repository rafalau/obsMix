#include "ShaderTransitions.hpp"

#include <obs-module.h>

#include <atomic>
#include <cstring>

namespace {

// One effect, a technique per transition. tex_a = what is on air, tex_b = what comes in, t = 0..1.
// Pictures outside their place are transparent (the Output shows black behind).
constexpr const char *Effect = R"(
uniform float4x4 ViewProj;
uniform texture2d tex_a;
uniform texture2d tex_b;
uniform float t;
uniform float has_a;
uniform float has_b;
uniform float aspect;

sampler_state textureSampler {
	Filter    = Linear;
	AddressU  = Clamp;
	AddressV  = Clamp;
};

struct VertData {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};

VertData VSDefault(VertData v_in)
{
	VertData vert_out;
	vert_out.pos = mul(float4(v_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = v_in.uv;
	return vert_out;
}

float inside(float2 uv)
{
	return step(0.0, uv.x) * step(uv.x, 1.0) * step(0.0, uv.y) * step(uv.y, 1.0);
}

float4 A(float2 uv) { return tex_a.Sample(textureSampler, uv) * (inside(uv) * has_a); }
float4 B(float2 uv) { return tex_b.Sample(textureSampler, uv) * (inside(uv) * has_b); }

float ease(float x) { return x * x * (3.0 - 2.0 * x); }

float4 over(float4 top, float4 under) { return top + under * (1.0 - top.a); }

// Where uv falls in a picture centred at p, scaled by s and turned by angle (radians).
float2 place(float2 uv, float2 p, float s, float angle)
{
	float2 d = uv - p;
	d.x = d.x * aspect;
	float c = cos(angle);
	float n = sin(angle);
	d = float2(d.x * c + d.y * n, -d.x * n + d.y * c);
	d.x = d.x / aspect;
	return d / s + float2(0.5, 0.5);
}

// Zoom: the new picture grows out of the centre over the old one.
float4 PSZoom(VertData v_in) : TARGET
{
	float e = ease(t);
	float4 b = B(place(v_in.uv, float2(0.5, 0.5), max(e, 0.001), 0.0));
	return over(b, A(v_in.uv) * (1.0 - 0.4 * e));
}

// A picture zoomed by s around the centre, blurred towards the centre by amount k.
float4 zoomBlur(float2 uv, float s, float k, float which)
{
	float2 d = (uv - float2(0.5, 0.5)) / s;
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	float2 q;
	q = float2(0.5, 0.5) + d * (1.0 - k * 0.000); sum += which > 0.5 ? B(q) : A(q);
	q = float2(0.5, 0.5) + d * (1.0 - k * 0.015); sum += which > 0.5 ? B(q) : A(q);
	q = float2(0.5, 0.5) + d * (1.0 - k * 0.030); sum += which > 0.5 ? B(q) : A(q);
	q = float2(0.5, 0.5) + d * (1.0 - k * 0.045); sum += which > 0.5 ? B(q) : A(q);
	q = float2(0.5, 0.5) + d * (1.0 - k * 0.060); sum += which > 0.5 ? B(q) : A(q);
	q = float2(0.5, 0.5) + d * (1.0 - k * 0.075); sum += which > 0.5 ? B(q) : A(q);
	q = float2(0.5, 0.5) + d * (1.0 - k * 0.090); sum += which > 0.5 ? B(q) : A(q);
	q = float2(0.5, 0.5) + d * (1.0 - k * 0.105); sum += which > 0.5 ? B(q) : A(q);
	return sum / 8.0;
}

// Cross Zoom: the old picture rushes in (blurred), the new one comes out of it.
float4 PSCrossZoom(VertData v_in) : TARGET
{
	float k = sin(t * 3.14159265);
	float4 c;
	if (t < 0.5)
		c = zoomBlur(v_in.uv, 1.0 + 3.0 * ease(t * 2.0), k, 0.0);
	else
		c = zoomBlur(v_in.uv, 1.0 + 3.0 * (1.0 - ease(t * 2.0 - 1.0)), k, 1.0);
	c.rgb = c.rgb + float3(1.0, 1.0, 1.0) * (0.25 * k * k) * c.a;
	return c;
}

// Fly: the old picture flies away to the left and shrinks, the new one flies in from the right.
float4 PSFly(VertData v_in) : TARGET
{
	float e = ease(t);
	float4 a = A(place(v_in.uv, float2(0.5 - 1.1 * e, 0.5), 1.0 - 0.35 * e, 0.0));
	float4 b = B(place(v_in.uv, float2(0.5 + 1.1 * (1.0 - e), 0.5), 0.65 + 0.35 * e, 0.0));
	return over(b, a);
}

// Fly Rotate: as Fly, both pictures turning as they go.
float4 PSFlyRotate(VertData v_in) : TARGET
{
	float e = ease(t);
	float4 a = A(place(v_in.uv, float2(0.5 - 1.1 * e, 0.5), 1.0 - 0.35 * e, -0.9 * e));
	float4 b = B(place(v_in.uv, float2(0.5 + 1.1 * (1.0 - e), 0.5), 0.65 + 0.35 * e, 0.9 * (1.0 - e)));
	return over(b, a);
}

// Merge: a soft cross-dissolve, the old picture drifting forward and the new one settling in.
float4 PSMerge(VertData v_in) : TARGET
{
	float e = ease(t);
	float4 a = A(place(v_in.uv, float2(0.5, 0.5), 1.0 + 0.08 * e, 0.0));
	float4 b = B(place(v_in.uv, float2(0.5, 0.5), 0.92 + 0.08 * e, 0.0));
	return lerp(a, b, e);
}

// A box turning about its vertical axis: the old picture on the front face, the new one on the
// right face, which ends up in front. push moves the box away (Cube Zoom: well away, mid-turn).
float4 cube(float2 uv, float push)
{
	float e = ease(t);
	float h = aspect * 0.5;
	float eye = 2.0;
	float3 o = float3(0.0, 0.0, -eye);
	float3 d = float3((uv.x - 0.5) * aspect, uv.y - 0.5, eye);
	float th = e * 1.5707963;
	float c = cos(th);
	float n = sin(th);
	float3 centre = float3(0.0, 0.0, h + push * sin(t * 3.14159265));
	float3 dn = normalize(d);

	float best = 1e9;
	float4 colour = float4(0.0, 0.0, 0.0, 0.0);

	// Old picture: the face whose normal starts towards the eye.
	float3 na = float3(-n, 0.0, -c);
	float da = dot(d, na);
	if (da < 0.0) {
		float s = dot(centre + na * h - o, na) / da;
		float3 l = o + d * s - centre;
		float lx = l.x * c - l.z * n;
		if (abs(lx) <= h && abs(l.y) <= 0.5 && s < best) {
			best = s;
			colour = A(float2(lx / aspect + 0.5, l.y + 0.5)) * (0.45 + 0.55 * clamp(-dot(dn, na), 0.0, 1.0));
		}
	}
	// New picture: the face on the right, turning to the front.
	float3 nb = float3(c, 0.0, -n);
	float db = dot(d, nb);
	if (db < 0.0) {
		float s = dot(centre + nb * h - o, nb) / db;
		float3 l = o + d * s - centre;
		float lz = l.x * n + l.z * c;
		if (abs(lz) <= h && abs(l.y) <= 0.5 && s < best) {
			best = s;
			colour = B(float2(lz / aspect + 0.5, l.y + 0.5)) * (0.45 + 0.55 * clamp(-dot(dn, nb), 0.0, 1.0));
		}
	}
	return colour;
}

float4 PSCube(VertData v_in) : TARGET { return cube(v_in.uv, 0.45 * aspect); }
float4 PSCubeZoom(VertData v_in) : TARGET { return cube(v_in.uv, 1.6 * aspect); }

technique Zoom { pass { vertex_shader = VSDefault(v_in); pixel_shader = PSZoom(v_in); } }
technique CrossZoom { pass { vertex_shader = VSDefault(v_in); pixel_shader = PSCrossZoom(v_in); } }
technique Fly { pass { vertex_shader = VSDefault(v_in); pixel_shader = PSFly(v_in); } }
technique FlyRotate { pass { vertex_shader = VSDefault(v_in); pixel_shader = PSFlyRotate(v_in); } }
technique Merge { pass { vertex_shader = VSDefault(v_in); pixel_shader = PSMerge(v_in); } }
technique Cube { pass { vertex_shader = VSDefault(v_in); pixel_shader = PSCube(v_in); } }
technique CubeZoom { pass { vertex_shader = VSDefault(v_in); pixel_shader = PSCubeZoom(v_in); } }
)";

struct Mode {
	const char *id;
	const char *technique;
	const char *name;
};

const Mode Modes[] = {
	{"obsmix_zoom_transition", "Zoom", "obsMix Zoom"},
	{"obsmix_cross_zoom_transition", "CrossZoom", "obsMix Cross Zoom"},
	{"obsmix_fly_transition", "Fly", "obsMix Fly"},
	{"obsmix_fly_rotate_transition", "FlyRotate", "obsMix Fly Rotate"},
	{"obsmix_merge_transition", "Merge", "obsMix Merge"},
	{"obsmix_cube_transition", "Cube", "obsMix Cube"},
	{"obsmix_cube_zoom_transition", "CubeZoom", "obsMix Cube Zoom"},
};

std::atomic<int> compiled{0}; // effects made (for --selftest)
std::atomic<int> failed{0};

struct Transition {
	obs_source_t *source = nullptr;
	const Mode *mode = nullptr;
	gs_effect_t *effect = nullptr;
	gs_eparam_t *a = nullptr, *b = nullptr, *time = nullptr, *hasA = nullptr, *hasB = nullptr, *aspect = nullptr;
};

void *create(obs_data_t *, obs_source_t *source)
{
	auto *tr = new Transition;
	tr->source = source;
	// type_data is the Mode (set at registration).
	for (const Mode &m : Modes)
		if (strcmp(obs_source_get_unversioned_id(source), m.id) == 0)
			tr->mode = &m;
	obs_enter_graphics();
	char *errors = nullptr;
	tr->effect = gs_effect_create(Effect, "obsmix_transitions.effect", &errors);
	if (!tr->effect) {
		blog(LOG_ERROR, "[obsMix] transition effect: %s", errors ? errors : "?");
		failed++;
	} else {
		compiled++;
		tr->a = gs_effect_get_param_by_name(tr->effect, "tex_a");
		tr->b = gs_effect_get_param_by_name(tr->effect, "tex_b");
		tr->time = gs_effect_get_param_by_name(tr->effect, "t");
		tr->hasA = gs_effect_get_param_by_name(tr->effect, "has_a");
		tr->hasB = gs_effect_get_param_by_name(tr->effect, "has_b");
		tr->aspect = gs_effect_get_param_by_name(tr->effect, "aspect");
	}
	bfree(errors);
	obs_leave_graphics();
	return tr;
}

void destroy(void *data)
{
	auto *tr = static_cast<Transition *>(data);
	if (tr->effect) {
		obs_enter_graphics();
		gs_effect_destroy(tr->effect);
		obs_leave_graphics();
	}
	delete tr;
}

void draw(void *data, gs_texture_t *a, gs_texture_t *b, float t, uint32_t cx, uint32_t cy)
{
	auto *tr = static_cast<Transition *>(data);
	if (!tr->effect || !tr->mode || (!a && !b))
		return;
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	// A missing side (nothing on air yet) is bound to the other texture and masked out.
	gs_effect_set_texture_srgb(tr->a, a ? a : b);
	gs_effect_set_texture_srgb(tr->b, b ? b : a);
	gs_effect_set_float(tr->hasA, a ? 1.0f : 0.0f);
	gs_effect_set_float(tr->hasB, b ? 1.0f : 0.0f);
	gs_effect_set_float(tr->time, t);
	gs_effect_set_float(tr->aspect, cy ? float(cx) / float(cy) : 16.0f / 9.0f);
	while (gs_effect_loop(tr->effect, tr->mode->technique))
		gs_draw_sprite(nullptr, 0, cx, cy);
	gs_enable_framebuffer_srgb(previous);
}

void render(void *data, gs_effect_t *)
{
	auto *tr = static_cast<Transition *>(data);
	const bool previous = gs_set_linear_srgb(true);
	obs_transition_video_render2(tr->source, draw, nullptr);
	gs_set_linear_srgb(previous);
}

float mixA(void *, float t)
{
	return 1.0f - t;
}

float mixB(void *, float t)
{
	return t;
}

bool audio(void *data, uint64_t *ts, obs_source_audio_mix *mix, uint32_t mixers, size_t channels, size_t rate)
{
	auto *tr = static_cast<Transition *>(data);
	return obs_transition_audio_render(tr->source, ts, mix, mixers, channels, rate, mixA, mixB);
}

gs_color_space colorSpace(void *data, size_t count, const gs_color_space *preferred)
{
	auto *tr = static_cast<Transition *>(data);
	const gs_color_space own = obs_transition_video_get_color_space(tr->source);
	gs_color_space space = own;
	for (size_t i = 0; i < count; i++) {
		space = preferred[i];
		if (space == own)
			break;
	}
	return space;
}

} // namespace

void ShaderTransitions::registerSources()
{
	for (const Mode &m : Modes) {
		obs_source_info info = {};
		info.id = m.id;
		info.type = OBS_SOURCE_TYPE_TRANSITION;
		info.type_data = const_cast<Mode *>(&m);
		info.get_name = [](void *typeData) { return static_cast<const Mode *>(typeData)->name; };
		info.create = create;
		info.destroy = destroy;
		info.video_render = render;
		info.audio_render = audio;
		info.video_get_color_space = colorSpace;
		obs_register_source(&info);
	}
}

int ShaderTransitions::compiledCount()
{
	return compiled.load();
}

int ShaderTransitions::failedCount()
{
	return failed.load();
}
