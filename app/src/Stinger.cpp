#include "Stinger.hpp"

#include <obs-module.h>

#include <algorithm>
#include <mutex>
#include <vector>

namespace {

std::mutex playingMutex;
std::vector<OBSSource> playing; // the last one started is drawn last

void forget(obs_source_t *media) // with the mutex held
{
	playing.erase(std::remove_if(playing.begin(), playing.end(), [media](const OBSSource &s) { return s.Get() == media; }),
		      playing.end());
}

uint32_t canvas(bool height)
{
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi))
		return 0;
	return height ? ovi.base_height : ovi.base_width;
}

void renderTop(void *, gs_effect_t *)
{
	std::vector<OBSSource> now;
	{
		std::lock_guard<std::mutex> lock(playingMutex);
		now = playing;
	}
	for (const OBSSource &media : now) {
		const uint32_t w = obs_source_get_width(media), h = obs_source_get_height(media);
		if (!w || !h)
			continue; // no picture yet, or over
		gs_matrix_push();
		gs_matrix_scale3f(float(canvas(false)) / float(w), float(canvas(true)) / float(h), 1.0f);
		const bool previous = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(true);
		obs_source_video_render(media);
		gs_enable_framebuffer_srgb(previous);
		gs_matrix_pop();
	}
}

// The transition of a button: the old picture until the cut point, the new one from it; the video is drawn by
// the top channel. The video is kept decoded in memory, as OBS's stinger does with "preload".
struct Transition {
	obs_source_t *source = nullptr;
	OBSSourceAutoRelease media;
	uint64_t pointNs = 0;
	float point = 0.5f; // as a fraction of the whole run
	bool running = false;
};

void *create(obs_data_t *settings, obs_source_t *source)
{
	auto *t = new Transition;
	t->source = source;
	t->pointNs = uint64_t(std::max<long long>(0, obs_data_get_int(settings, "transition_point"))) * 1000000ULL;
	OBSDataAutoRelease media = obs_data_create();
	obs_data_set_string(media, "local_file", obs_data_get_string(settings, "path"));
	obs_data_set_bool(media, "hw_decode", true);
	obs_data_set_bool(media, "looping", false);
	obs_data_set_bool(media, "full_decode", true);
	obs_data_set_bool(media, "is_stinger", true);
	t->media = obs_source_create_private("ffmpeg_source", "Stinger video", media);
	return t;
}

void destroy(void *data)
{
	auto *t = static_cast<Transition *>(data);
	Stinger::stop(t->media);
	delete t;
}

void start(void *data)
{
	auto *t = static_cast<Transition *>(data);
	if (!t->media)
		return;
	calldata_t cd = {};
	proc_handler_t *ph = obs_source_get_proc_handler(t->media);
	if (t->running || obs_source_media_get_state(t->media) == OBS_MEDIA_STATE_PLAYING) {
		proc_handler_call(ph, "restart", &cd);
		calldata_free(&cd);
		Stinger::play(t->media);
		return;
	}
	proc_handler_call(ph, "get_duration", &cd);
	const uint64_t run = uint64_t(calldata_int(&cd, "duration")) + 250000000ULL;
	calldata_free(&cd);
	t->point = std::clamp(float(double(t->pointNs) / double(run)), 0.001f, 0.999f);
	obs_transition_enable_fixed(t->source, true, uint32_t(run / 1000000ULL));
	obs_source_add_active_child(t->source, t->media); // (active: it plays)
	t->running = true;
	Stinger::play(t->media);
}

void stopped(void *data)
{
	auto *t = static_cast<Transition *>(data);
	Stinger::stop(t->media);
	if (t->media && t->running) {
		obs_source_remove_active_child(t->source, t->media);
		calldata_t cd = {};
		proc_handler_call(obs_source_get_proc_handler(t->media), "preload_first_frame", &cd);
		calldata_free(&cd);
	}
	t->running = false;
}

void render(void *data, gs_effect_t *)
{
	auto *t = static_cast<Transition *>(data);
	obs_transition_video_render_direct(t->source, obs_transition_get_time(t->source) < t->point ? OBS_TRANSITION_SOURCE_A
												   : OBS_TRANSITION_SOURCE_B);
}

void enumerateActive(void *data, obs_source_enum_proc_t callback, void *param)
{
	auto *t = static_cast<Transition *>(data);
	if (t->media && t->running)
		callback(t->source, t->media, param);
}

void enumerateAll(void *data, obs_source_enum_proc_t callback, void *param)
{
	auto *t = static_cast<Transition *>(data);
	if (t->media)
		callback(t->source, t->media, param);
}

float mixA(void *, float t)
{
	return 1.0f - t;
}

float mixB(void *, float t)
{
	return t;
}

// The video's own sound is added to the pictures' (if any), as OBS's stinger does.
bool audio(void *data, uint64_t *ts, obs_source_audio_mix *mix, uint32_t mixers, size_t channels, size_t rate)
{
	auto *t = static_cast<Transition *>(data);
	uint64_t mediaTs = 0;
	if (t->media && !obs_source_audio_pending(t->media))
		mediaTs = obs_source_get_audio_timestamp(t->media);
	const bool ok = obs_transition_audio_render(t->source, ts, mix, mixers, channels, rate, mixA, mixB);
	if (!mediaTs)
		return ok;
	if (!*ts || mediaTs < *ts)
		*ts = mediaTs;
	obs_source_audio_mix video;
	obs_source_get_audio_mix(t->media, &video);
	for (size_t m = 0; m < MAX_AUDIO_MIXES; m++) {
		if (!(mixers & (1u << m)))
			continue;
		for (size_t c = 0; c < channels; c++)
			for (size_t i = 0; i < AUDIO_OUTPUT_FRAMES; i++)
				mix->output[m].data[c][i] += video.output[m].data[c][i];
	}
	return true;
}

} // namespace

void Stinger::registerSources()
{
	obs_source_info top = {};
	top.id = "obsmix_stinger_top";
	top.type = OBS_SOURCE_TYPE_INPUT;
	top.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED;
	top.get_name = [](void *) { return "obsMix Stinger"; };
	top.create = [](obs_data_t *, obs_source_t *source) -> void * { return source; };
	top.destroy = [](void *) {};
	top.get_width = [](void *) { return canvas(false); };
	top.get_height = [](void *) { return canvas(true); };
	top.video_render = renderTop;
	obs_register_source(&top);

	obs_source_info info = {};
	info.id = TransitionId;
	info.type = OBS_SOURCE_TYPE_TRANSITION;
	info.get_name = [](void *) { return "obsMix Stinger Transition"; };
	info.create = create;
	info.destroy = destroy;
	info.transition_start = start;
	info.transition_stop = stopped;
	info.video_render = render;
	info.audio_render = audio;
	info.enum_active_sources = enumerateActive;
	info.enum_all_sources = enumerateAll;
	obs_register_source(&info);
}

obs_source_t *Stinger::createTop()
{
	return obs_source_create_private("obsmix_stinger_top", "Stinger", nullptr);
}

obs_source_t *Stinger::createMedia(const QString &path, const char *name)
{
	OBSDataAutoRelease media = obs_data_create();
	obs_data_set_string(media, "local_file", path.toUtf8().constData());
	obs_data_set_bool(media, "hw_decode", true);
	obs_data_set_bool(media, "looping", false);
	obs_data_set_bool(media, "start_paused", true);
	obs_data_set_bool(media, "restart_on_activate", false);
	obs_data_set_bool(media, "close_when_inactive", false);
	obs_data_set_bool(media, "clear_on_media_end", true);
	return obs_source_create_private("ffmpeg_source", name, media);
}

void Stinger::play(obs_source_t *media)
{
	if (!media)
		return;
	std::lock_guard<std::mutex> lock(playingMutex);
	forget(media);
	playing.emplace_back(media);
}

void Stinger::stop(obs_source_t *media)
{
	std::vector<OBSSource> gone; // let go after the lock
	std::lock_guard<std::mutex> lock(playingMutex);
	for (const OBSSource &s : playing)
		if (s.Get() == media)
			gone.push_back(s);
	forget(media);
}
