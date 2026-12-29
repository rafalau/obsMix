// Engine: how a List goes from one item to the next (docs/07): Cut, Fade, or a Stinger drawn above everything.

#include "Engine.hpp"

#include "ListFader.hpp"
#include "StillImage.hpp"
#include "Stinger.hpp"
#include "VideoProxy.hpp"

#include <util/platform.h>

#include <QTimer>

#include <algorithm>
#include <utility>

namespace {

qint64 msSince(uint64_t ns)
{
	return qint64((os_gettime_ns() - ns) / 1000000ULL);
}

} // namespace

void Engine::setListTransition(Input *input, ListTransition transition, int fadeMs, const StingerSettings &stinger)
{
	if (!input || input->type != InputType::List)
		return;
	input->listTransition = transition;
	input->listFadeMs = std::clamp(fadeMs, 50, 5000);
	const bool sameFile = input->listStinger.path == stinger.path && input->listStinger.values == stinger.values &&
			      input->listStinger.bindings == stinger.bindings;
	input->listStinger = stinger;
	// The video stays open only while the List uses it.
	const bool wanted = transition == ListTransition::Stinger && !stinger.path.isEmpty();
	if (!wanted || !sameFile)
		releaseListStinger(input);
	if (wanted && !input->listStingerMedia) {
		input->listStingerMedia =
			Stinger::createMedia(stinger.path, "List stinger", resolvedStingerSettings(stinger).values);
		if (input->listStingerMedia)
			obs_source_inc_showing(input->listStingerMedia);
	}
	if (transition == ListTransition::Fade && !input->listFader)
		input->listFader = ListFader::create();
	emit listChanged(input);
	emit stateChanged(); // the project autosaves
}

void Engine::releaseListStinger(Input *input)
{
	if (!input->listStingerMedia)
		return;
	Stinger::stop(input->listStingerMedia);
	obs_source_dec_showing(input->listStingerMedia);
	input->listStingerMedia = nullptr;
	input->listStingerPlaying = false;
	if (input->listWaitIndex >= 0 && input->listWaitStinger) { // its cut was still to come: now
		const int index = std::exchange(input->listWaitIndex, -1);
		if (index < int(input->list.size()))
			switchListItem(input, index, true);
	}
}

void Engine::listGoTo(Input *input, int index, bool play)
{
	if (!input || input->type != InputType::List || index < 0 || index >= int(input->list.size()))
		return;
	if (play && startListTransition(input, index))
		return;
	cancelListTransition(input);
	switchListItem(input, index, play);
}

bool Engine::startListTransition(Input *input, int index)
{
	if (input->listTransition == ListTransition::Cut || input->listIndex < 0 || input->listIndex >= int(input->list.size()))
		return false;
	if (input->listWaitIndex >= 0 && input->listWaitIndex < int(input->list.size())) {
		// One is already on its way to its cut: it goes to this item instead.
		if (input->listWaitIndex != index) {
			input->listWaitIndex = index;
			if (input->listWaitStinger) {
				input->listPendingIndex = -1;
				openListItemFirst(input, index);
			}
		}
		return true;
	}
	if (input->list[size_t(input->listIndex)].path == input->list[size_t(index)].path)
		return false; // the same file again (Loop) is not a change of item

	if (input->listTransition == ListTransition::Fade) {
		if (input->listPendingIndex == index)
			return true; // being opened already
		input->listPendingIndex = -1;
		if (!openListItemFirst(input, index)) // else finishPendingListItem goes on
			beginListFade(input, index);
		return true;
	}

	// The Stinger covers the whole Output, so only for a List that is on it. A video that did not open
	// (file gone) never holds the change back.
	if (!input->listStingerMedia || !isOnAir(input) || obs_source_media_get_duration(input->listStingerMedia) <= 0)
		return false;
	input->listWaitIndex = index;
	input->listWaitStinger = true;
	input->listWaitSince = os_gettime_ns();
	Stinger::setTitleValues(input->listStingerMedia, resolvedStingerSettings(input->listStinger).values);
	input->listStingerPlaying = true;
	obs_source_media_restart(input->listStingerMedia);
	Stinger::play(input->listStingerMedia);
	blog(LOG_INFO, "[obsMix List] '%s': stinger to item %d, cut at %d ms", input->name.toUtf8().constData(), index + 1,
	     input->listStinger.pointMs);
	input->listPendingIndex = -1;
	openListItemFirst(input, index); // ready by the cut
	return true;
}

void Engine::beginListFade(Input *input, int index)
{
	input->listWaitIndex = index;
	input->listWaitStinger = false;
	input->listWaitSince = os_gettime_ns();
	input->listFading = true;
	input->listFadeStart = 0;
	input->listFadePolls = 0;
	ListFader::setTarget(input->listFader, listPicture(input));
	ListFader::capture(input->listFader);
	VideoProxy::setTarget(input->proxy, input->listFader);
}

void Engine::endListFade(Input *input)
{
	if (!input->listFading)
		return;
	input->listFading = false;
	VideoProxy::setTarget(input->proxy, listPicture(input));
	ListFader::reset(input->listFader);
	ListFader::setTarget(input->listFader, nullptr);
}

void Engine::cancelListTransition(Input *input)
{
	input->listWaitIndex = -1; // (a stinger already on screen plays to its end)
	endListFade(input);
}

obs_source_t *Engine::listPicture(const Input *input)
{
	return input->listShowsImage ? input->listImage.Get() : input->source.Get();
}

void Engine::showListPicture(Input *input, bool image)
{
	input->listShowsImage = image;
	if (input->listFading)
		ListFader::setTarget(input->listFader, listPicture(input));
	else
		VideoProxy::setTarget(input->proxy, listPicture(input));
}

void Engine::listItemTaken(Input *input, uint64_t takeOverNs)
{
	if (!input->listFading)
		return;
	// A picture still being decoded starts the fade when it is there (pollListTransition).
	if (takeOverNs)
		input->listFadeStart = takeOverNs;
	else if (!input->listShowsImage)
		input->listFadeStart = os_gettime_ns() + 100000000ULL; // reopened: its first picture takes a moment
	if (input->listFadeStart)
		ListFader::start(input->listFader, input->listFadeStart, input->listFadeMs);
}

void Engine::pollListTransition(Input *input)
{
	if (input->listWaitIndex >= int(input->list.size()))
		input->listWaitIndex = -1;
	if (input->listFading)
		pollListFade(input);
	if (input->listStingerPlaying)
		pollListStinger(input);
	else if (input->listTransition == ListTransition::Stinger && input->listStingerMedia)
		startListStingerAhead(input);
}

void Engine::pollListFade(Input *input)
{
	const qint64 waited = msSince(input->listWaitSince);
	if (input->listWaitIndex >= 0) {
		const bool captured = ListFader::captured(input->listFader);
		// The next output frame keeps it. Counted in polls, not time: when obsMix was held up, so was that frame.
		constexpr int CapturePolls = 40; // of 15 ms
		if (!captured && ++input->listFadePolls < CapturePolls)
			return;
		const int index = std::exchange(input->listWaitIndex, -1);
		if (!captured) { // not drawn anywhere
			blog(LOG_WARNING, "[obsMix List] '%s': the old picture could not be kept: no fade", input->name.toUtf8().constData());
			endListFade(input);
		}
		switchListItem(input, index, true);
	} else if (!input->listFadeStart) {
		const bool ready = input->listShowsImage &&
				   StillImage::shownFile(input->listImage) == StillImage::requestedFile(input->listImage);
		if (ready || waited > 3000) {
			input->listFadeStart = os_gettime_ns();
			ListFader::start(input->listFader, input->listFadeStart, input->listFadeMs);
		}
	} else if (os_gettime_ns() > input->listFadeStart + uint64_t(input->listFadeMs + 80) * 1000000ULL) {
		endListFade(input);
	}
}

void Engine::pollListStinger(Input *input)
{
	const qint64 waited = msSince(input->listWaitSince);
	const obs_media_state state = obs_source_media_get_state(input->listStingerMedia);
	const qint64 time = obs_source_media_get_time(input->listStingerMedia);
	// Right after the restart the player may still tell the end of its last run.
	const bool running = state == OBS_MEDIA_STATE_PLAYING && time <= waited + 100;
	const bool over = state != OBS_MEDIA_STATE_PLAYING && waited > 300;
	if (input->listWaitIndex < 0) {
		if (over || waited > obs_source_media_get_duration(input->listStingerMedia) + 2000) {
			Stinger::stop(input->listStingerMedia);
			input->listStingerPlaying = false;
		}
		return;
	}
	// The cut is asked for ahead by what it takes: the sound's fade-out, and the instant the next video
	// starts at (switchListItem).
	const bool image = isImageFile(input->list[size_t(input->listWaitIndex)].path);
	const qint64 lead = image ? 15 : AudioEngine::HoldFadeMs + qint64(PreparedLeadNs / 1000000ULL);
	if (!(running && time >= input->listStinger.pointMs - lead) && !over && waited <= input->listStinger.pointMs + 1500)
		return;
	const int index = std::exchange(input->listWaitIndex, -1);
	const obs_media_state player = obs_source_media_get_state(input->source);
	blog(LOG_INFO, "[obsMix List] '%s': stinger cut asked at %lld ms of it, item at %lld ms", input->name.toUtf8().constData(),
	     (long long)time, (long long)obs_source_media_get_time(input->source));
	if (input->listPendingIndex != index) // else as soon as it is open (finishPendingListItem)
		switchListItem(input, index, isOnAir(input) || player == OBS_MEDIA_STATE_PLAYING || player == OBS_MEDIA_STATE_ENDED);
}

void Engine::startListStingerAhead(Input *input)
{
	// Auto Next: the Stinger starts before the item ends, so that its cut falls on the end.
	if (!input->listAutoNext || input->listPendingIndex >= 0 || input->id == scrubHoldId || !isPlaying(input) || !isOnAir(input))
		return;
	qint64 left = -1;
	if (listOnImage(input)) {
		left = input->listTimer->isActive() ? input->listTimer->remainingTime() : -1;
	} else if (listItemReady(input)) {
		const qint64 end = markOut(input) > 0 ? markOut(input) : obs_source_media_get_duration(input->source);
		if (end > 0)
			left = (end - obs_source_media_get_time(input->source)) * 100 / std::max(1, input->speed);
	}
	// The player tells its time ahead of the picture on screen (it decodes ahead, and a List's item starts
	// PreparedLeadNs after it was asked for).
	constexpr qint64 AheadMs = 120;
	if (left < 0 || left > input->listStinger.pointMs - (listOnImage(input) ? 0 : AheadMs))
		return;
	const int next = nextEnabledItem(input, input->listIndex, 1);
	if (next >= 0) {
		blog(LOG_INFO, "[obsMix List] '%s': item %d has %lld ms left", input->name.toUtf8().constData(), input->listIndex + 1,
		     (long long)left);
		startListTransition(input, next);
	}
}
