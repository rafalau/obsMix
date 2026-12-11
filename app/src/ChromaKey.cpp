#include "ChromaKey.hpp"

#include <obs-module.h>
#include <graphics/matrix4.h>

#include <algorithm>
#include <cmath>

namespace {

// Everything is measured on the picture's sRGB values (as the video arrives), with the key colour's
// hue turned onto green first, so one formula serves any screen colour.
constexpr const char *Effect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;

uniform float4x4 to_green;   // turns the key colour's hue to green (about the grey axis)
uniform float4x4 from_green; // and back
uniform float3 key_low;      // hard key: the key colour minus the tolerance of each channel...
uniform float3 key_high;     // ...plus it
uniform float key_gap;       // hard key: green above red and blue by this much too (0 = not checked)
uniform float filter_on;     // 1: the colour-difference key (the main one)
uniform float spread;        // how far above "expected" green a pixel is fully gone (1 - threshold)
uniform float plain_average; // 1: blue screen, the other channels' plain average
uniform float anti_alias;    // 0 off, 1 low (edge pulled in), 2 medium (3x3 blur), 3 high (5x5 blur)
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

// The keyed pixel: sRGB colour (spill taken off) and alpha, not premultiplied.
float4 KeyedAt(float2 uv)
{
	float4 s = image.Sample(textureSampler, uv);
	float3 lin = (s.a > 0.0) ? s.rgb / s.a : float3(0.0, 0.0, 0.0);
	float3 n = float3(ToNonlinear(lin.r), ToNonlinear(lin.g), ToNonlinear(lin.b));
	float3 c = mul(float4(n, 0.0), to_green).xyz;
	float alpha = s.a;

	// Hard key: inside the key colour's tolerance box (and, with a gap, clearly green) is gone.
	// (step: a vector compared with >= does not compile in OpenGL's GLSL)
	float3 inside = step(key_low, n) * step(n, key_high);
	if (min(min(inside.r, inside.g), inside.b) > 0.5 &&
	    (key_gap <= 0.0 || (c.g > c.r + key_gap && c.g > c.b + key_gap)))
		return float4(n, 0.0);

	if (filter_on > 0.5) {
		// Green a pixel "should" have from its other two channels; a yellow or a light blue
		// (very different red and blue) is allowed more of it, so it is not taken for the screen.
		float hi = max(c.r, c.b);
		float lo = min(c.r, c.b);
		float expected = (c.r + c.b) * 0.5 + ((plain_average > 0.5) ? 0.0 : (hi - lo) * (hi - lo) * 0.5);
		float extra = c.g - expected;
		if (extra > 0.0) {
			// Cubic: a little extra green keeps the pixel solid, then it falls fast (firm edge,
			// no holes in the person); dark pixels cannot have much, so shadows and hair stay.
			float x = extra / spread;
			alpha *= saturate(1.0 - 2.0 * x * x * x);
			// Spill: the extra green shared out equally, brightness kept (no dark or olive edge).
			float third = extra / 3.0;
			c = float3(c.r + third, expected + third, c.b + third);
		}
	}
	n = saturate(mul(float4(c, 0.0), from_green).xyz);
	return float4(n, alpha);
}

// 1 when that neighbour is fully keyed.
float GoneAt(float2 uv, float x, float y)
{
	return (KeyedAt(uv + float2(x, y) * pixel_size).a <= 0.0) ? 1.0 : 0.0;
}

// Offset of grid point i (of 3 or 5) in pixels: 0, then 1.5 and 2.5 either side.
float GridOffset(int i, int size)
{
	float f = float(i - size / 2);
	return (f == 0.0) ? 0.0 : sign(f) * (abs(f) + 0.5);
}

float4 Premultiplied(float4 p)
{
	return float4(p.rgb * p.a, p.a);
}

float4 BlurSum3(float2 uv)
{
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	for (int y = 0; y < 3; y++)
		for (int x = 0; x < 3; x++)
			sum += Premultiplied(KeyedAt(uv + float2(GridOffset(x, 3), GridOffset(y, 3)) * pixel_size));
	return sum;
}

float4 BlurSum5(float2 uv)
{
	float4 sum = float4(0.0, 0.0, 0.0, 0.0);
	for (int y = 0; y < 5; y++)
		for (int x = 0; x < 5; x++)
			sum += Premultiplied(KeyedAt(uv + float2(GridOffset(x, 5), GridOffset(y, 5)) * pixel_size));
	return sum;
}

float4 PSChromaKey(VertData v_in) : TARGET
{
	float4 k = KeyedAt(v_in.uv);
	if (anti_alias > 0.5 && anti_alias < 1.5) {
		// Low: each fully keyed pixel among 16 around (up to 2 px) takes a little off the edge.
		float gone = GoneAt(v_in.uv, -2.0, -2.0) + GoneAt(v_in.uv, 0.0, -2.0) + GoneAt(v_in.uv, 2.0, -2.0) +
			     GoneAt(v_in.uv, -1.0, -1.0) + GoneAt(v_in.uv, 0.0, -1.0) + GoneAt(v_in.uv, 1.0, -1.0) +
			     GoneAt(v_in.uv, -2.0, 0.0) + GoneAt(v_in.uv, -1.0, 0.0) + GoneAt(v_in.uv, 1.0, 0.0) +
			     GoneAt(v_in.uv, 2.0, 0.0) + GoneAt(v_in.uv, -1.0, 1.0) + GoneAt(v_in.uv, 0.0, 1.0) +
			     GoneAt(v_in.uv, 1.0, 1.0) + GoneAt(v_in.uv, -2.0, 2.0) + GoneAt(v_in.uv, 0.0, 2.0) +
			     GoneAt(v_in.uv, 2.0, 2.0);
		k.a *= saturate(1.0 - gone * 0.118);
	} else if (anti_alias > 1.5) {
		// Medium / high: where the edge is, the keyed picture averaged over 3x3 / 5x5 points
		// (1.5 and 2.5 px apart); where everything around is solid, left sharp.
		float count = 9.0;
		float4 sum;
		if (anti_alias > 2.5) {
			count = 25.0;
			sum = BlurSum5(v_in.uv);
		} else {
			sum = BlurSum3(v_in.uv);
		}
		if (sum.a < count - 0.001) {
			sum /= count;
			k = float4((sum.a > 0.0) ? sum.rgb / sum.a : k.rgb, sum.a);
		}
	}
	if (view_matte > 0.5)
		return float4(k.a, k.a, k.a, 1.0);
	float3 lin = float3(ToLinear(k.r), ToLinear(k.g), ToLinear(k.b));
	return float4(lin * k.a, k.a);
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
	gs_eparam_t *toGreen = nullptr, *fromGreen = nullptr, *keyLow = nullptr, *keyHigh = nullptr, *keyGap = nullptr,
		    *filterOn = nullptr, *spread = nullptr, *plainAverage = nullptr, *antiAlias = nullptr, *viewMatte = nullptr,
		    *pixelSize = nullptr;
	matrix4 to = {}, from = {};
	vec3 low = {}, high = {};
	float gap = 0, filter = 1, spreadValue = 0.3f, plain = 0, aa = 0, matte = 0;
};

// Rotation about the grey axis taking the key colour's hue onto green's.
void hueRotation(float r, float g, float b, matrix4 *to, matrix4 *from)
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
}

float channelTolerance(obs_data_t *settings, const char *name)
{
	return float(std::clamp(obs_data_get_int(settings, name), 0LL, 255LL)) / 255.0f;
}

void update(void *data, obs_data_t *settings)
{
	auto *f = static_cast<Filter *>(data);
	const uint32_t colour = uint32_t(obs_data_get_int(settings, "key_color"));
	const float r = float(colour & 0xFF) / 255.0f, g = float((colour >> 8) & 0xFF) / 255.0f,
		    b = float((colour >> 16) & 0xFF) / 255.0f;
	hueRotation(r, g, b, &f->to, &f->from);
	const float tr = channelTolerance(settings, "tolerance_red"), tg = channelTolerance(settings, "tolerance_green"),
		    tb = channelTolerance(settings, "tolerance_blue");
	vec3_set(&f->low, r - tr, g - tg, b - tb);
	vec3_set(&f->high, r + tr, g + tg, b + tb);
	f->gap = float(std::clamp(obs_data_get_int(settings, "key_gap"), 0LL, 64LL)) / 255.0f;
	f->filter = obs_data_get_bool(settings, "filter") ? 1.0f : 0.0f;
	const double threshold = std::clamp(double(obs_data_get_int(settings, "threshold")), 0.0, 100.0) / 100.0;
	f->spreadValue = float(std::max(0.01, 1.0 - threshold));
	f->plain = (b > r && b > g) ? 1.0f : 0.0f;
	f->aa = float(std::clamp(obs_data_get_int(settings, "anti_alias"), 0LL, 3LL));
	f->matte = obs_data_get_bool(settings, "view_matte") ? 1.0f : 0.0f;
}

void defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "key_color", 0xFF00FF00);
	obs_data_set_default_bool(settings, "filter", true);
	obs_data_set_default_int(settings, "threshold", ChromaKey::DefaultThreshold);
	obs_data_set_default_int(settings, "key_gap", ChromaKey::DefaultKeyGap);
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
		f->keyLow = gs_effect_get_param_by_name(f->effect, "key_low");
		f->keyHigh = gs_effect_get_param_by_name(f->effect, "key_high");
		f->keyGap = gs_effect_get_param_by_name(f->effect, "key_gap");
		f->filterOn = gs_effect_get_param_by_name(f->effect, "filter_on");
		f->spread = gs_effect_get_param_by_name(f->effect, "spread");
		f->plainAverage = gs_effect_get_param_by_name(f->effect, "plain_average");
		f->antiAlias = gs_effect_get_param_by_name(f->effect, "anti_alias");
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
	gs_effect_set_vec3(f->keyLow, &f->low);
	gs_effect_set_vec3(f->keyHigh, &f->high);
	gs_effect_set_float(f->keyGap, f->gap);
	gs_effect_set_float(f->filterOn, f->filter);
	gs_effect_set_float(f->spread, f->spreadValue);
	gs_effect_set_float(f->plainAverage, f->plain);
	gs_effect_set_float(f->antiAlias, f->aa);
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
