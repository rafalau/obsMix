#include "Stinger.hpp"

#include "TitleSource.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <QFileInfo>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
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

// A title (.gtzip / .obstitle) as a stinger: a media source whose timeline is the title's TransitionIn then its
// TransitionOut, so it runs wherever a stinger video runs (the transition buttons, a List's items). The title is
// loaded by its own source's thread (TitleSource); until then the run is empty. Times on the video clock.
constexpr const char *GtMediaId = "obsmix_gt_stinger";
struct GtMedia {
	OBSSourceAutoRelease title;
	std::mutex mutex;
	int64_t position = 0; // ms, while paused
	uint64_t started = 0; // when it played from `position`
	obs_media_state state = OBS_MEDIA_STATE_PAUSED;
};

// The title's TransitionIn and whole run, in ms (0 until it is loaded).
void gtLengths(GtMedia *gt, int64_t *inMs, int64_t *duration)
{
	double in = 0.0, out = 0.0;
	if (!TitleSource::animationLengths(gt->title, &in, &out)) {
		*inMs = *duration = 0;
		return;
	}
	*inMs = std::lround(in * 1000.0);
	*duration = std::max<int64_t>(1, *inMs + std::lround(out * 1000.0));
}

int64_t gtTime(GtMedia *gt, int64_t duration) // caller holds mutex
{
	if (gt->state != OBS_MEDIA_STATE_PLAYING) {
		return gt->position;
	}
	const int64_t now = gt->position + int64_t((os_gettime_ns() - gt->started) / 1000000ULL);
	if (duration > 0 && now >= duration) {
		gt->position = duration;
		gt->state = OBS_MEDIA_STATE_ENDED;
		return duration;
	}
	return now;
}

void *gtCreate(obs_data_t *settings, obs_source_t *)
{
	auto *gt = new GtMedia;
	gt->title = obs_source_create_private(TitleSource::SourceId, "GT stinger title", settings);
	if (!gt->title) {
		delete gt;
		return nullptr;
	}
	return gt;
}

void gtRender(void *data, gs_effect_t *)
{
	auto *gt = static_cast<GtMedia *>(data);
	int64_t inMs, duration, time;
	gtLengths(gt, &inMs, &duration);
	{
		std::lock_guard<std::mutex> lock(gt->mutex);
		time = gtTime(gt, duration);
		if (gt->state == OBS_MEDIA_STATE_ENDED || !duration) {
			return;
		}
	}
	const bool out = time >= inMs;
	TitleSource::seekAnimation(gt->title, out, double(out ? time - inMs : time) / 1000.0);
	obs_source_video_render(gt->title);
}

void registerGtMedia()
{
	obs_source_info info = {};
	info.id = GtMediaId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB | OBS_SOURCE_CAP_DISABLED |
			    OBS_SOURCE_CONTROLLABLE_MEDIA;
	info.get_name = [](void *) {
		return "GT Stinger";
	};
	info.create = gtCreate;
	info.destroy = [](void *p) {
		delete static_cast<GtMedia *>(p);
	};
	info.get_width = [](void *p) {
		return obs_source_get_width(static_cast<GtMedia *>(p)->title);
	};
	info.get_height = [](void *p) {
		return obs_source_get_height(static_cast<GtMedia *>(p)->title);
	};
	info.video_render = gtRender;
	info.show = [](void *p) {
		obs_source_inc_showing(static_cast<GtMedia *>(p)->title);
	};
	info.hide = [](void *p) {
		obs_source_dec_showing(static_cast<GtMedia *>(p)->title);
	};
	info.media_restart = [](void *p) {
		auto *gt = static_cast<GtMedia *>(p);
		std::lock_guard<std::mutex> lock(gt->mutex);
		gt->position = 0;
		gt->started = os_gettime_ns();
		gt->state = OBS_MEDIA_STATE_PLAYING;
	};
	info.media_get_duration = [](void *p) {
		int64_t inMs, duration;
		gtLengths(static_cast<GtMedia *>(p), &inMs, &duration);
		return duration;
	};
	info.media_get_time = [](void *p) {
		auto *gt = static_cast<GtMedia *>(p);
		int64_t inMs, duration;
		gtLengths(gt, &inMs, &duration);
		std::lock_guard<std::mutex> lock(gt->mutex);
		return gtTime(gt, duration);
	};
	info.media_set_time = [](void *p, int64_t ms) {
		auto *gt = static_cast<GtMedia *>(p);
		int64_t inMs, duration;
		gtLengths(gt, &inMs, &duration);
		std::lock_guard<std::mutex> lock(gt->mutex);
		gt->position = std::clamp<int64_t>(ms, 0, std::max<int64_t>(duration, 0));
		gt->started = os_gettime_ns();
		if (gt->state == OBS_MEDIA_STATE_ENDED) {
			gt->state = OBS_MEDIA_STATE_PAUSED;
		}
	};
	info.media_play_pause = [](void *p, bool pause) {
		auto *gt = static_cast<GtMedia *>(p);
		int64_t inMs, duration;
		gtLengths(gt, &inMs, &duration);
		std::lock_guard<std::mutex> lock(gt->mutex);
		gt->position = gtTime(gt, duration);
		gt->started = os_gettime_ns();
		gt->state = pause ? OBS_MEDIA_STATE_PAUSED : OBS_MEDIA_STATE_PLAYING;
	};
	info.media_stop = [](void *p) {
		auto *gt = static_cast<GtMedia *>(p);
		std::lock_guard<std::mutex> lock(gt->mutex);
		gt->position = 0;
		gt->state = OBS_MEDIA_STATE_STOPPED;
	};
	info.media_get_state = [](void *p) {
		auto *gt = static_cast<GtMedia *>(p);
		int64_t inMs, duration;
		gtLengths(gt, &inMs, &duration);
		std::lock_guard<std::mutex> lock(gt->mutex);
		gtTime(gt, duration);
		return gt->state;
	};
	obs_register_source(&info);
}

// The transition of a button: the old picture until the cut point, the new one from it; the video is drawn by
// the top channel. The video is kept decoded in memory, as OBS's stinger does with "preload".
struct Transition {
	obs_source_t *source = nullptr;
	OBSSourceAutoRelease media;
	uint64_t pointNs = 0;
	float point = 0.5f; // as a fraction of the whole run
	std::atomic<bool> running{false};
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
	const QString path = QString::fromUtf8(obs_data_get_string(settings, "path"));
	if (Stinger::isTitle(path)) {
		obs_data_set_string(media, "file", path.toUtf8().constData());
		obs_data_set_string(media, "values", obs_data_get_string(settings, "title_values"));
		t->media = obs_source_create_private(GtMediaId, "Stinger GT", media);
	} else {
		t->media = obs_source_create_private("ffmpeg_source", "Stinger video", media);
	}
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
	if (std::strcmp(obs_source_get_unversioned_id(t->media), GtMediaId) == 0) {
		// A title: the transition runs as long as its TransitionIn + Out (the engine's run when not loaded yet).
		const int64_t ms = obs_source_media_get_duration(t->media);
		if (ms > 0) {
			t->point = std::clamp(float(double(t->pointNs) / (double(ms) * 1e6)), 0.001f, 0.999f);
			obs_transition_enable_fixed(t->source, true, uint32_t(ms));
		}
		if (!t->running) {
			obs_source_add_active_child(t->source, t->media);
		}
		obs_source_media_restart(t->media);
		t->running = true;
		Stinger::play(t->media);
		return;
	}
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
		if (std::strcmp(obs_source_get_unversioned_id(t->media), GtMediaId) == 0) {
			obs_source_media_play_pause(t->media, true);
			obs_source_media_set_time(t->media, 0);
		} else {
			proc_handler_call(obs_source_get_proc_handler(t->media), "preload_first_frame", &cd);
		}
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
	registerGtMedia();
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

bool Stinger::isTitle(const QString &path)
{
	const QString suffix = QFileInfo(path).suffix();
	return suffix.compare(QStringLiteral("gtzip"), Qt::CaseInsensitive) == 0 ||
	       suffix.compare(QStringLiteral("obstitle"), Qt::CaseInsensitive) == 0;
}

bool Stinger::setTitleValues(obs_source_t *source, const QHash<QString, QString> &values)
{
	if (!source) {
		return true;
	}
	const char *id = obs_source_get_unversioned_id(source);
	if (!std::strcmp(id, TransitionId)) {
		auto *transition = static_cast<Transition *>(obs_obj_get_data(source));
		return transition ? setTitleValues(transition->media, values) : true;
	}
	if (std::strcmp(id, GtMediaId) != 0) {
		return true; // a video
	}
	auto *gt = static_cast<GtMedia *>(obs_obj_get_data(source));
	if (!gt) {
		return true;
	}
	int64_t inMs, duration;
	gtLengths(gt, &inMs, &duration);
	bool playingNow;
	{
		std::lock_guard<std::mutex> lock(gt->mutex);
		gtTime(gt, duration);
		playingNow = gt->state == OBS_MEDIA_STATE_PLAYING;
	}
	OBSDataAutoRelease current = obs_source_get_settings(gt->title);
	if (TitleSource::valuesFromJson(obs_data_get_string(current, "values")) == values) {
		return true;
	}
	if (!playingNow) {
		TitleSource::offAir(gt->title); // while it runs, the new values change it without restarting it
	}
	OBSDataAutoRelease update = obs_data_create();
	obs_data_set_string(update, "values", TitleSource::valuesToJson(values).constData());
	obs_source_update(gt->title, update);
	return true;
}

obs_source_t *Stinger::createMedia(const QString &path, const char *name, const QHash<QString, QString> &values)
{
	if (isTitle(path)) {
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "file", path.toUtf8().constData());
		obs_data_set_string(settings, "values", TitleSource::valuesToJson(values).constData());
		return obs_source_create_private(GtMediaId, name, settings);
	}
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
