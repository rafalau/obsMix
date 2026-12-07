#include "OutputInput.hpp"

#include <obs-module.h>

#include <cstring>

namespace {

// Everything here runs on the video thread.
struct Output {
	gs_texture_t *copy = nullptr;
	uint64_t copiedFrame = 0;  // the frame time of the copy (one copy a frame, whatever the mixes)
	bool drawingProgram = false; // the Program's own picture is being drawn now
	uint64_t inProgramAt = 0;    // the last frame it was drawn into the Program (on air)
};

constexpr uint64_t HoldNs = 200000000; // on air until 0.2 s after it was last drawn in the Program

// Before a mix draws its picture: is it the Program's (its target is the main texture)?
void mixStarts(void *param, uint32_t, uint32_t)
{
	auto *o = static_cast<Output *>(param);
	gs_texture_t *main = obs_get_main_texture();
	o->drawingProgram = main && gs_get_render_target() == main;
}

// After a mix drew its picture.
void copyProgram(void *param)
{
	auto *o = static_cast<Output *>(param);
	o->drawingProgram = false;
	const uint64_t frame = obs_get_video_frame_time();
	// On air it would copy itself again and again (the picture runs away): it holds its last picture.
	if (frame == o->copiedFrame || (o->inProgramAt && frame - o->inProgramAt < HoldNs))
		return;
	gs_texture_t *main = obs_get_main_texture();
	if (!main)
		return;
	const uint32_t w = gs_texture_get_width(main), h = gs_texture_get_height(main);
	const gs_color_format format = gs_texture_get_color_format(main);
	if (o->copy && (gs_texture_get_width(o->copy) != w || gs_texture_get_height(o->copy) != h ||
			gs_texture_get_color_format(o->copy) != format)) {
		gs_texture_destroy(o->copy);
		o->copy = nullptr;
	}
	if (!o->copy)
		o->copy = gs_texture_create(w, h, format, 1, nullptr, 0);
	if (!o->copy)
		return;
	gs_copy_texture(o->copy, main);
	o->copiedFrame = frame;
}

const char *outputName(void *)
{
	return "obsMix Output";
}

void *outputCreate(obs_data_t *, obs_source_t *)
{
	auto *o = new Output;
	obs_add_main_render_callback(mixStarts, o);
	obs_add_main_rendered_callback(copyProgram, o);
	return o;
}

void outputDestroy(void *data)
{
	auto *o = static_cast<Output *>(data);
	obs_remove_main_render_callback(mixStarts, o);
	obs_remove_main_rendered_callback(copyProgram, o); // waits for a copy in progress
	if (o->copy) {
		obs_enter_graphics();
		gs_texture_destroy(o->copy);
		obs_leave_graphics();
	}
	delete o;
}

uint32_t outputWidth(void *)
{
	obs_video_info ovi = {};
	return obs_get_video_info(&ovi) ? ovi.base_width : 0;
}

uint32_t outputHeight(void *)
{
	obs_video_info ovi = {};
	return obs_get_video_info(&ovi) ? ovi.base_height : 0;
}

void outputRender(void *data, gs_effect_t *)
{
	auto *o = static_cast<Output *>(data);
	if (o->drawingProgram)
		o->inProgramAt = obs_get_video_frame_time();
	if (!o->copy)
		return;
	// As libobs draws the Program (obs_render_main_texture): the picture is sRGB, read as sRGB into an sRGB
	// target - drawn as plain values inside a scene it came out washed out.
	const char *tech = "Draw";
	float multiplier = 1.f;
	obs_video_info ovi = {};
	const bool hdr = obs_get_video_info(&ovi) && (ovi.colorspace == VIDEO_CS_2100_PQ || ovi.colorspace == VIDEO_CS_2100_HLG);
	switch (gs_get_color_space()) {
	case GS_CS_SRGB:
	case GS_CS_SRGB_16F:
		if (hdr)
			tech = "DrawTonemap";
		break;
	case GS_CS_709_SCRGB:
		tech = "DrawMultiply";
		multiplier = obs_get_video_sdr_white_level() / 80.f;
		break;
	case GS_CS_709_EXTENDED:
		break;
	}
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(true);
	gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), o->copy);
	gs_effect_set_float(gs_effect_get_param_by_name(effect, "multiplier"), multiplier);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO); // the Program is a whole picture
	while (gs_effect_loop(effect, tech))
		gs_draw_sprite(o->copy, 0, outputWidth(nullptr), outputHeight(nullptr));
	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(previous);
}

} // namespace

void OutputInput::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
	info.get_name = outputName;
	info.create = outputCreate;
	info.destroy = outputDestroy;
	info.get_width = outputWidth;
	info.get_height = outputHeight;
	info.video_render = outputRender;
	obs_register_source(&info);
}

