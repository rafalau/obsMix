#include "CleanFeed.hpp"

#include <obs-module.h>

#include <atomic>
#include <cstring>

namespace {

// The main channels, as Engine.cpp sets them.
constexpr uint32_t ProgramChannel = 0, FirstOverlayChannel = 1, OverlayCount = 8, FtbChannel = 11; // 9: stinger

struct Feed {
	std::atomic<uint8_t> overlays{CleanFeed::AllOverlays};
};

uint32_t size(bool height)
{
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi))
		return 0;
	return height ? ovi.base_height : ovi.base_width;
}

void render(void *data, gs_effect_t *)
{
	const uint8_t overlays = static_cast<Feed *>(data)->overlays;
	for (uint32_t channel = ProgramChannel; channel <= FtbChannel; channel++) {
		if (channel >= FirstOverlayChannel && channel < FirstOverlayChannel + OverlayCount &&
		    !(overlays & (1u << (channel - FirstOverlayChannel))))
			continue;
		if (obs_source_t *source = obs_get_output_source(channel)) {
			obs_source_video_render(source);
			obs_source_release(source);
		}
	}
}

} // namespace

void CleanFeed::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	// SRGB: the sources on the channels draw exactly as they do for the Program.
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	info.get_name = [](void *) { return "obsMix Clean Feed"; };
	info.create = [](obs_data_t *, obs_source_t *) -> void * { return new Feed; };
	info.destroy = [](void *data) { delete static_cast<Feed *>(data); };
	info.get_width = [](void *) { return size(false); };
	info.get_height = [](void *) { return size(true); };
	info.video_render = render;
	obs_register_source(&info);
}

obs_source_t *CleanFeed::create()
{
	return obs_source_create_private(SourceId, "obsMix Clean Feed", nullptr);
}

void CleanFeed::setOverlays(obs_source_t *feed, uint8_t overlays)
{
	if (!feed || std::strcmp(obs_source_get_unversioned_id(feed), SourceId) != 0)
		return;
	if (auto *f = static_cast<Feed *>(obs_obj_get_data(feed)))
		f->overlays = overlays;
}
