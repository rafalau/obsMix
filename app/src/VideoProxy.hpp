#pragma once

#include <obs.hpp>

// The video-only proxy ("obsmix_video_proxy") that puts an input's picture in a scene without its
// audio (the audio goes only through the AudioEngine mixer). It also applies the input's
// Position page (docs/16): stretch (Zoom X/Y), crop, border and rounded corners. Plain pictures
// are drawn straight through; only a cropped / bordered one goes through a texture and a shader.
//
// A proxy may target another proxy: it then shows that proxy's content (what it targets), not its
// frame. Layers use this, so a layer follows a List input as it moves from item to item.
namespace VideoProxy {

struct Frame {
	float stretchX = 1.0f, stretchY = 1.0f;          // the picture's size is multiplied by these
	float cropLeft = 0.0f, cropTop = 0.0f;            // the visible part, as fractions of the picture
	float cropRight = 1.0f, cropBottom = 1.0f;
	float boxWidth = 0.0f, boxHeight = 0.0f;          // the box the scene fits it into (output pixels)
	float borderRgba[4] = {1.0f, 1.0f, 1.0f, 1.0f};   // straight alpha
	float thickness = 0.0f;                           // border, output pixels (0 = none)
	float radius = 0.0f;                              // rounded corners, output pixels
	float sides[4] = {1.0f, 1.0f, 1.0f, 1.0f};        // border on left, top, right, bottom
	bool outside = false; // border around the picture: the proxy grows by it on those sides
	float perspectiveX = 0.0f, perspectiveY = 0.0f; // trapezoid (-0.9..0.9): see the effect

	bool plain() const
	{
		return cropLeft <= 0.0f && cropTop <= 0.0f && cropRight >= 1.0f && cropBottom >= 1.0f &&
		       thickness <= 0.0f && radius <= 0.0f && perspectiveX == 0.0f && perspectiveY == 0.0f;
	}
};

// A stable content reference and its placement inside the proxy; used to match the
// same live input across compositions during Merge.
struct Snapshot {
	OBSSource content;
	Frame frame;
	float offsetX = 0, offsetY = 0;
};
bool snapshot(obs_source_t *source, Snapshot *result);
void registerType();
obs_source_t *create(obs_source_t *target, const char *name); // a new reference
void setTarget(obs_source_t *proxy, obs_source_t *target);
void setFrame(obs_source_t *proxy, const Frame &frame);

} // namespace VideoProxy
