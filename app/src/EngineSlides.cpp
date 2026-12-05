// The PowerPoint input (docs/37): a presentation shown slide by slide. Its pages are drawn as pictures on
// a worker thread (SlidesConverter: LibreOffice + poppler, kept in the cache), then it is a slideshow like
// Photos (EnginePhotos.cpp) that only moves when told: Next / Previous on the input, the API (NextSlide...),
// a shortcut or the phone page (/slides).

#include "Engine.hpp"

#include "SlidesConverter.hpp"

#include <QDir>
#include <QFileInfo>

#include <thread>

PhotoSettings Engine::slideDefaults()
{
	PhotoSettings s;
	s.seconds = 0;     // by hand only
	s.effect = QStringLiteral("Cut");
	s.effectMs = 300;  // if the operator picks Fade
	s.order = PhotoSettings::Order::Name; // slide-01, slide-02...
	return s;
}

Input *Engine::addSlidesInput(const QString &deck, const PhotoSettings &settings)
{
	const QString name = QFileInfo(deck).completeBaseName().isEmpty() ? QStringLiteral("PowerPoint")
									    : QFileInfo(deck).completeBaseName();
	Input *input = createPhotosInput(InputType::Slides, name, QString(), settings);
	if (!input)
		return nullptr;
	input->looping = false; // stays on the last slide
	input->photos->deck = deck;
	slidesConvert(input);
	return input;
}

void Engine::slidesConvert(Input *input)
{
	if (!input || !input->photos || input->photos->converting)
		return;
	PhotosState *ps = input->photos.get();
	ps->converting = true;
	const QString deck = ps->deck;
	const QString folder = SlidesConverter::cacheFolder(deck);
	emit progressNotice(tr("Loading %1...").arg(QFileInfo(deck).fileName()), false);
	emit stateChanged();
	std::thread([alive = engineAlive, engine = this, id = input->id, deck, folder, w = int(width)] {
		QString error;
		const bool ok = SlidesConverter::convert(deck, folder, std::max(w, 1280), &error);
		const int count = ok ? int(QDir(folder).entryList({QStringLiteral("slide-*.png")}, QDir::Files).size()) : 0;
		if (!alive->load())
			return;
		QMetaObject::invokeMethod(
			engine,
			[engine, id, deck, folder, ok, error, count] {
				Input *in = engine->findInput(id);
				if (!in || !in->photos)
					return;
				PhotosState *ps = in->photos.get();
				ps->converting = false;
				if (!ok) {
					blog(LOG_WARNING, "[obsMix] slides of '%s': %s", deck.toUtf8().constData(), error.toUtf8().constData());
					emit engine->deviceNotice(tr("'%1': the slides could not be made (%2)").arg(QFileInfo(deck).fileName(), error));
					emit engine->stateChanged();
					return;
				}
				// The same slide stays on screen when the deck is drawn again (Reload).
				const bool again = !ps->folder.isEmpty();
				if (again && ps->index < ps->files.size())
					ps->startFile = QFileInfo(ps->files[ps->index]).fileName();
				ps->folder = folder;
				engine->photosScan(in, false);
				emit engine->progressNotice(engine->tr("%1: %n slide(s) ready", nullptr, count)
								    .arg(QFileInfo(deck).fileName()),
							    true);
				blog(LOG_INFO, "[obsMix] slides of '%s' ready in %s", deck.toUtf8().constData(), folder.toUtf8().constData());
			},
			Qt::QueuedConnection);
	}).detach();
}
