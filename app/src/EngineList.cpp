// Engine: the List input ("List", docs/07-entrada-list.md).

#include "Engine.hpp"

#include "TitleSource.hpp"
#include "VideoProxy.hpp"

#include "Gpu.hpp"
#include "MediaProbe.hpp"
#include "StillImage.hpp"

#include <util/platform.h>

#include <cstdlib>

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

namespace {

ListItem makeListItem(const QString &path)
{
	ListItem item;
	item.path = path;
	item.title = QFileInfo(path).fileName();
	return item;
}

bool isPlaylistFile(const QString &path)
{
	const QString suffix = QFileInfo(path).suffix().toLower();
	return suffix == QLatin1String("m3u") || suffix == QLatin1String("m3u8");
}

// Files to add, with M3U playlists expanded into their entries.
QStringList expandListFiles(const QStringList &files)
{
	QStringList out;
	for (const QString &file : files)
		out << (isPlaylistFile(file) ? Engine::readM3u(file) : QStringList{file});
	return out;
}

} // namespace

bool Engine::isImageFile(const QString &path)
{
	static const QStringList images = {"png", "jpg", "jpeg", "bmp", "gif", "tga", "webp", "tif", "tiff", "psd"};
	return images.contains(QFileInfo(path).suffix().toLower());
}

QStringList Engine::readM3u(const QString &path)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
		return {};
	const QDir base = QFileInfo(path).absoluteDir();
	QStringList out;
	while (!file.atEnd()) {
		const QString line = QString::fromUtf8(file.readLine()).trimmed();
		if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
			continue;
		const QString entry = QDir::isRelativePath(line) ? base.absoluteFilePath(line) : line;
		if (QFileInfo(entry).isFile())
			out << QDir::cleanPath(entry);
	}
	return out;
}

bool Engine::writeM3u(const QString &path, const std::vector<ListItem> &items)
{
	QFile file(path);
	if (!file.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
		return false;
	QByteArray out = "#EXTM3U\n";
	for (const ListItem &item : items) {
		const qint64 seconds = item.durationMs > 0 ? item.durationMs / 1000 : -1;
		out += QStringLiteral("#EXTINF:%1,%2\n%3\n")
			       .arg(seconds)
			       .arg(item.title, QDir::toNativeSeparators(item.path))
			       .toUtf8();
	}
	return file.write(out) == out.size();
}

Input *Engine::addListInput(const QString &name, const QStringList &files, bool withAudio)
{
	// An empty List is allowed (Add Input with no files, or a project whose files are gone): it shows
	// nothing until items are added in the List panel.
	const QStringList paths = expandListFiles(files);
	// The media player starts empty; loadListItem() below picks the first item's source.
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_bool(settings, "looping", false);
	obs_data_set_bool(settings, "restart_on_activate", false);
	obs_data_set_bool(settings, "close_when_inactive", false);
	obs_data_set_bool(settings, "hw_decode", true);
	if (!withAudio)
		obs_data_set_bool(settings, "obsmix_no_audio", true); // Add Input: Audio Visible in Mixer off

	Input *input = addInput(InputType::List, name, settings);
	if (!input)
		return nullptr;
	for (const QString &path : paths)
		input->list.push_back(makeListItem(path));
	input->listIndex = 0;
	updateCaption(input); // a List's caption is its current video

	// Image items are shown by a still-image source (the media player cannot hold a still frame);
	// a second one decodes the next image item ahead of time.
	const QByteArray imageName = (name + QStringLiteral(" image")).toUtf8();
	input->listImage = obs_source_create_private(StillImage::SourceId, imageName.constData(), nullptr);
	input->listImageNext = obs_source_create_private(StillImage::SourceId, (imageName + " next").constData(), nullptr);
	obs_source_inc_showing(input->listImage);
	obs_source_inc_showing(input->listImageNext);
	if (!input->list.empty())
		loadListItem(input, 0, false);

	// Images have no end: a timer moves the list on while it plays (with Auto Next).
	input->listTimer = new QTimer(this);
	input->listTimer->setSingleShot(true);
	connect(input->listTimer, &QTimer::timeout, this, [this, id = input->id] {
		Input *in = findInput(id);
		if (!in)
			return;
		// An image "ends" after imageSeconds, and then the List rules apply as for a video: Auto
		// Next goes on (to the first item with Loop), without Auto Next Loop repeats it, and with
		// neither it stops there. The same image again simply stays (no reload).
		const int next = in->listAutoNext ? nextEnabledItem(in, in->listIndex, 1) : (in->looping ? in->listIndex : -1);
		if (next == in->listIndex && listOnImage(in)) {
			in->listTimer->start(in->imageSeconds * 1000);
			return;
		}
		listItemEnded(in, "image time");
	});

	// Videos and audio: go to the next item when the current one ends (libobs media thread).
	input->listContext = std::make_unique<std::pair<Engine *, int>>(this, input->id);
	input->mediaEnded.Connect(obs_source_get_signal_handler(input->source), "media_ended", onMediaEnded,
				  input->listContext.get());
	input->nextReady.Connect(obs_source_get_signal_handler(input->source), "next_file_ready", onNextFileReady,
				 input->listContext.get());
	probeListDurations(input);
	emit listChanged(input);
	emit stateChanged();
	return input;
}

void Engine::onMediaEnded(void *param, calldata_t *)
{
	auto *context = static_cast<std::pair<Engine *, int> *>(param);
	Engine *engine = context->first;
	const int id = context->second;
	QMetaObject::invokeMethod(
		engine,
		[engine, id] {
			Input *in = engine->findInput(id);
			if (!in || listOnImage(in) || in->atMarkOut)
				return; // (stopped at Mark Out already: that was this item's end)
			if (in->listPendingIndex >= 0)
				return; // another item is being opened: it takes over in a moment
			if (!listItemReady(in)) {
				// The file that was replaced (or a change still on its way): not this item's end.
				blog(LOG_INFO, "[obsMix List] '%s': end of the previous file ignored (item %d)",
				     in->name.toUtf8().constData(), in->listIndex + 1);
				return;
			}
			engine->listItemEnded(in, "media ended");
		},
		Qt::QueuedConnection);
}

void Engine::onNextFileReady(void *param, calldata_t *data)
{
	auto *context = static_cast<std::pair<Engine *, int> *>(param);
	Engine *engine = context->first;
	const int id = context->second;
	const QString path = QString::fromUtf8(calldata_string(data, "path"));
	QMetaObject::invokeMethod(
		engine,
		[engine, id, path] {
			Input *in = engine->findInput(id);
			if (!in || in->listPendingIndex < 0 || in->listPendingIndex >= int(in->list.size()) ||
			    in->list[size_t(in->listPendingIndex)].path != path)
				return; // the file opened ahead as usual (the next item), not one being waited for
			engine->finishPendingListItem(in);
		},
		Qt::QueuedConnection);
}

void Engine::onVideoEnded(void *param, calldata_t *)
{
	auto *context = static_cast<std::pair<Engine *, int> *>(param);
	Engine *engine = context->first;
	const int id = context->second;
	QMetaObject::invokeMethod(
		engine,
		[engine, id] {
			if (Input *in = engine->findInput(id); in && !in->looping)
				emit engine->inputEvent(in, QStringLiteral("OnCompletion"));
		},
		Qt::QueuedConnection);
}

void Engine::listItemEnded(Input *in, const char *reason)
{
	if (in->listWaitIndex >= 0)
		return; // its transition to the next item is already running
	// One line per item change, so a List that runs on by itself can be understood from the log.
	if (in->listIndex >= 0 && in->listIndex < int(in->list.size()))
		blog(LOG_INFO, "[obsMix List] '%s': item %d '%s' ended (%s) at %lld of %lld ms, state %d", in->name.toUtf8().constData(),
		     in->listIndex + 1, in->list[size_t(in->listIndex)].title.toUtf8().constData(), reason,
		     (long long)obs_source_media_get_time(in->source), (long long)obs_source_media_get_duration(in->source),
		     int(obs_source_media_get_state(in->source)));
	// Without Auto Next the item stays ended, or plays again with Loop on.
	const int next = in->listAutoNext ? nextEnabledItem(in, in->listIndex, 1) : (in->looping ? in->listIndex : -1);
	if (next >= 0) {
		listGoTo(in, next, true);
	} else {
		in->listPlaying = false;
		pauseMedia(in); // at Mark Out it is still playing; at the real end this does nothing
		emit stateChanged();
		emit inputEvent(in, QStringLiteral("OnCompletion")); // the List is over
	}
}

int Engine::nextEnabledItem(const Input *input, int from, int step) const
{
	const int count = int(input->list.size());
	int i = from;
	for (int tried = 0; tried < count; tried++) {
		i += step;
		if (i >= count) {
			if (!input->looping)
				return -1;
			i = 0;
		} else if (i < 0) {
			if (!input->looping)
				return -1;
			i = count - 1;
		}
		if (input->list[size_t(i)].enabled)
			return i;
	}
	return -1;
}

int Engine::firstEnabledItem(const Input *input) const
{
	for (size_t i = 0; i < input->list.size(); i++)
		if (input->list[i].enabled)
			return int(i);
	return -1;
}

void Engine::setListItems(Input *input, std::vector<ListItem> items)
{
	if (!input || input->type != InputType::List)
		return;
	input->listPendingIndex = -1; // the indexes change
	const bool stingerComing = input->listWaitIndex >= 0 && input->listWaitStinger &&
				   input->listWaitIndex < int(input->list.size());
	const QString goingTo = stingerComing ? input->list[size_t(input->listWaitIndex)].path : QString();
	cancelListTransition(input);
	// No items, or all of them off: the List stays (black) until items are added / switched on.
	if (items.empty()) {
		clearList(input);
		return;
	}
	if (std::none_of(items.begin(), items.end(), [](const ListItem &i) { return i.enabled; })) {
		input->list = std::move(items);
		showNoListItem(input);
		return;
	}

	const QString current =
		(input->listIndex >= 0 && input->listIndex < int(input->list.size())) ? input->list[size_t(input->listIndex)].path
										     : QString();
	// Durations already known survive edits.
	for (ListItem &item : items)
		if (item.durationMs < 0)
			for (const ListItem &old : input->list)
				if (old.path == item.path && old.durationMs >= 0)
					item.durationMs = old.durationMs;

	input->list = std::move(items);
	int keep = -1;
	for (size_t i = 0; i < input->list.size(); i++)
		if (input->list[i].path == current && input->list[i].enabled) {
			keep = int(i);
			break;
		}
	if (keep >= 0) {
		input->listIndex = keep;
		for (size_t i = 0; stingerComing && i < input->list.size(); i++)
			if (input->list[i].path == goingTo && input->list[i].enabled) {
				input->listWaitIndex = int(i); // the stinger on screen still cuts to its item
				break;
			}
		updateCaption(input); // a List's caption is its current video
		emit listChanged(input);
		emit stateChanged();
	} else {
		listGoTo(input, firstEnabledItem(input), isPlaying(input));
	}
	probeListDurations(input);
}

void Engine::clearList(Input *input)
{
	input->listPendingIndex = -1;
	if (input->listTimer)
		input->listTimer->stop();
	input->list.clear();
	showNoListItem(input);
}

void Engine::showNoListItem(Input *input)
{
	if (input->listTimer)
		input->listTimer->stop();
	input->listIndex = 0;
	updateCaption(input); // a List's caption is its current video
	input->listPlaying = false;
	input->atMarkOut = false;
	// Nothing on screen: the media player closes its file and the proxy shows the (empty) player.
	cancelListTransition(input);
	showListPicture(input, false);
	OBSDataAutoRelease media = obs_source_get_settings(input->source);
	obs_data_set_string(media, "local_file", "");
	obs_data_set_string(media, "next_file", ""); // nothing opened ahead either
	obs_source_update(input->source, media);
	obs_source_output_video(input->source, nullptr); // the last frame of the old file goes: black
	emit listChanged(input);
	emit stateChanged();
}

void Engine::addListFiles(Input *input, const QStringList &files)
{
	if (!input || input->type != InputType::List)
		return;
	std::vector<ListItem> items = input->list;
	for (const QString &path : expandListFiles(files))
		items.push_back(makeListItem(path));
	setListItems(input, std::move(items));
}

void Engine::setListAutoNext(Input *input, bool on)
{
	if (!input || input->type != InputType::List)
		return;
	input->listAutoNext = on;
	syncListTimer(input, isPlaying(input));
	emit listChanged(input);
}

void Engine::setListAutoFirst(Input *input, bool on)
{
	if (!input || input->type != InputType::List)
		return;
	input->listAutoFirst = on;
	emit listChanged(input);
}

void Engine::setListImageSeconds(Input *input, int seconds)
{
	if (!input || input->type != InputType::List)
		return;
	input->imageSeconds = std::clamp(seconds, 1, 3600);
	// An image on screen now counts the new time from now.
	if (input->listTimer && input->listTimer->isActive())
		input->listTimer->start(input->imageSeconds * 1000);
	emit listChanged(input);
	emit stateChanged(); // the project autosaves
}

void Engine::setListInterlaced(Input *input, bool on)
{
	if (!input || input->type != InputType::List)
		return;
	input->listInterlaced = on;
	emit listChanged(input);
}

void Engine::probeListDurations(Input *input)
{
	QStringList paths;
	for (const ListItem &item : input->list)
		if (item.durationMs < 0 && !isImageFile(item.path) && !paths.contains(item.path))
			paths << item.path;
	if (paths.isEmpty())
		return;

	// Reading durations opens every file: do it off the GUI thread, report back one by one.
	std::thread([alive = engineAlive, engine = this, id = input->id, paths] {
		for (const QString &path : paths) {
			const qint64 duration = MediaProbe::durationMs(path);
			if (!alive->load())
				return;
			QMetaObject::invokeMethod(
				engine,
				[engine, id, path, duration] {
					Input *in = engine->findInput(id);
					if (!in)
						return;
					for (ListItem &item : in->list)
						if (item.path == path)
							item.durationMs = duration < 0 ? 0 : duration;
					emit engine->listChanged(in);
				},
				Qt::QueuedConnection);
		}
	}).detach();
}

bool Engine::listOnImage(const Input *input)
{
	return input && input->type == InputType::List && input->listIndex >= 0 &&
	       input->listIndex < int(input->list.size()) && isImageFile(input->list[size_t(input->listIndex)].path);
}

bool Engine::listItemReady(const Input *in)
{
	if (in->type != InputType::List || in->listIndex < 0 || in->listIndex >= int(in->list.size()))
		return true;
	if (in->listLoadedIndex != in->listIndex)
		return false; // the change to this item has not reached the player yet
	if (qint64(os_gettime_ns() / 1000000) - in->listLoadedAtMs < 300)
		return false; // just opened: time / end may still be the previous file's
	// The player reports this item's length (known once probed): else it still has another file.
	const qint64 expected = in->list[size_t(in->listIndex)].durationMs;
	const qint64 duration = obs_source_media_get_duration(in->source);
	return expected <= 0 || duration <= 0 || std::llabs(duration - expected) <= 1000;
}

bool Engine::loadListItem(Input *input, int index, bool play)
{
	input->listIndex = index;
	updateCaption(input); // a List's caption is its current video
	input->listLoadedIndex = index;
	input->listLoadedAtMs = qint64(os_gettime_ns() / 1000000);
	const QString &file = input->list[size_t(index)].path;
	if (isImageFile(file)) {
		if (StillImage::requestedFile(input->listImageNext) == file) {
			// Decoded ahead: just show it.
			std::swap(input->listImage, input->listImageNext);
		} else {
			OBSDataAutoRelease image = obs_data_create();
			obs_data_set_string(image, "file", file.toUtf8().constData());
			obs_source_update(input->listImage, image);
		}
		showListPicture(input, true);
		// The previous item may have been a video: silence and hold the media player.
		if (obs_source_media_get_state(input->source) == OBS_MEDIA_STATE_PLAYING)
			obs_source_media_play_pause(input->source, true);
		{
			OBSDataAutoRelease media = obs_source_get_settings(input->source);
			setNextListFile(input, media, index);
			obs_source_update(input->source, media);
		}
		prefetchListImage(input, index);
		return false;
	} else {
		OBSDataAutoRelease media = obs_source_get_settings(input->source);
		const QByteArray path = file.toUtf8();
		// The media player only reopens when the file changes: looping back to the same file
		// (one-video list, or one item left enabled) needs an explicit restart (see listGoTo).
		const bool sameFile = qstrcmp(obs_data_get_string(media, "local_file"), path.constData()) == 0;
		obs_data_set_string(media, "local_file", path.constData());
		obs_data_set_bool(media, "looping", false);
		obs_data_set_bool(media, "start_paused", !play);
		const qint64 start = input->list[size_t(index)].markIn;
		obs_data_set_int(media, "start_ms", start > 0 ? start : 0);
		// An ended item keeps its last frame until the next one shows (no black between items).
		obs_data_set_bool(media, "clear_on_media_end", false);
		obs_data_set_int(media, "next_play_at", int64_t(input->listPlayAt));
		setNextListFile(input, media, index);
		obs_source_update(input->source, media);
		showListPicture(input, false);
		prefetchListImage(input, index);
		return sameFile;
	}
}

void Engine::setNextListFile(Input *input, obs_data_t *media, int afterIndex)
{
	// The media player opens the item that comes next (as Auto Next / Loop would go) ahead of
	// time, paused on its first frame: switching to it shows its picture at once (no black) and
	// plays its sound from the first sample (no hold). Not for pictures (StillImage does those).
	input->listPreparedNext.clear();
	const int next = nextEnabledItem(input, afterIndex, 1);
	if (next >= 0 && next != afterIndex && !isImageFile(input->list[size_t(next)].path)) {
		const ListItem &item = input->list[size_t(next)];
		input->listPreparedNext = item.path;
		obs_data_set_string(media, "next_file", item.path.toUtf8().constData());
		obs_data_set_int(media, "next_start_ms", item.markIn > 0 ? item.markIn : 0);
	} else {
		obs_data_set_string(media, "next_file", "");
		obs_data_set_int(media, "next_start_ms", 0);
	}
}

void Engine::prefetchListImage(Input *input, int afterIndex)
{
	// The next image the list will reach (from this item on, as Auto Next / Loop would go).
	const int count = int(input->list.size());
	for (int step = 1; step <= count; step++) {
		const int i = afterIndex + step;
		if (i >= count && !input->looping)
			return;
		const ListItem &item = input->list[size_t(i % count)];
		if (!item.enabled)
			continue;
		if (!isImageFile(item.path))
			continue;
		if (i % count == afterIndex)
			return; // the only image is the one on screen
		OBSDataAutoRelease image = obs_data_create();
		obs_data_set_string(image, "file", item.path.toUtf8().constData());
		obs_source_update(input->listImageNext, image);
		return;
	}
}

void Engine::switchListItem(Input *input, int index, bool play)
{
	if (!input || input->type != InputType::List || index < 0 || index >= int(input->list.size()))
		return;

	if (input->listPendingIndex >= 0) {
		if (input->listPendingIndex == index && play)
			return; // already on its way (a second press)
		input->listPendingIndex = -1; // another choice replaces it
	}
	if (play && openListItemFirst(input, index))
		return;

	if (input->listTimer)
		input->listTimer->stop();
	// The next item, already open in the player: it takes over at once, its sound from the first
	// sample (no settle hold needed - nothing is reopened or seeked).
	const bool prepared = play && !input->listPreparedNext.isEmpty() &&
			      input->listPreparedNext == input->list[size_t(index)].path && timedStartsOk();
	input->listIndex = index; // shown right away; the file changes after the fade-out
	updateCaption(input); // a List's caption is its current video
	input->listLoadedIndex = -1; // until then, the player's time / end belong to the old file
	input->listPlaying = play;
	input->atMarkOut = false;
	emit listChanged(input);

	// Another video file: the old one plays to the switch (hold by audio time, see holdInput); the
	// same file again (Loop) is a seek, held at once.
	bool otherFile = false;
	if (index >= 0 && index < int(input->list.size()) && !isImageFile(input->list[size_t(index)].path)) {
		OBSDataAutoRelease media = obs_source_get_settings(input->source);
		otherFile = qstrcmp(obs_data_get_string(media, "local_file"), input->list[size_t(index)].path.toUtf8().constData()) != 0;
	}
	withAudioFaded(
		input,
		[this, index, play, prepared](Input *in) {
			if (index >= int(in->list.size()))
				return;
			// The new file starts at an instant chosen here (the player applies the change at its
			// next video tick, so "now" would not be it): its first frame and sample land there,
			// and the mixer opens exactly there.
			const uint64_t takeOver = os_gettime_ns() + PreparedLeadNs; // libobs places it on this clock
			in->listPlayAt = prepared ? takeOver : 0;
			const bool sameFile = loadListItem(in, index, play);
			in->listPlayAt = 0;
			listItemTaken(in, prepared ? takeOver : 0);
			// Prepared: the old file's sound has faded out; the new one comes in with a short fade
			// from the instant it took over (its timestamps start at the clock:
			// media_playback_play_now) - the old file's last buffered samples never sound.
			if (prepared)
				audioEngine->releaseInputAt(in->source, takeOver + PreparedJoinNs);
			if (listOnImage(in)) {
				syncListTimer(in, in->listPlaying);
			} else if (sameFile) {
				// Same file again (Loop): the player does not reopen it, so rewind it here - to
				// Mark In with a plain seek while the file is still open (restart + seek races).
				const qint64 start = markIn(in);
				const obs_media_state state = obs_source_media_get_state(in->source);
				const bool open = state == OBS_MEDIA_STATE_PLAYING || state == OBS_MEDIA_STATE_PAUSED;
				if (play && start > 0 && open) {
					obs_source_media_set_time(in->source, start);
					if (state == OBS_MEDIA_STATE_PAUSED)
						obs_source_media_play_pause(in->source, false);
				} else if (play) {
					obs_source_media_restart(in->source);
				} else {
					obs_source_media_play_pause(in->source, true);
					obs_source_media_set_time(in->source, std::max<qint64>(markIn(in), 0));
				}
			}
			emit listChanged(in);
		},
		play ? SeekSettleMs : 0, !prepared, otherFile);
}

bool Engine::openListItemFirst(Input *input, int index)
{
	// Only a video that is not open ahead already, not the file playing now (Loop: a seek), and only
	// when the switch can be timed (see timedStartsOk: else the prepared switch is not used either).
	const QString &path = input->list[size_t(index)].path;
	if (isImageFile(path) || path == input->listPreparedNext || !timedStartsOk())
		return false;
	OBSDataAutoRelease media = obs_source_get_settings(input->source);
	if (QString::fromUtf8(obs_data_get_string(media, "local_file")) == path)
		return false;
	// Opened as the next file: the player decodes its first picture while the current video plays on.
	input->listPendingIndex = index;
	input->listPendingSince = os_gettime_ns();
	input->listPreparedNext = path;
	const qint64 start = input->list[size_t(index)].markIn;
	obs_data_set_string(media, "next_file", path.toUtf8().constData());
	obs_data_set_int(media, "next_start_ms", start > 0 ? start : 0);
	obs_source_update(input->source, media);
	blog(LOG_INFO, "[obsMix List] '%s': opening item %d before switching to it", input->name.toUtf8().constData(), index + 1);
	QTimer::singleShot(ListOpenWaitMs, this, [this, id = input->id, index, since = input->listPendingSince] {
		Input *in = findInput(id);
		if (in && in->listPendingIndex == index && in->listPendingSince == since) { // this wait, not a later one
			blog(LOG_WARNING, "[obsMix List] '%s': item %d not ready after %d ms, switching anyway",
			     in->name.toUtf8().constData(), index + 1, ListOpenWaitMs);
			finishPendingListItem(in);
		}
	});
	return true;
}

void Engine::finishPendingListItem(Input *input)
{
	const int index = input->listPendingIndex;
	input->listPendingIndex = -1;
	blog(LOG_INFO, "[obsMix List] '%s': item %d ready after %llu ms", input->name.toUtf8().constData(), index + 1,
	     (unsigned long long)((os_gettime_ns() - input->listPendingSince) / 1000000ULL));
	if (index < 0 || index >= int(input->list.size()))
		return;
	if (input->listWaitIndex >= 0 && input->listWaitStinger)
		return; // ready before the stinger's cut, which switches to it
	if (input->listTransition == ListTransition::Fade && input->listFader)
		beginListFade(input, index);
	else
		switchListItem(input, index, true); // now the prepared switch
}

void Engine::listNext(Input *input)
{
	if (input && input->photos) {
		photosNext(input); // the same buttons move a Photos input
		return;
	}
	if (!input || input->type != InputType::List)
		return;
	const int next = nextEnabledItem(input, input->listIndex, 1);
	if (next >= 0)
		listGoTo(input, next, isPlaying(input) || isOnAir(input));
}

void Engine::listPrevious(Input *input)
{
	if (input && input->photos) {
		photosPrevious(input);
		return;
	}
	if (!input || input->type != InputType::List)
		return;
	const int previous = nextEnabledItem(input, input->listIndex, -1);
	if (previous >= 0)
		listGoTo(input, previous, isPlaying(input) || isOnAir(input));
}

bool Engine::listTimes(const Input *input, qint64 *elapsed, qint64 *total) const
{
	if (!input || input->type != InputType::List || input->listIndex < 0 || input->listIndex >= int(input->list.size()))
		return false;
	auto itemMs = [input](const ListItem &item) -> qint64 {
		if (isImageFile(item.path))
			return qint64(input->imageSeconds) * 1000;
		if (item.durationMs < 0)
			return -1;
		const qint64 end = item.markOut > 0 ? std::min(item.markOut, item.durationMs) : item.durationMs;
		return std::max<qint64>(0, end - std::max<qint64>(item.markIn, 0));
	};
	const ListItem &current = input->list[size_t(input->listIndex)];
	if (!current.enabled)
		return false;
	qint64 before = 0, all = 0;
	for (size_t i = 0; i < input->list.size(); i++) {
		if (!input->list[i].enabled)
			continue;
		const qint64 ms = itemMs(input->list[i]);
		if (ms < 0)
			return false;
		if (int(i) < input->listIndex)
			before += ms;
		all += ms;
	}
	// Within the current item: the image timer, or the player's time from Mark In.
	qint64 inItem = 0;
	if (listOnImage(input))
		inItem = (input->listTimer && input->listTimer->isActive())
				 ? qint64(input->imageSeconds) * 1000 - input->listTimer->remainingTime()
				 : 0;
	else
		inItem = obs_source_media_get_time(input->source) - std::max<qint64>(current.markIn, 0);
	*elapsed = std::clamp<qint64>(before + inItem, 0, all);
	*total = all;
	return true;
}

void Engine::goingOnAir(Input *input)
{
	if (input)
		TitleSource::playIn(input->source); // a title's TransitionIn (nothing for other inputs)
	// Auto First: a List always plays from its first item when it is taken to Output.
	if (input && input->type == InputType::List && input->listAutoFirst) {
		const int first = firstEnabledItem(input);
		if (first >= 0) {
			// Same item: rewound; another item: opened playing from its start. Without the List's own
			// transition: the Output's one is bringing it in.
			cancelListTransition(input);
			switchListItem(input, first, true);
			layersGoingOnAir(input);
			return;
		}
	}
	if (input && input->autoRestart)
		restartForAir(input);
	if (input && input->autoPlay)
		autoPlay(input);
	layersGoingOnAir(input);
}

void Engine::syncListTimer(Input *input, bool playing)
{
	if (!input || input->type != InputType::List || !input->listTimer)
		return;
	// While an image item plays, its time runs (what happens at the end depends on Auto Next / Loop).
	if (listOnImage(input) && playing) {
		if (!input->listTimer->isActive())
			input->listTimer->start(input->imageSeconds * 1000);
	} else {
		input->listTimer->stop();
	}
}
