// Engine: media transport (play/pause/seek/restart with click-free audio) and Mark In/Out.

#include "Engine.hpp"

#include "TitleSource.hpp"

#include "Gpu.hpp"
#include "MediaProbe.hpp"
#include "StillImage.hpp"

#include <util/platform.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QThread>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cstring>
#include <thread>
#include <utility>

void Engine::setLooping(Input *input, bool loop)
{
	if (input && input->photos) {
		input->looping = loop; // after the last photo: back to the first, or stop there
		emit stateChanged();
		return;
	}
	if (!input || !input->isMedia())
		return;
	input->looping = loop;
	// A List loops as a whole (back to the first item); its media source never loops by itself.
	if (input->type != InputType::List) {
		applyMediaMarks(input);
	} else {
		emit listChanged(input);
	}
	emit stateChanged();
}

void Engine::togglePlay(Input *input)
{
	if (input && input->photos) {
		input->photos->playing = !input->photos->playing;
		photosSyncTimer(input);
		emit stateChanged();
		return;
	}
	if (!input || !input->isMedia())
		return;
	if (listOnImage(input)) {
		input->listPlaying = !input->listPlaying;
		syncListTimer(input, input->listPlaying);
		emit stateChanged();
		return;
	}
	obs_media_state state = obs_source_media_get_state(input->source);
	if (state == OBS_MEDIA_STATE_PLAYING)
		pauseMedia(input);
	else
		playMedia(input);
	input->listPlaying = state != OBS_MEDIA_STATE_PLAYING;
	emit stateChanged();
}

void Engine::withAudioFaded(Input *input, std::function<void(Input *)> action, int settleMs, bool release, bool byStamp)
{
	if (!input)
		return;
	const bool audible = input->isMedia() && obs_source_media_get_state(input->source) == OBS_MEDIA_STATE_PLAYING;
	audioEngine->holdInput(input->source, true, 0, byStamp);
	auto run = [this, id = input->id, action = std::move(action), settleMs, release] {
		Input *in = findInput(id);
		if (!in)
			return;
		action(in);
		if (release)
			audioEngine->holdInput(in->source, false, settleMs);
		emit stateChanged();
	};
	if (audible)
		QTimer::singleShot(AudioEngine::HoldFadeMs, this, std::move(run));
	else
		run();
}

void Engine::pauseMedia(Input *input)
{
	withAudioFaded(input, [](Input *in) { obs_source_media_play_pause(in->source, true); }, 0, false);
}

bool Engine::timedStartsOk() const
{
	return audioEngine->bufferingNs() < MaxTimedBufferingNs;
}

void Engine::playMedia(Input *input)
{
	if (!input || !input->isMedia())
		return;
	const obs_media_state state = obs_source_media_get_state(input->source);
	if (state == OBS_MEDIA_STATE_ENDED || state == OBS_MEDIA_STATE_STOPPED) {
		obs_source_media_restart(input->source); // starts at Mark In (the player's start_ms)
		// Right after a restart the player still reports the old time (at the end) for a moment:
		// "already at Out" keeps checkMarks from stopping it again; it clears once the time is back.
		input->atMarkOut = true;
		audioEngine->holdInput(input->source, false, SeekSettleMs);
	} else if (stopPoint(input) > 0 && obs_source_media_get_time(input->source) >= stopPoint(input) - 50) {
		// Paused at Mark Out (or just before the end): play starts again from Mark In. A restart, not
		// a seek: near the end the player has already read to the end of the file, and a seek
		// there + play ends again at once.
		obs_source_media_restart(input->source); // starts at Mark In (the player's start_ms)
		input->atMarkOut = true; // (see above)
		audioEngine->holdInput(input->source, false, SeekSettleMs);
	} else {
		input->atMarkOut = false;
		obs_source_media_play_pause(input->source, false);
		// Playing from a pause: libobs may skip a block right after resuming, so the audio fades
		// in once it runs steadily - a short wait here (no seek, no reopen: SeekSettleMs is for those).
		audioEngine->holdInput(input->source, false, UnpauseSettleMs);
	}
}

bool Engine::beginScrub(Input *input)
{
	if (!input || !input->isMedia() || listOnImage(input) || !isPlaying(input))
		return false;
	audioEngine->holdInput(input->source, true);
	scrubHoldId = input->id;
	scrubHoldNs = os_gettime_ns();
	return true;
}

qint64 Engine::scrubFadeLeftMs(const Input *input) const
{
	if (!input || input->id != scrubHoldId || !scrubHoldNs)
		return 0;
	// The fade is rendered with the mix, which runs behind the clock by libobs's audio buffering;
	// one more mix block (1024 samples, ~21 ms) for the block that was being mixed.
	constexpr uint64_t BlockNs = 22000000ULL;
	const uint64_t ready = scrubHoldNs + uint64_t(AudioEngine::HoldFadeMs) * 1000000ULL + BlockNs + audioEngine->bufferingNs();
	const uint64_t now = os_gettime_ns();
	return now >= ready ? 0 : qint64((ready - now + 999999) / 1000000);
}

void Engine::scrubSeek(Input *input, qint64 ms)
{
	if (!input || !input->isMedia() || listOnImage(input))
		return;
	const qint64 wait = scrubFadeLeftMs(input);
	if (wait <= 0 && scrubTargetMs < 0) {
		obs_source_media_set_time(input->source, ms);
		return;
	}
	const bool queued = scrubTargetMs >= 0;
	scrubTargetMs = ms;
	if (queued)
		return;
	QTimer::singleShot(int(std::max<qint64>(wait, 0)), this, [this, id = input->id] {
		const qint64 target = std::exchange(scrubTargetMs, -1);
		Input *in = findInput(id);
		if (in && target >= 0)
			obs_source_media_set_time(in->source, target);
		if (std::exchange(scrubEndQueued, false))
			endScrub(in, scrubEndResume);
	});
}

void Engine::scrubDragging(Input *input)
{
	if (input && input->isMedia() && !listOnImage(input) &&
	    obs_source_media_get_state(input->source) == OBS_MEDIA_STATE_PLAYING) {
		obs_source_media_play_pause(input->source, true); // audio already held by beginScrub
		scrubPausedId = input->id;
	}
}

bool Engine::supportsMarks(const Input *input)
{
	if (!input)
		return false;
	if (input->type == InputType::Video)
		return true;
	return input->type == InputType::List && !listOnImage(input) && input->listIndex >= 0 &&
	       input->listIndex < int(input->list.size());
}

qint64 Engine::markIn(const Input *input)
{
	if (!supportsMarks(input))
		return -1;
	return input->type == InputType::List ? input->list[size_t(input->listIndex)].markIn : input->markIn;
}

qint64 Engine::markOut(const Input *input)
{
	if (!supportsMarks(input))
		return -1;
	return input->type == InputType::List ? input->list[size_t(input->listIndex)].markOut : input->markOut;
}

void Engine::applyMediaMarks(Input *input)
{
	// The player starts (open, restart) at Mark In. A Video loops through the player only without
	// marks; with marks checkMarks() loops back to In (the player's loop would go to 0).
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	const qint64 in = markIn(input);
	bool changed = obs_data_get_int(settings, "start_ms") != std::max<qint64>(in, 0);
	obs_data_set_int(settings, "start_ms", std::max<qint64>(in, 0));
	if (input->type == InputType::Video) {
		const bool native = input->looping && input->markIn <= 0 && input->markOut <= 0;
		changed |= obs_data_get_bool(settings, "looping") != native;
		obs_data_set_bool(settings, "looping", native);
	}
	if (changed)
		obs_source_update(input->source, settings);
}

void Engine::setMarkIn(Input *input, qint64 ms)
{
	if (!supportsMarks(input))
		return;
	qint64 &in = input->type == InputType::List ? input->list[size_t(input->listIndex)].markIn : input->markIn;
	qint64 &out = input->type == InputType::List ? input->list[size_t(input->listIndex)].markOut : input->markOut;
	in = ms > 0 ? ms : -1;
	if (out > 0 && in >= out)
		out = -1; // In after Out: the old Out no longer makes sense
	applyMediaMarks(input);
	if (input->type == InputType::List)
		emit listChanged(input);
	emit stateChanged();
}

void Engine::setMarkOut(Input *input, qint64 ms)
{
	if (!supportsMarks(input))
		return;
	qint64 &in = input->type == InputType::List ? input->list[size_t(input->listIndex)].markIn : input->markIn;
	qint64 &out = input->type == InputType::List ? input->list[size_t(input->listIndex)].markOut : input->markOut;
	const qint64 duration = obs_source_media_get_duration(input->source);
	out = (ms > 0 && (duration <= 0 || ms < duration)) ? ms : -1;
	if (out > 0 && in >= out)
		in = -1;
	input->atMarkOut = false;
	applyMediaMarks(input);
	if (input->type == InputType::List)
		emit listChanged(input);
	emit stateChanged();
}

qint64 Engine::stopPoint(const Input *in) const
{
	if (!in || !in->isMedia() || listOnImage(in))
		return -1;
	if (markOut(in) > 0)
		return markOut(in);
	const qint64 duration = obs_source_media_get_duration(in->source);
	if (duration <= EndGuardMs)
		return -1;
	if (in->type == InputType::Video) {
		// With Loop and only Mark In, the end of the clip counts as Out (back to In); with Loop
		// and no marks the player loops by itself.
		if (in->looping)
			return markIn(in) > 0 ? duration : -1;
		return duration - EndGuardMs;
	}
	// A List item just ends and the list goes on; only the last one stops before the end.
	const int next = in->listAutoNext ? nextEnabledItem(in, in->listIndex, 1) : (in->looping ? in->listIndex : -1);
	return next < 0 ? duration - EndGuardMs : -1;
}

void Engine::checkMarks()
{
	for (auto &owned : inputList) {
		Input *in = owned.get();
		if (in->type == InputType::List)
			pollListTransition(in);
		if (!listItemReady(in))
			continue; // the player still has the previous item's file: its time is not this item's
		const qint64 out = stopPoint(in);
		if (out <= 0) {
			in->atMarkOut = false; // nothing to stop at (e.g. an item was added after the last one)
			continue;
		}
		const qint64 markedIn = markIn(in);
		const qint64 time = obs_source_media_get_time(in->source);
		if (in->atMarkOut) {
			if (time < out - 300)
				in->atMarkOut = false; // moved away (seek, restart)
			continue;
		}
		if (obs_source_media_get_state(in->source) != OBS_MEDIA_STATE_PLAYING || time < out - 40)
			continue;
		in->atMarkOut = true;
		if (in->type == InputType::List) {
			listItemEnded(in, "Mark Out"); // Out is this item's end: next item, Loop, or stop
		} else if (in->looping) {
			const qint64 start = std::max<qint64>(markedIn, 0);
			withAudioFaded(in, [start](Input *i) { obs_source_media_set_time(i->source, start); }, SeekSettleMs);
		} else {
			// Stops at Mark Out (or just before the end, holding the last picture). The player never
			// reaches its end then, so its media_ended never comes: this is the video's completion.
			// Told with the pause (after the audio fade), so its triggers come after it (see restart()).
			withAudioFaded(
				in,
				[this](Input *i) {
					obs_source_media_play_pause(i->source, true);
					emit inputEvent(i, QStringLiteral("OnCompletion"));
				},
				0, false);
		}
	}
}

void Engine::endScrub(Input *input, bool resume)
{
	if (!input || !resume || listOnImage(input))
		return;
	if (scrubTargetMs >= 0) { // the last seek still waits for the fade: release after it
		scrubEndQueued = true;
		scrubEndResume = resume;
		return;
	}
	scrubHoldId = 0;
	// Queued after the final seek: plays on from the new point once its audio is steady. (The
	// pause from dragging may still be queued too, so don't trust the player's state here.)
	if (scrubPausedId == input->id || obs_source_media_get_state(input->source) != OBS_MEDIA_STATE_PLAYING)
		obs_source_media_play_pause(input->source, false);
	scrubPausedId = 0;
	audioEngine->holdInput(input->source, false, SeekSettleMs);
	emit stateChanged();
}

void Engine::restart(Input *input)
{
	if (input && input->photos) {
		photosGoTo(input, 0); // back to the first photo
		return;
	}
	if (input && input->type == InputType::List) {
		// Only the current item, from its start (Auto First is what goes back to the first one). A change
		// to another item still on its way is given up.
		const bool current = input->listIndex >= 0 && input->listIndex < int(input->list.size());
		cancelListTransition(input);
		switchListItem(input, current ? input->listIndex : firstEnabledItem(input), isPlaying(input));
		return;
	}
	if (input && input->isMedia()) {
		// Stopped at its end (a Video without Loop): back to the start, paused - also while the pause
		// is still on its way (libobs applies it on the next frame; an OnCompletion trigger's Restart
		// comes right after it): restarted "playing" it played on and reached the end again.
		const bool stoppedAtEnd = input->atMarkOut && input->type == InputType::Video && !input->looping;
		if (!stoppedAtEnd)
			input->atMarkOut = false; // (at the end it clears itself once the time is back: checkMarks)
		if (isPlaying(input) && !stoppedAtEnd)
			withAudioFaded(
				input,
				[this](Input *in) {
					if (markIn(in) > 0)
						obs_source_media_set_time(in->source, markIn(in)); // still open: seek
					else
						obs_source_media_restart(in->source);
				},
				SeekSettleMs);
		else
			obs_source_media_set_time(input->source, std::max<qint64>(markIn(input), 0));
	}
	emit stateChanged();
}

// ---------------------------------------------------------------------------
// List inputs ("List": see docs/07-entrada-list.md)

bool Engine::isPlaying(Input *input) const
{
	if (input && input->photos)
		return input->photos->playing;
	if (listOnImage(input))
		return input->listPlaying;
	return input && input->isMedia() && obs_source_media_get_state(input->source) == OBS_MEDIA_STATE_PLAYING;
}

void Engine::toggleMute(Input *input)
{
	if (!input)
		return;
	// The "Audio" button: the mixer's on/off (which Auto also drives), not a libobs mute.
	audioEngine->setOn(input->source, !audioEngine->isOn(input->source));
	emit stateChanged();
}

bool Engine::isMuted(Input *input) const
{
	return input && !audioEngine->isOn(input->source);
}

// ---------------------------------------------------------------------------
// Switching

void Engine::pauseAll()
{
	for (auto &input : inputList) {
		if (input->photos) {
			input->photos->playing = false;
			photosSyncTimer(input.get());
		}
		input->listPlaying = false;
		if (input->isMedia() && obs_source_media_get_state(input->source) == OBS_MEDIA_STATE_PLAYING)
			pauseMedia(input.get());
		syncListTimer(input.get(), false);
	}
	emit stateChanged();
}

// ---------------------------------------------------------------------------
// Overlays and FTB

void Engine::setTransitionOption(Input *input, bool Input::*flag, bool on)
{
	if (!input || input->*flag == on)
		return;
	input->*flag = on;
	emit stateChanged(); // the project autosaves
}

// Going on air with "Automatically Restart": a Video from Mark In, a List's current item from its
// start, Photos from the first photo. Playing (or not) is up to "Automatically Play".
void Engine::restartForAir(Input *input)
{
	if (input->photos) {
		photosGoTo(input, 0);
		return;
	}
	if (input->type == InputType::List) {
		if (input->listIndex >= 0 && input->listIndex < int(input->list.size()))
			listGoTo(input, input->listIndex, input->autoPlay || isPlaying(input));
		return;
	}
	if (!input->isMedia())
		return;
	input->atMarkOut = false;
	const qint64 start = std::max<qint64>(markIn(input), 0);
	if (isPlaying(input))
		withAudioFaded(input, [start](Input *in) { obs_source_media_set_time(in->source, start); }, SeekSettleMs);
	else
		obs_source_media_set_time(input->source, start);
}

void Engine::autoPlay(Input *input)
{
	if (input && input->photos) {
		// Photos play only when "Automatically Play" is on (off by default for them).
		if (!input->photos->playing) {
			input->photos->playing = true;
			photosSyncTimer(input);
			emit stateChanged();
		}
		return;
	}
	if (!input || !input->isMedia())
		return;
	input->listPlaying = true;
	if (listOnImage(input)) {
		syncListTimer(input, true);
		return;
	}
	if (obs_source_media_get_state(input->source) != OBS_MEDIA_STATE_PLAYING)
		playMedia(input);
}

void Engine::autoPauseIfIdle(Input *input)
{
	if (input && !isOnAir(input))
		TitleSource::offAir(input->source); // a title shows its design again (Preview)
	if (input && !input->autoPause)
		return; // "Automatically Pause after Transition" off: it keeps running off air
	// Photos ("Automatically Pause after Transition"): it stops changing once off air. It
	// does not start by itself on air ("Automatically Play" is off for Photos).
	if (input && input->photos && !isOnAir(input) && input->photos->playing) {
		input->photos->playing = false;
		photosSyncTimer(input);
		emit stateChanged();
		return;
	}
	if (!input || !input->isMedia() || isOnAir(input))
		return;
	input->listPlaying = false;
	if (obs_source_media_get_state(input->source) == OBS_MEDIA_STATE_PLAYING)
		pauseMedia(input);
	syncListTimer(input, false);
	emit stateChanged();
}

// ---------------------------------------------------------------------------
// Outputs
