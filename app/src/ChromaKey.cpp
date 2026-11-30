#include "ChromaKey.hpp"

#include <obs-module.h>
#include <graphics/matrix4.h>

#include <algorithm>
#include <cmath>

namespace {

constexpr const char *Effect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;

uniform float4x4 to_green;   // turns the key colour's hue to green (about the grey axis)
uniform float4x4 from_green; // and back
uniform float key_ratio;     // the key colour's (G - max(R, B)) / G, once turned
uniform float low;           // below this (relative to the key) a pixel is kept...
uniform float high;          // ...above this it is gone; in between, the soft edge
uniform float spill;         // 0..1
uniform float blur;          // edge blur radius, pixels (0 = none)
uniform float shrink;        // edge in (+) / out (-), pixels
uniform float clip_black;    // matte levels: alpha below this is 0...
uniform float clip_white;    // ...above this 1
uniform float view_matte;    // 1: the matte in black and white (adjusting)
uniform float2 pixel_size;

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

float ToNonlinear(float u)
{
	return (u <= 0.0031308) ? (12.92 * u) : ((1.055 * pow(u, 1.0 / 2.4)) - 0.055);
}

float ToLinear(float u)
{
	return (u <= 0.04045) ? (u / 12.92) : pow((u + 0.055) / 1.055, 2.4);
}

float3 Turned(float3 linear_rgb)
{
	float3 c = float3(ToNonlinear(linear_rgb.r), ToNonlinear(linear_rgb.g), ToNonlinear(linear_rgb.b));
	return mul(float4(c, 0.0), to_green).xyz;
}

// 0 = kept, 1 = keyed out.
float KeyedAt(float2 uv)
{
	float4 s = image.Sample(textureSampler, uv);
	float3 rgb = (s.a > 0.0) ? s.rgb / s.a : float3(0.0, 0.0, 0.0);
	float3 c = Turned(rgb);
	float d = c.g - max(c.r, c.b);
	float r = d / max(c.g, 0.04) / key_ratio;
	return saturate((r - low) / max(high - low, 0.001));
}

float4 PSChromaKey(VertData v_in) : TARGET
{
	float4 rgba = image.Sample(textureSampler, v_in.uv);
	rgba.rgb = (rgba.a > 0.0) ? rgba.rgb / rgba.a : float3(0.0, 0.0, 0.0);

	float keyed = KeyedAt(v_in.uv);
	// Edge blur: the matte averaged over a 3x3 grid `blur` pixels apart, the centre counted twice.
	if (blur > 0.0) {
		float2 b = pixel_size * blur;
		float sum = keyed * 2.0;
		sum += KeyedAt(v_in.uv + float2(-b.x, -b.y));
		sum += KeyedAt(v_in.uv + float2(0.0, -b.y));
		sum += KeyedAt(v_in.uv + float2(b.x, -b.y));
		sum += KeyedAt(v_in.uv + float2(-b.x, 0.0));
		sum += KeyedAt(v_in.uv + float2(b.x, 0.0));
		sum += KeyedAt(v_in.uv + float2(-b.x, b.y));
		sum += KeyedAt(v_in.uv + float2(0.0, b.y));
		sum += KeyedAt(v_in.uv + float2(b.x, b.y));
		keyed = sum / 10.0;
	}
	// Shrink: the most keyed (or, growing, the least keyed) of 8 neighbours `shrink` pixels away.
	if (abs(shrink) > 0.0) {
		float2 r = pixel_size * abs(shrink);
		float2 d = r * 0.7071;
		float k1 = KeyedAt(v_in.uv + float2(r.x, 0.0)), k2 = KeyedAt(v_in.uv - float2(r.x, 0.0));
		float k3 = KeyedAt(v_in.uv + float2(0.0, r.y)), k4 = KeyedAt(v_in.uv - float2(0.0, r.y));
		float k5 = KeyedAt(v_in.uv + d), k6 = KeyedAt(v_in.uv - d);
		float k7 = KeyedAt(v_in.uv + float2(d.x, -d.y)), k8 = KeyedAt(v_in.uv + float2(-d.x, d.y));
		float most = max(max(max(k1, k2), max(k3, k4)), max(max(k5, k6), max(k7, k8)));
		float least = min(min(min(k1, k2), min(k3, k4)), min(min(k5, k6), min(k7, k8)));
		keyed = shrink > 0.0 ? max(keyed, most) : min(keyed, least);
	}
	// Matte levels: a grey veil on the screen goes, small holes in the person close.
	float alpha = saturate(((1.0 - keyed) - clip_black) / max(clip_white - clip_black, 0.001));
	keyed = 1.0 - alpha;
	if (view_matte > 0.5)
		return float4(alpha, alpha, alpha, 1.0);
	rgba.a *= 1.0 - keyed;

	// Spill: the key colour above the others comes down; the brightness lost goes back evenly (no
	// dark edge). Inside the person it is limited to the stronger of the other two (a yellow shirt
	// stays yellow); on the edge, where the screen shows through, to their average (no olive line).
	float3 c = Turned(rgba.rgb);
	// "On the edge": keyed here, or screen within ~3 pixels (the spill fringe is opaque).
	float2 far = pixel_size * 2.5;
	float near_screen = max(max(KeyedAt(v_in.uv + float2(far.x, 0.0)), KeyedAt(v_in.uv - float2(far.x, 0.0))),
				max(KeyedAt(v_in.uv + float2(0.0, far.y)), KeyedAt(v_in.uv - float2(0.0, far.y))));
	float edge = saturate(max(keyed * 4.0, near_screen * 2.0));
	float limit = lerp(max(c.r, c.b), (c.r + c.b) * 0.5, edge);
	float excess = max(c.g - limit, 0.0) * spill;
	c.g -= excess;
	c += excess * 0.7152 * 0.6;
	c = saturate(mul(float4(c, 0.0), from_green).xyz);
	rgba.rgb = float3(ToLinear(c.r), ToLinear(c.g), ToLinear(c.b));

	rgba.rgb *= rgba.a;
	return rgba;
}

technique Draw
{
	pass
	{
		vertex_shader = VSDefault(v_in);
		pixel_shader  = PSChromaKey(v_in);
	}
}
)";

struct Filter {
	obs_source_t *context = nullptr;
	gs_effect_t *effect = nullptr;
	gs_eparam_t *toGreen = nullptr, *fromGreen = nullptr, *keyRatio = nullptr, *low = nullptr, *high = nullptr,
		    *spill = nullptr, *blur = nullptr, *shrink = nullptr, *clipBlack = nullptr, *clipWhite = nullptr,
		    *viewMatte = nullptr, *pixelSize = nullptr;
	matrix4 to = {}, from = {};
	float ratio = 1, lowValue = 0.35f, highValue = 0.45f, spillValue = 1, blurValue = 1, shrinkValue = 0, clipBlackValue = 0,
	      clipWhiteValue = 1, matte = 0;
};

// Rotation about the grey axis taking the key colour's hue onto green's.
void hueRotation(float r, float g, float b, matrix4 *to, matrix4 *from, float *ratio)
{
	const double u[3] = {1 / std::sqrt(3.0), 1 / std::sqrt(3.0), 1 / std::sqrt(3.0)};
	auto flat = [&](const double c[3], double out[3]) {
		const double along = c[0] * u[0] + c[1] * u[1] + c[2] * u[2];
		for (int i = 0; i < 3; i++)
			out[i] = c[i] - along * u[i];
	};
	const double key[3] = {r, g, b}, green[3] = {0, 1, 0};
	double pk[3], pg[3];
	flat(key, pk);
	flat(green, pg);
	const double nk = std::sqrt(pk[0] * pk[0] + pk[1] * pk[1] + pk[2] * pk[2]);
	const double ng = std::sqrt(pg[0] * pg[0] + pg[1] * pg[1] + pg[2] * pg[2]);
	double angle = 0;
	if (nk > 1e-6) {
		const double cosA = std::clamp((pk[0] * pg[0] + pk[1] * pg[1] + pk[2] * pg[2]) / (nk * ng), -1.0, 1.0);
		const double cross[3] = {pk[1] * pg[2] - pk[2] * pg[1], pk[2] * pg[0] - pk[0] * pg[2], pk[0] * pg[1] - pk[1] * pg[0]};
		const double sign = cross[0] * u[0] + cross[1] * u[1] + cross[2] * u[2] >= 0 ? 1 : -1;
		angle = sign * std::acos(cosA);
	}
	// Rodrigues: R = cos I + sin [u]x + (1 - cos) u u^T (column-vector form).
	auto rotation = [&](double a, double R[3][3]) {
		const double c = std::cos(a), s = std::sin(a), t = 1 - c;
		const double K[3][3] = {{0, -u[2], u[1]}, {u[2], 0, -u[0]}, {-u[1], u[0], 0}};
		for (int i = 0; i < 3; i++)
			for (int j = 0; j < 3; j++)
				R[i][j] = (i == j ? c : 0) + s * K[i][j] + t * u[i] * u[j];
	};
	double R[3][3], Ri[3][3];
	rotation(angle, R);
	rotation(-angle, Ri);
	auto store = [](const double M[3][3], matrix4 *out) {
		// The shader reads the uploaded rows as columns (HLSL column-major; libobs does not transpose
		// effect matrices), so mul(float4(c, 0), M) gives M c with M's rows stored as they are.
		vec4_set(&out->x, float(M[0][0]), float(M[0][1]), float(M[0][2]), 0);
		vec4_set(&out->y, float(M[1][0]), float(M[1][1]), float(M[1][2]), 0);
		vec4_set(&out->z, float(M[2][0]), float(M[2][1]), float(M[2][2]), 0);
		vec4_set(&out->t, 0, 0, 0, 1);
	};
	store(R, to);
	store(Ri, from);
	// The key colour itself, turned: how much greener than the rest it is.
	double turned[3];
	for (int i = 0; i < 3; i++)
		turned[i] = R[i][0] * r + R[i][1] * g + R[i][2] * b;
	const double d = turned[1] - std::max(turned[0], turned[2]);
	*ratio = float(std::max(0.05, d / std::max(turned[1], 0.04)));
}

void update(void *data, obs_data_t *settings)
{
	auto *f = static_cast<Filter *>(data);
	const uint32_t colour = uint32_t(obs_data_get_int(settings, "key_color"));
	const float r = float(colour & 0xFF) / 255.0f, g = float((colour >> 8) & 0xFF) / 255.0f,
		    b = float((colour >> 16) & 0xFF) / 255.0f;
	hueRotation(r, g, b, &f->to, &f->from, &f->ratio);
	const double tolerance = std::clamp(double(obs_data_get_int(settings, "tolerance")), 0.0, 100.0) / 100.0;
	const double softness = std::clamp(double(obs_data_get_int(settings, "softness")), 0.0, 100.0) / 100.0;
	f->highValue = float(1.0 - tolerance);
	f->lowValue = float(1.0 - tolerance - softness);
	f->spillValue = float(std::clamp(double(obs_data_get_int(settings, "spill")), 0.0, 100.0) / 100.0);
	f->blurValue = float(std::clamp(obs_data_get_int(settings, "edge_blur"), 0LL, 10LL));
	f->shrinkValue = float(std::clamp(obs_data_get_int(settings, "shrink"), -10LL, 10LL));
	f->clipBlackValue = float(std::clamp(double(obs_data_get_int(settings, "clip_black")), 0.0, 100.0) / 100.0);
	f->clipWhiteValue = float(std::clamp(double(obs_data_get_int(settings, "clip_white")), 0.0, 100.0) / 100.0);
	f->matte = obs_data_get_bool(settings, "view_matte") ? 1.0f : 0.0f;
}

void defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "key_color", 0xFF00FF00);
	obs_data_set_default_int(settings, "tolerance", ChromaKey::DefaultTolerance);
	obs_data_set_default_int(settings, "softness", ChromaKey::DefaultSoftness);
	obs_data_set_default_int(settings, "spill", ChromaKey::DefaultSpill);
	obs_data_set_default_int(settings, "edge_blur", 1);
	obs_data_set_default_int(settings, "clip_white", 100);
}

void *create(obs_data_t *settings, obs_source_t *context)
{
	auto *f = new Filter;
	f->context = context;
	obs_enter_graphics();
	char *errors = nullptr;
	f->effect = gs_effect_create(Effect, "obsmix_chroma_key.effect", &errors);
	if (!f->effect)
		blog(LOG_ERROR, "[obsMix] chroma key effect: %s", errors ? errors : "?");
	bfree(errors);
	if (f->effect) {
		f->toGreen = gs_effect_get_param_by_name(f->effect, "to_green");
		f->fromGreen = gs_effect_get_param_by_name(f->effect, "from_green");
		f->keyRatio = gs_effect_get_param_by_name(f->effect, "key_ratio");
		f->low = gs_effect_get_param_by_name(f->effect, "low");
		f->high = gs_effect_get_param_by_name(f->effect, "high");
		f->spill = gs_effect_get_param_by_name(f->effect, "spill");
		f->blur = gs_effect_get_param_by_name(f->effect, "blur");
		f->shrink = gs_effect_get_param_by_name(f->effect, "shrink");
		f->clipBlack = gs_effect_get_param_by_name(f->effect, "clip_black");
		f->clipWhite = gs_effect_get_param_by_name(f->effect, "clip_white");
		f->viewMatte = gs_effect_get_param_by_name(f->effect, "view_matte");
		f->pixelSize = gs_effect_get_param_by_name(f->effect, "pixel_size");
	}
	obs_leave_graphics();
	update(f, settings);
	return f;
}

void destroy(void *data)
{
	auto *f = static_cast<Filter *>(data);
	obs_enter_graphics();
	gs_effect_destroy(f->effect);
	obs_leave_graphics();
	delete f;
}

const enum gs_color_space Spaces[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};

void render(void *data, gs_effect_t *)
{
	auto *f = static_cast<Filter *>(data);
	obs_source_t *target = obs_filter_get_target(f->context);
	const enum gs_color_space space = obs_source_get_color_space(target, OBS_COUNTOF(Spaces), Spaces);
	if (!f->effect || space == GS_CS_709_EXTENDED) { // HDR: left as it is
		obs_source_skip_video_filter(f->context);
		return;
	}
	if (!obs_source_process_filter_begin_with_color_space(f->context, gs_get_format_from_space(space), space,
							      OBS_ALLOW_DIRECT_RENDERING))
		return;
	const uint32_t w = obs_source_get_base_width(target), h = obs_source_get_base_height(target);
	vec2 pixel;
	vec2_set(&pixel, 1.0f / float(std::max(w, 1u)), 1.0f / float(std::max(h, 1u)));
	gs_effect_set_matrix4(f->toGreen, &f->to);
	gs_effect_set_matrix4(f->fromGreen, &f->from);
	gs_effect_set_float(f->keyRatio, f->ratio);
	gs_effect_set_float(f->low, f->lowValue);
	gs_effect_set_float(f->high, f->highValue);
	gs_effect_set_float(f->spill, f->spillValue);
	gs_effect_set_float(f->blur, f->blurValue);
	gs_effect_set_float(f->shrink, f->shrinkValue);
	gs_effect_set_float(f->clipBlack, f->clipBlackValue);
	gs_effect_set_float(f->clipWhite, f->clipWhiteValue);
	gs_effect_set_float(f->viewMatte, f->matte);
	gs_effect_set_vec2(f->pixelSize, &pixel);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	obs_source_process_filter_end(f->context, f->effect, 0, 0);
	gs_blend_state_pop();
}

enum gs_color_space colorSpace(void *data, size_t, const enum gs_color_space *)
{
	auto *f = static_cast<Filter *>(data);
	return obs_source_get_color_space(obs_filter_get_target(f->context), OBS_COUNTOF(Spaces), Spaces); // as it gets it
}

const char *name(void *)
{
	return "obsMix Chroma Key";
}

} // namespace

void ChromaKey::registerFilter()
{
	obs_source_info info = {};
	info.id = FilterId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB;
	info.get_name = name;
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.get_defaults = defaults;
	info.video_render = render;
	info.video_get_color_space = colorSpace;
	obs_register_source(&info);
}
