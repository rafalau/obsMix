#include "SafeAreas.hpp"

#include <QCoreApplication>

#include <algorithm>
#include <cmath>
#include <initializer_list>

#include <obs.h>
#include <graphics/vec4.h>

namespace SafeAreas {

QList<Flag> all()
{
	return {Broadcast, Percent, Grid3, Grid4, Square, Vertical};
}

QString name(Flag flag)
{
	switch (flag) {
	case Broadcast:
		return QCoreApplication::translate("SafeAreas", "Safe Areas (EBU / SMPTE)");
	case Percent:
		return QCoreApplication::translate("SafeAreas", "80% / 90%");
	case Grid3:
		return QCoreApplication::translate("SafeAreas", "Grid 3 x 3");
	case Grid4:
		return QCoreApplication::translate("SafeAreas", "Grid 4 x 4");
	case Square:
		return QCoreApplication::translate("SafeAreas", "Square (1:1)");
	case Vertical:
		return QCoreApplication::translate("SafeAreas", "Vertical (9:16)");
	}
	return {};
}

namespace {

// Solid rectangles drawn with the sprite of libobs (no vertex buffers made per frame): a line is a
// rectangle one pixel wide.
struct Painter {
	gs_effect_t *solid = obs_get_base_effect(OBS_EFFECT_SOLID);
	gs_eparam_t *colour = gs_effect_get_param_by_name(solid, "color");

	vec4 current;

	void setColour(float r, float g, float b, float a) { vec4_set(&current, r, g, b, a); }
	void fill(float x0, float y0, float x1, float y1)
	{
		const uint32_t w = uint32_t(std::lround(x1 - x0)), h = uint32_t(std::lround(y1 - y0));
		if (!w || !h)
			return;
		// Set again for every draw: libobs does not keep an effect's parameters from one draw to the next.
		gs_effect_set_vec4(colour, &current);
		gs_matrix_push();
		gs_matrix_translate3f(std::round(x0), std::round(y0), 0.0f);
		while (gs_effect_loop(solid, "Solid"))
			gs_draw_sprite(nullptr, 0, w, h);
		gs_matrix_pop();
	}
	void hline(float x0, float x1, float y) { fill(x0, std::round(y), x1, std::round(y) + 1.0f); }
	void vline(float x, float y0, float y1) { fill(std::round(x), y0, std::round(x) + 1.0f, y1); }
	void frame(float x0, float y0, float x1, float y1)
	{
		hline(x0, x1, y0);
		hline(x0, x1, y1);
		vline(x0, y0, y1);
		vline(x1, y0, y1 + 1.0f);
	}
};

} // namespace

void draw(uint32_t flags, int w, int h)
{
	if (!flags || w < 8 || h < 8)
		return;
	gs_projection_push();
	gs_ortho(0.0f, float(w), 0.0f, float(h), -100.0f, 100.0f);
	gs_blend_state_push();
	gs_enable_blending(true);
	gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);
	Painter p;
	const float W = float(w - 1), H = float(h - 1);
	auto inset = [&](float fraction) { // a frame `fraction` of the picture, centred
		const float dx = W * (1.0f - fraction) / 2.0f, dy = H * (1.0f - fraction) / 2.0f;
		p.frame(dx, dy, W - dx, H - dy);
	};

	// Portrait: what is cut off is darkened, so the part that stays on air is plain to see.
	if (flags & Vertical) {
		const float vw = float(h) * 9.0f / 16.0f, x0 = (float(w) - vw) / 2.0f, x1 = x0 + vw;
		p.setColour(0.0f, 0.0f, 0.0f, 0.45f);
		p.fill(0.0f, 0.0f, x0, float(h));
		p.fill(x1, 0.0f, float(w), float(h));
		p.setColour(1.0f, 0.82f, 0.2f, 0.95f); // amber: the portrait edges
		p.vline(x0, 0.0f, float(h));
		p.vline(x1 - 1.0f, 0.0f, float(h));
	}
	if (flags & Square) {
		const float s = float(h), x0 = (float(w) - s) / 2.0f;
		p.setColour(0.35f, 0.85f, 1.0f, 0.9f); // cyan
		p.vline(x0, 0.0f, float(h));
		p.vline(x0 + s - 1.0f, 0.0f, float(h));
	}
	p.setColour(1.0f, 1.0f, 1.0f, 0.75f);
	auto grid = [&](int n) {
		for (int i = 1; i < n; i++) {
			p.vline(W * float(i) / float(n), 0.0f, float(h));
			p.hline(0.0f, float(w), H * float(i) / float(n));
		}
	};
	if (flags & Grid3)
		grid(3);
	if (flags & Grid4)
		grid(4);
	if (flags & Percent) {
		inset(0.8f);
		inset(0.9f);
	}
	if (flags & Broadcast) {
		inset(0.93f); // action safe
		inset(0.90f); // title safe
		const float cx = W / 2, cy = H / 2, arm = std::max(6.0f, H / 40.0f);
		p.hline(cx - arm, cx + arm + 1.0f, cy);
		p.vline(cx, cy - arm, cy + arm + 1.0f);
	}
	gs_blend_state_pop();
	gs_projection_pop();
}

} // namespace SafeAreas
