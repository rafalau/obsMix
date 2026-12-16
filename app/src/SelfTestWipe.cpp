// --selftest: the Wipe Deck (docs/45): videos picked in the window make an input with them side by side, in a loop on
// air; the next one leaves it as it was; the project keeps the deck and the wipes; a removed wipe closes its videos.
// OBSMIX_SELFTEST_ONLY=wipe runs only these (and the ready-made layouts).

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "LayerLayouts.hpp"
#include "WipeDeckWindow.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QPointer>

#include <memory>

namespace {

// The layers of a wipe with a picture in their window, read on the input itself.
int shownWindows(const QImage &image, const Input *wipe)
{
	int shown = 0;
	for (int n = 1; n <= Engine::WipeMax; n++) {
		const Layer &l = wipe->layers[size_t(Input::layerSlot(n) - 1)];
		if (!l.assetId || image.isNull())
			continue;
		const QRectF box = placementBox(l.placement);
		const QPoint centre(int(box.center().x() * image.width()), int(box.center().y() * image.height()));
		shown += qAlpha(image.pixel(centre)) > 200 ? 1 : 0;
	}
	return shown;
}

QList<int> assetLayers(const Input *in)
{
	QList<int> ids;
	if (in)
		for (const Layer &l : in->layers)
			if (l.assetId)
				ids << l.assetId;
	return ids;
}

} // namespace

void SelfTest::addWipeChecks()
{
	if (files.size() < 2)
		return;
	struct State {
		QStringList paths;
		QPointer<WipeDeckWindow> window;
		Input *two = nullptr, *eight = nullptr;
		size_t assetsBefore = 0;
		qsizetype deckBefore = 0;
		QList<int> twoLayers;
		QJsonObject project;
		std::vector<Input *> opened;
	};
	auto st = std::make_shared<State>();
	add(0, [this, st] {
		// Nine files to pick from (copies of the same two videos).
		for (int i = 0; i < 9; i++) {
			const QString to = QDir::temp().filePath(QStringLiteral("obsmix-wipe-%1.mp4").arg(i + 1));
			QFile::remove(to);
			QFile::copy(files[i % 2], to);
			st->paths << to;
		}
		st->assetsBefore = engine->assets().size();
		st->deckBefore = engine->wipeDeck().size();
		st->window = new WipeDeckWindow(engine);
		st->window->addPaths(st->paths);
		st->window->toggle(st->paths[1]);
		const bool refused = !st->window->create(); // one video is not a wipe
		st->window->toggle(st->paths[0]);
		st->two = st->window->create();
		st->twoLayers = assetLayers(st->two);
		const Asset *first = st->two ? engine->layerAsset(st->two, Input::layerSlot(1)) : nullptr;
		check(QStringLiteral("wipe deck: 2 videos escolhidos viram um input, na ordem do clique"),
		      refused && engine->wipeDeck().size() == st->deckBefore + 9 && st->twoLayers.size() == 2 && first && first->path == st->paths[1],
		      QStringLiteral("one video refused %1, layers %2, '%3'")
			      .arg(refused)
			      .arg(st->twoLayers.size())
			      .arg(st->two ? st->two->name : QString()));
		if (st->two)
			engine->cutDirect(st->two);
	});
	add(2500, [this, st] {
		if (!st->two)
			return;
		const Asset *a = engine->layerAsset(st->two, Input::layerSlot(1));
		const int shown = shownWindows(render(st->two->sceneSource(), engine->baseWidth(), engine->baseHeight()), st->two);
		const qint64 at = obs_source_media_get_time(a->source);
		OBSDataAutoRelease s = obs_source_get_settings(a->source);
		check(QStringLiteral("wipe deck: no ar os videos andam, em loop"),
		      shown == 2 && obs_source_media_get_state(a->source) == OBS_MEDIA_STATE_PLAYING && at > 500 && obs_data_get_bool(s, "looping"),
		      QStringLiteral("%1 windows with a picture, at %2 ms").arg(shown).arg(at));
		// The next one, with eight (a ninth is not taken).
		for (const QString &p : st->paths)
			st->window->toggle(p);
		st->eight = st->window->create();
	});
	add(2500, [this, st] {
		if (!st->eight)
			return;
		const bool same = assetLayers(st->two) == st->twoLayers && engine->program() == st->two;
		check(QStringLiteral("wipe deck: criar outro com 8 nao mexe no que esta no ar"),
		      assetLayers(st->eight).size() == 8 && same && engine->assets().size() == st->assetsBefore + 8,
		      QStringLiteral("layers %1; the first one the same %2; %3 videos open")
			      .arg(assetLayers(st->eight).size())
			      .arg(same)
			      .arg(engine->assets().size() - st->assetsBefore));
		engine->cutDirect(st->eight);
	});
	add(2500, [this, st] {
		if (st->two && st->eight) {
			const int shown = shownWindows(render(st->eight->sceneSource(), engine->baseWidth(), engine->baseHeight()), st->eight);
			check(QStringLiteral("wipe deck: 8 janelas com imagem"), shown == 8, QStringLiteral("%1 of 8").arg(shown));
			const QJsonObject project = st->project = engine->projectJson();
			int saved = 0;
			for (const QJsonValue &v : project["assets"].toArray())
				saved += v.toObject()["deck"].toBool() ? 1 : 0;
			const qsizetype deckSaved = project["wipeDeck"].toArray().size();
			Input *copy = engine->cloneInput(st->two);
			engine->removeFromWipeDeck(st->paths);
			const bool kept = assetLayers(st->two).size() == 2 && assetLayers(st->eight).size() == 8;
			auto open = [this, st] { return int(engine->assets().size() - st->assetsBefore); };
			engine->removeInput(st->eight);
			const int afterEight = open();
			engine->removeInput(st->two);
			const int afterTwo = open(); // the clone still shows them
			if (copy)
				engine->removeInput(copy);
			check(QStringLiteral("wipe deck: projeto guarda; apagar o wipe fecha os videos dele"),
			      deckSaved == st->deckBefore + 9 && saved == 8 && kept && afterEight == 2 && afterTwo == 2 && open() == 0,
			      QStringLiteral("deck saved %1, videos %2; out of the deck the wipes stay %3; videos open after removing each: %4, %5, %6")
				      .arg(deckSaved)
				      .arg(saved)
				      .arg(kept)
				      .arg(afterEight)
				      .arg(afterTwo)
				      .arg(open()));
		}
		delete st->window;
	});
	// The saved project opened again: the deck and both wipes are back (only these, beside what is open).
	add(1000, [this, st] {
		QJsonArray wipes;
		for (const QJsonValue &v : st->project["inputs"].toArray())
			if (v.toObject()["name"].toString().startsWith(QLatin1String("obsmix-wipe-")))
				wipes.append(v);
		const size_t before = engine->inputs().size();
		engine->loadProject(QJsonObject{{"inputs", wipes}, {"assets", st->project["assets"]}, {"wipeDeck", st->project["wipeDeck"]}});
		for (size_t i = before; i < engine->inputs().size(); i++)
			st->opened.push_back(engine->inputs()[i].get());
		if (st->opened.size() == 2)
			engine->cutDirect(st->opened[1]);
	});
	add(2500, [this, st] {
		const bool both = st->opened.size() == 2;
		const int layers = both ? int(assetLayers(st->opened[0]).size()) : 0;
		const int shown = both ? shownWindows(render(st->opened[1]->sceneSource(), engine->baseWidth(), engine->baseHeight()), st->opened[1]) : 0;
		check(QStringLiteral("wipe deck: o projeto reaberto volta com os wipes e o deck"),
		      layers == 2 && shown == 8 && engine->wipeDeck().size() == st->deckBefore + 9,
		      QStringLiteral("%1 wipes; the first with %2 videos, the second shows %3 of 8").arg(st->opened.size()).arg(layers).arg(shown));
		for (Input *in : st->opened)
			engine->removeInput(in);
		engine->removeFromWipeDeck(st->paths);
	});
	add(1500, [st] {
		for (const QString &p : st->paths)
			QFile::remove(p);
	});
}
