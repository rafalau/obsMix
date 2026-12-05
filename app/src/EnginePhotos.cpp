// Engine: the Photos input ("Photos", docs/19). Every picture of a folder, shown one after
// another with an effect between them. The input's source is an OBS transition; each photo is an
// obsMix still image (decoded on a worker thread, already canvas-sized with its borders), and the
// next one is decoded ahead, so a change never waits for the disk or stalls the video thread.

#include "Engine.hpp"
#include "StillImage.hpp"
#include "VideoProxy.hpp"

#include <QCollator>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QRandomGenerator>
#include <QTimer>

#include <algorithm>
#include <cstring>
#include <thread>

namespace {

// The effects between photos: OBS's own transitions with their settings.
struct PhotoEffect {
	const char *name;  // saved in the project
	const char *label; // shown
	const char *id;    // OBS transition
	const char *luma = nullptr; // wipe_transition: its luma image
	bool invert = false;
	const char *direction = nullptr; // slide / swipe
	bool swipeIn = false;
};

const std::vector<PhotoEffect> &effects()
{
	static const std::vector<PhotoEffect> list = {
		{"Fade", "Fade", "fade_transition"},
		{"Cut", "Cut", "cut_transition"},
		{"Slide", "Slide", "slide_transition", nullptr, false, "left"},
		{"SlideReverse", "Slide Reverse", "slide_transition", nullptr, false, "right"},
		{"VerticalSlide", "Vertical Slide", "slide_transition", nullptr, false, "up"},
		{"VerticalSlideReverse", "Vertical Slide Reverse", "slide_transition", nullptr, false, "down"},
		{"Fly", "Fly", "swipe_transition", nullptr, false, "left", true},
		{"FlyReverse", "Fly Reverse", "swipe_transition", nullptr, false, "right", true},
		{"Wipe", "Wipe", "wipe_transition", "linear-h.png"},
		{"WipeReverse", "Wipe Reverse", "wipe_transition", "linear-h.png", true},
		{"VerticalWipe", "Vertical Wipe", "wipe_transition", "linear-v.png"},
		{"VerticalWipeReverse", "Vertical Wipe Reverse", "wipe_transition", "linear-v.png", true},
		{"BarnDoor", "Barn Door", "wipe_transition", "barndoor-v.png"},
		{"Iris", "Iris", "wipe_transition", "iris.png"},
		{"Clock", "Clock", "wipe_transition", "clock.png"},
		{"Blinds", "Blinds", "wipe_transition", "blinds-h.png"},
		{"FadeToBlack", "Fade to Black", "fade_to_color_transition"},
	};
	return list;
}

const PhotoEffect &effectFor(const QString &name)
{
	for (const PhotoEffect &e : effects())
		if (name == QLatin1String(e.name))
			return e;
	return effects().front();
}

OBSSourceAutoRelease makeTransition(const PhotoEffect &effect, const QString &inputName)
{
	OBSDataAutoRelease settings = obs_data_create();
	if (effect.luma) {
		obs_data_set_string(settings, "luma_image", effect.luma);
		obs_data_set_bool(settings, "luma_invert", effect.invert);
	}
	if (effect.direction)
		obs_data_set_string(settings, "direction", effect.direction);
	if (effect.swipeIn)
		obs_data_set_bool(settings, "swipe_in", true);
	return obs_source_create_private(effect.id, (inputName + QStringLiteral(" photos")).toUtf8().constData(),
					 settings);
}

// The pictures of a folder in the chosen order (worker thread: it reads the disk).
QStringList readFolder(const QString &folder, PhotoSettings::Order order, const QStringList &custom)
{
	QFileInfoList entries = QDir(folder).entryInfoList(QDir::Files | QDir::Readable);
	entries.erase(std::remove_if(entries.begin(), entries.end(),
				     [](const QFileInfo &f) { return !Engine::isImageFile(f.fileName()); }),
		      entries.end());
	if (order == PhotoSettings::Order::Date) {
		std::stable_sort(entries.begin(), entries.end(), [](const QFileInfo &a, const QFileInfo &b) {
			return a.lastModified() < b.lastModified();
		});
	} else {
		QCollator collator; // "img2" before "img10"
		collator.setNumericMode(true);
		collator.setCaseSensitivity(Qt::CaseInsensitive);
		std::sort(entries.begin(), entries.end(), [&collator](const QFileInfo &a, const QFileInfo &b) {
			return collator.compare(a.fileName(), b.fileName()) < 0;
		});
		if (order == PhotoSettings::Order::Random)
			std::shuffle(entries.begin(), entries.end(), *QRandomGenerator::global());
		if (order == PhotoSettings::Order::Custom) {
			// The dragged order; photos added to the folder since then go last (by name).
			auto rank = [&custom](const QFileInfo &f) {
				const qsizetype at = custom.indexOf(f.fileName());
				return at < 0 ? custom.size() : at;
			};
			std::stable_sort(entries.begin(), entries.end(),
					 [&rank](const QFileInfo &a, const QFileInfo &b) { return rank(a) < rank(b); });
		}
	}
	QStringList files;
	for (const QFileInfo &f : entries)
		files << f.absoluteFilePath();
	return files;
}

StillImage::Fit stillFit(PhotoSettings::Fit fit)
{
	switch (fit) {
	case PhotoSettings::Fit::Transparent:
		return StillImage::Fit::Transparent;
	case PhotoSettings::Fit::Fill:
		return StillImage::Fit::Fill;
	case PhotoSettings::Fit::BlackBorders:
		break;
	}
	return StillImage::Fit::BlackBorders;
}

bool ready(obs_source_t *still)
{
	return still && obs_source_get_width(still) > 0;
}

QString fileOf(obs_source_t *still)
{
	return StillImage::requestedFile(still);
}

} // namespace

QJsonObject PhotoSettings::toJson() const
{
	static const char *fits[] = {"black", "transparent", "fill"};
	static const char *orders[] = {"name", "date", "random", "custom"};
	QJsonObject o{{"seconds", seconds},       {"effect", effect},
		      {"effectMs", effectMs},     {"fit", fits[int(fit)]},
		      {"order", orders[int(order)]}, {"thumbnails", thumbnails}};
	if (!custom.isEmpty())
		o["custom"] = QJsonArray::fromStringList(custom);
	return o;
}

PhotoSettings PhotoSettings::fromJson(const QJsonObject &json)
{
	PhotoSettings s;
	s.seconds = std::max(0, json["seconds"].toInt(s.seconds));
	s.effect = json["effect"].toString(s.effect);
	s.effectMs = std::clamp(json["effectMs"].toInt(s.effectMs), 0, 10000);
	const QString fit = json["fit"].toString();
	s.fit = fit == QLatin1String("transparent") ? Fit::Transparent : fit == QLatin1String("fill") ? Fit::Fill : Fit::BlackBorders;
	const QString order = json["order"].toString();
	s.order = order == QLatin1String("date")     ? Order::Date
		  : order == QLatin1String("random") ? Order::Random
		  : order == QLatin1String("custom") ? Order::Custom
						     : Order::Name;
	for (const QJsonValue &name : json["custom"].toArray())
		s.custom << name.toString();
	s.thumbnails = json["thumbnails"].toBool(true);
	return s;
}

QStringList Engine::photoEffects()
{
	QStringList names;
	for (const PhotoEffect &e : effects())
		names << QString::fromLatin1(e.name);
	return names;
}

QString Engine::photoEffectLabel(const QString &effect)
{
	return QString::fromLatin1(effectFor(effect).label);
}

Input *Engine::addPhotosInput(const QString &folder, const PhotoSettings &settings)
{
	const QString name = QDir(folder).dirName().isEmpty() ? QStringLiteral("Photos") : QDir(folder).dirName();
	Input *input = createPhotosInput(InputType::Photos, name, folder, settings);
	if (input)
		photosScan(input, false);
	return input;
}

// A slideshow input (Photos, or a PowerPoint's pages), its folder not read yet.
Input *Engine::createPhotosInput(InputType type, const QString &name, const QString &folder, const PhotoSettings &settings)
{
	Input *input = addInput(type, name, nullptr);
	if (!input)
		return nullptr;
	input->looping = true; // back to the first photo after the last
	input->autoPlay = false; // a slideshow does not start by itself on air
	input->photos = std::make_unique<PhotosState>();
	PhotosState *ps = input->photos.get();
	ps->folder = folder;
	ps->timer = new QTimer(this);
	ps->timer->setSingleShot(true);
	connect(ps->timer, &QTimer::timeout, this, [this, id = input->id] {
		if (Input *in = findInput(id))
			photosNext(in);
	});
	ps->waitTimer = new QTimer(this);
	ps->waitTimer->setInterval(40);
	connect(ps->waitTimer, &QTimer::timeout, this, [this, id = input->id] {
		if (Input *in = findInput(id))
			photosArrived(in);
	});
	obs_transition_set_size(input->source, width, height);
	obs_transition_set_scale_type(input->source, OBS_TRANSITION_SCALE_ASPECT);
	setPhotoSettings(input, settings); // the effect's transition
	return input;
}

void Engine::setPhotoSettings(Input *input, const PhotoSettings &settings)
{
	if (!input || !input->photos)
		return;
	PhotosState *ps = input->photos.get();
	const PhotoSettings old = ps->settings;
	ps->settings = settings;

	// Another effect: a new transition becomes the input's source, showing the same photo.
	const PhotoEffect &effect = effectFor(settings.effect);
	if (old.effect != settings.effect || std::strcmp(obs_source_get_unversioned_id(input->source), effect.id) != 0) {
		OBSSourceAutoRelease transition = makeTransition(effect, input->name);
		if (transition) {
			obs_transition_set_size(transition, width, height);
			obs_transition_set_scale_type(transition, OBS_TRANSITION_SCALE_ASPECT);
			if (ps->shown)
				obs_transition_set(transition, ps->shown);
			// Colour filters move to the new source (applyColour puts them back).
			for (OBSSourceAutoRelease *f : {&input->adjustFilters[0], &input->keyFilters[0]}) {
				if (*f) {
					if (obs_source_t *parent = obs_filter_get_parent(*f))
						obs_source_filter_remove(parent, *f);
					*f = nullptr;
				}
			}
			obs_source_inc_showing(transition);
			VideoProxy::setTarget(input->proxy, transition);
			audioEngine->removeInput(input->source);
			obs_source_dec_showing(input->source);
			input->source = std::move(transition);
			audioEngine->addInput(input->source);
			applyColour(input);
		}
	}
	// Another fit: the pictures are made again (the one on screen changes without an effect).
	if (old.fit != settings.fit && ps->shown) {
		ps->next = nullptr;
		photosShow(input, ps->index, false);
	}
	// Another order: the folder is read again, staying on the same photo.
	if (old.order != settings.order)
		photosScan(input, true);
	photosSyncTimer(input);
	emit listChanged(input);
	emit stateChanged();
}

void Engine::refreshPhotos(Input *input)
{
	if (input && input->type == InputType::Slides)
		slidesConvert(input); // the deck again: drawn anew if it was saved since
	else if (input && input->photos)
		photosScan(input, true);
}

void Engine::setPhotoOrder(Input *input, const QStringList &files)
{
	if (!input || !input->photos)
		return;
	PhotosState *ps = input->photos.get();
	QStringList a = files, b = ps->files;
	a.sort();
	b.sort();
	if (a != b)
		return; // not the same photos (the folder was read again meanwhile)
	const QString current = ps->index < ps->files.size() ? ps->files[ps->index] : QString();
	ps->files = files;
	ps->index = std::max(0, int(files.indexOf(current)));
	ps->settings.order = PhotoSettings::Order::Custom;
	ps->settings.custom.clear();
	for (const QString &f : files)
		ps->settings.custom << QFileInfo(f).fileName();
	ps->next = nullptr; // the next photo may be another one now
	photosPrefetch(input);
	emit listChanged(input);
	emit stateChanged();
}

void Engine::photosScan(Input *input, bool keepCurrent)
{
	PhotosState *ps = input->photos.get();
	ps->scanning = true;
	const QString current = keepCurrent && ps->index < ps->files.size() ? ps->files[ps->index] : QString();
	std::thread([alive = engineAlive, engine = this, id = input->id, folder = ps->folder,
		     order = ps->settings.order, custom = ps->settings.custom, current] {
		const QStringList files = readFolder(folder, order, custom);
		if (!alive->load())
			return;
		QMetaObject::invokeMethod(
			engine,
			[engine, id, files, current] {
				Input *in = engine->findInput(id);
				if (!in || !in->photos)
					return;
				PhotosState *ps = in->photos.get();
				ps->scanning = false;
				ps->files = files;
				ps->next = nullptr;
				if (files.isEmpty()) {
					// Missing or empty folder: the input stays, showing nothing.
					ps->index = 0;
					ps->shown = nullptr;
					ps->coming = nullptr;
					ps->waitTimer->stop();
					obs_transition_set(in->source, nullptr);
				} else {
					int at = current.isEmpty() ? -1 : int(files.indexOf(current));
					// A project reopening: the photo that was on screen, by its name.
					for (int i = 0; at < 0 && !ps->startFile.isEmpty() && i < files.size(); i++)
						if (QFileInfo(files[i]).fileName() == ps->startFile)
							at = i;
					ps->startFile.clear();
					if (at >= 0 && ps->shown && fileOf(ps->shown) == current) {
						ps->index = at; // same photo on screen: nothing to change
						engine->photosPrefetch(in);
					} else {
						engine->photosShow(in, std::max(at, 0), false);
					}
				}
				engine->photosSyncTimer(in);
				emit engine->listChanged(in);
				emit engine->stateChanged();
			},
			Qt::QueuedConnection);
	}).detach();
}

OBSSourceAutoRelease Engine::photosStill(Input *input, const QString &file)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "file", file.toUtf8().constData());
	obs_data_set_int(settings, "fit", int(stillFit(input->photos->settings.fit)));
	return obs_source_create_private(StillImage::SourceId, (input->name + QStringLiteral(" photo")).toUtf8().constData(),
					 settings);
}

void Engine::photosShow(Input *input, int index, bool animated)
{
	PhotosState *ps = input->photos.get();
	if (index < 0 || index >= ps->files.size())
		return;
	ps->index = index;
	const QString file = ps->files[index];
	if (ps->next && fileOf(ps->next) == file)
		ps->coming = std::move(ps->next); // decoded ahead
	else if (!(ps->coming && fileOf(ps->coming) == file))
		ps->coming = photosStill(input, file);
	ps->comingAnimated = animated;
	ps->waitedMs = 0;
	ps->timer->stop(); // the time on a photo counts from when it shows
	photosArrived(input);
	emit listChanged(input);
	emit stateChanged();
}

void Engine::photosArrived(Input *input)
{
	PhotosState *ps = input->photos.get();
	if (!ps->coming) {
		ps->waitTimer->stop();
		return;
	}
	// Still decoding: wait (a few seconds at most; a picture that cannot be read shows nothing).
	if (!ready(ps->coming) && ps->waitedMs < 5000) {
		if (!ps->waitTimer->isActive())
			ps->waitTimer->start();
		ps->waitedMs += ps->waitTimer->interval();
		return;
	}
	ps->waitTimer->stop();
	const int ms = ps->settings.effectMs;
	if (ps->comingAnimated && ps->shown && ms > 0)
		obs_transition_start(input->source, OBS_TRANSITION_MODE_AUTO, uint32_t(ms), ps->coming);
	else
		obs_transition_set(input->source, ps->coming);
	ps->shown = std::move(ps->coming);
	photosPrefetch(input);
	photosSyncTimer(input);
}

void Engine::photosPrefetch(Input *input)
{
	PhotosState *ps = input->photos.get();
	int next = ps->index + 1;
	if (next >= ps->files.size())
		next = 0;
	if (ps->files.size() < 2 || (ps->next && fileOf(ps->next) == ps->files[next]))
		return;
	ps->next = photosStill(input, ps->files[next]);
}

void Engine::photosSyncTimer(Input *input)
{
	PhotosState *ps = input->photos.get();
	// While playing, each photo stays `seconds` (counted from when it shows, after its effect).
	const bool run = ps->playing && ps->settings.seconds > 0 && ps->files.size() > 1 && !ps->coming;
	if (!run) {
		ps->timer->stop();
		return;
	}
	if (!ps->timer->isActive())
		ps->timer->start(ps->settings.seconds * 1000 + ps->settings.effectMs);
}

void Engine::photosGoTo(Input *input, int index)
{
	if (!input || !input->photos || (index == input->photos->index && input->photos->shown))
		return;
	photosShow(input, index, true);
}

void Engine::photosNext(Input *input)
{
	if (!input || !input->photos || input->photos->files.isEmpty())
		return;
	PhotosState *ps = input->photos.get();
	int next = ps->index + 1;
	if (next >= ps->files.size()) {
		if (!input->looping) {
			// The end without Loop: it stays on the last photo, paused.
			ps->playing = false;
			photosSyncTimer(input);
			emit stateChanged();
			return;
		}
		next = 0;
	}
	photosShow(input, next, true);
}

void Engine::photosPrevious(Input *input)
{
	if (!input || !input->photos || input->photos->files.isEmpty())
		return;
	PhotosState *ps = input->photos.get();
	int previous = ps->index - 1;
	if (previous < 0) {
		if (!input->looping)
			return;
		previous = int(ps->files.size()) - 1;
	}
	photosShow(input, previous, true);
}

void Engine::photosRemoved(Input *input)
{
	if (!input->photos)
		return;
	PhotosState *ps = input->photos.get();
	delete ps->timer;
	delete ps->waitTimer;
	ps->timer = ps->waitTimer = nullptr;
	obs_transition_set(input->source, nullptr);
	ps->shown = nullptr;
	ps->next = nullptr;
	ps->coming = nullptr;
}

void Engine::photosFormatChanged()
{
	for (const auto &owned : inputList) {
		Input *input = owned.get();
		if (!input->photos)
			continue;
		obs_transition_set_size(input->source, width, height);
		// The pictures are made again at the new size.
		input->photos->next = nullptr;
		if (input->photos->shown)
			photosShow(input, input->photos->index, false);
	}
}
