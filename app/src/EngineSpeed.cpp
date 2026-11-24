// Engine: playback speed of a Video / List input (right click > Show/Hide PlayBack Speed).
//
// The media player (OBS patch 0006) takes a new speed live: it applies it with an exact seek to the
// current position, without reopening the file (no flash), playing or paused as it was. The audio
// is faded around it like a seek; it comes back once the player has the change ("update" signal).

#include "Engine.hpp"

#include <util/platform.h>

#include <algorithm>

void Engine::setShowSpeed(Input *input, bool show)
{
	if (!supportsSpeed(input) || input->showSpeed == show)
		return;
	input->showSpeed = show;
	emit stateChanged(); // the tile shows / hides its strip; the project autosaves
}

void Engine::setSpeed(Input *input, int percent)
{
	if (!supportsSpeed(input))
		return;
	percent = std::clamp(percent, MinSpeed, MaxSpeed);
	if (percent == input->speed)
		return;
	input->speed = percent;
	blog(LOG_INFO, "[obsMix] input '%s': speed %d%%", input->name.toUtf8().constData(), percent);

	withAudioFaded(
		input,
		[this, percent](Input *in) {
			OBSDataAutoRelease change = obs_data_create();
			obs_data_set_int(change, "speed_percent", percent);
			// Only if the player had to reopen (file not open): cued, not started.
			if (obs_source_media_get_state(in->source) != OBS_MEDIA_STATE_PLAYING)
				obs_data_set_bool(change, "start_paused", true);
			if (!in->speedContext)
				in->speedContext = std::make_unique<std::pair<Engine *, int>>(this, in->id);
			in->speedChanging = true;
			in->speedReopened.Connect(obs_source_get_signal_handler(in->source), "update", onSpeedReopened,
						  in->speedContext.get());
			// The time / end around the jump are not this item's (onMediaEnded, checkMarks).
			in->listLoadedAtMs = qint64(os_gettime_ns() / 1000000);
			obs_source_update(in->source, change);
		},
		0, false);
}

void Engine::onSpeedReopened(void *param, calldata_t *)
{
	// Video thread (the source's deferred update): finish on the UI thread.
	auto *context = static_cast<std::pair<Engine *, int> *>(param);
	Engine *engine = context->first;
	const int id = context->second;
	QMetaObject::invokeMethod(
		engine,
		[engine, id] {
			if (Input *in = engine->findInput(id))
				engine->finishSpeedChange(in);
		},
		Qt::QueuedConnection);
}

void Engine::finishSpeedChange(Input *input)
{
	if (!input->speedChanging)
		return; // already finished (two changes, one update)
	input->speedChanging = false;
	input->speedReopened.Disconnect();
	input->listLoadedAtMs = qint64(os_gettime_ns() / 1000000);
	audioEngine->holdInput(input->source, false, SeekSettleMs);
	emit stateChanged();
}
