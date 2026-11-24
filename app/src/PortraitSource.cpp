#include "PortraitSource.hpp"

#include <obs-module.h>

#include <algorithm>
#include <cstring>
#include <mutex>

namespace {

struct Portrait {
	uint32_t width = 1080, height = 1920;
	std::mutex mutex;
	obs_weak_source_t *content = nullptr; // null: the Program
};

const char *portraitName(void *)
{
	return "obsMix Portrait";
}

void *portraitCreate(obs_data_t *settings, obs_source_t *)
{
	auto *p = new Portrait;
	p->width = uint32_t(std::max<long long>(16, obs_data_get_int(settings, "width")));
	p->height = uint32_t(std::max<long long>(16, obs_data_get_int(settings, "height")));
	return p;
}

void portraitDestroy(void *data)
{
	auto *p = static_cast<Portrait *>(data);
	obs_weak_source_release(p->content);
	delete p;
}

uint32_t portraitWidth(void *data)
{
	return static_cast<Portrait *>(data)->width;
}

uint32_t portraitHeight(void *data)
{
	return static_cast<Portrait *>(data)->height;
}

// Fills the height, centred: the sides of a wide picture are cut off.
void place(const Portrait *p, uint32_t w, uint32_t h)
{
	const float scale = float(p->height) / float(h);
	gs_matrix_translate3f((float(p->width) - float(w) * scale) / 2.0f, 0.0f, 0.0f);
	gs_matrix_scale3f(scale, scale, 1.0f);
}

void portraitRender(void *data, gs_effect_t *)
{
	auto *p = static_cast<Portrait *>(data);
	obs_source_t *content = nullptr;
	{
		std::lock_guard<std::mutex> lock(p->mutex);
		if (p->content)
			content = obs_weak_source_get_source(p->content);
	}
	gs_matrix_push();
	if (content) {
		const uint32_t w = obs_source_get_width(content), h = obs_source_get_height(content);
		if (w && h) {
			place(p, w, h);
			obs_source_video_render(content);
		}
		obs_source_release(content);
	} else if (gs_texture_t *main = obs_get_main_texture()) {
		const uint32_t w = gs_texture_get_width(main), h = gs_texture_get_height(main);
		place(p, w, h);
		gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
		gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), main);
		while (gs_effect_loop(effect, "Draw"))
			gs_draw_sprite(main, 0, w, h);
	}
	gs_matrix_pop();
}

} // namespace

void PortraitSource::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_CAP_DISABLED;
	info.get_name = portraitName;
	info.create = portraitCreate;
	info.destroy = portraitDestroy;
	info.get_width = portraitWidth;
	info.get_height = portraitHeight;
	info.video_render = portraitRender;
	obs_register_source(&info);
}

obs_source_t *PortraitSource::create(unsigned width, unsigned height)
{
	obs_data_t *settings = obs_data_create();
	obs_data_set_int(settings, "width", width);
	obs_data_set_int(settings, "height", height);
	obs_source_t *source = obs_source_create_private(SourceId, "obsMix Portrait", settings);
	obs_data_release(settings);
	return source;
}

void PortraitSource::setContent(obs_source_t *portrait, obs_source_t *content)
{
	if (!portrait || std::strcmp(obs_source_get_unversioned_id(portrait), SourceId) != 0)
		return;
	auto *p = static_cast<Portrait *>(obs_obj_get_data(portrait));
	if (!p)
		return;
	obs_weak_source_t *weak = content ? obs_source_get_weak_source(content) : nullptr;
	std::lock_guard<std::mutex> lock(p->mutex);
	obs_weak_source_release(p->content);
	p->content = weak;
}
