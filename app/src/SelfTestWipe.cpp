// --selftest: the Wipe Deck (docs/45): videos of a List picked in the window make an input with them side by side, in a
// loop on air; the next one leaves it as it was; the project keeps the wipes; a removed wipe closes its videos. Videos
// of two Lists picked together, with the background, captions and border asked for; Reset lets the picks go (the wipe
// made stays). OBSMIX_SELFTEST_ONLY=wipe runs only these (and the ready-made layouts).

#include "SelfTest.hpp"

#include "Engine.hpp"
#include "LayerLayouts.hpp"
#include "WipeDeckWindow.hpp"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QPointer>

#include <algorithm>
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
		Input *source = nullptr; // a List with the nine
		QList<int> twoLayers;
		QJsonObject project;
		std::vector<Input *> opened;
		Input *list = nullptr, *mixed = nullptr;
		int listTiles = 0;
		int resetLeft = -1;
		bool activeFirst = false;
		int filtered = -1;
		Asset *background = nullptr;
		QPointer<WipeDeckWindow> second;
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
		st->source = engine->addListInput(QStringLiteral("obsmix-wipe-source"), st->paths, false);
		st->window = new WipeDeckWindow(engine);
		st->window->setOptions({}); // not the operator's last choice
		st->window->showList(st->source);
		const bool fromList = st->window->tileCount() == 9 && st->window->picks() == QStringList{st->paths[0]}; // its active one
		st->window->reset();
		st->window->toggle(st->paths[1]);
		const bool refused = !st->window->create(); // one video is not a wipe
		st->window->toggle(st->paths[0]);
		st->two = st->window->create();
		st->twoLayers = assetLayers(st->two);
		const Asset *first = st->two ? engine->layerAsset(st->two, Input::layerSlot(1)) : nullptr;
		check(QStringLiteral("wipe deck: 2 videos escolhidos viram um input, na ordem do clique"),
		      fromList && refused && st->twoLayers.size() == 2 && first && first->path == st->paths[1],
		      QStringLiteral("the List's 9 with its active one picked %4; one video refused %1, layers %2, '%3'")
			      .arg(refused)
			      .arg(st->twoLayers.size())
			      .arg(st->two ? st->two->name : QString())
			      .arg(fromList));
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
			const bool deckSaved = !project.contains(QLatin1String("wipeDeck"));
			Input *copy = engine->cloneInput(st->two);
			engine->removeInput(st->source);
			st->source = nullptr;
			const bool kept = assetLayers(st->two).size() == 2 && assetLayers(st->eight).size() == 8;
			auto open = [this, st] { return int(engine->assets().size() - st->assetsBefore); };
			engine->removeInput(st->eight);
			const int afterEight = open();
			engine->removeInput(st->two);
			const int afterTwo = open(); // the clone still shows them
			if (copy)
				engine->removeInput(copy);
			check(QStringLiteral("wipe deck: projeto guarda; apagar o wipe fecha os videos dele"),
			      deckSaved && saved == 8 && kept && afterEight == 2 && afterTwo == 2 && open() == 0,
			      QStringLiteral("no deck of its own %1, videos %2; the List removed, the wipes stay %3; videos open after removing each: %4, %5, %6")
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
			if (const QString n = v.toObject()["name"].toString(); n.startsWith(QLatin1String("obsmix-wipe-")) && n != QLatin1String("obsmix-wipe-source"))
				wipes.append(v);
		const size_t before = engine->inputs().size();
		engine->loadProject(QJsonObject{{"inputs", wipes}, {"assets", st->project["assets"]}});
		for (size_t i = before; i < engine->inputs().size(); i++)
			st->opened.push_back(engine->inputs()[i].get());
		if (st->opened.size() == 2)
			engine->cutDirect(st->opened[1]);
	});
	add(2500, [this, st] {
		const bool both = st->opened.size() == 2;
		const int layers = both ? int(assetLayers(st->opened[0]).size()) : 0;
		const int shown = both ? shownWindows(render(st->opened[1]->sceneSource(), engine->baseWidth(), engine->baseHeight()), st->opened[1]) : 0;
		check(QStringLiteral("wipe deck: o projeto reaberto volta com os wipes"),
		      layers == 2 && shown == 8,
		      QStringLiteral("%1 wipes; the first with %2 videos, the second shows %3 of 8").arg(st->opened.size()).arg(layers).arg(shown));
		for (Input *in : st->opened)
			engine->removeInput(in);
		// A video of a List and one of another, on a background, with captions and a border.
		// It holds both videos of the wipe made below: Edit Wipe opens on it (other tests leave Lists with files[1]).
		st->list = engine->addListInput(QStringLiteral("obsmix-wipe-list"), {files[1], st->paths[3], st->paths[0]}, false);
		st->source = engine->addListInput(QStringLiteral("obsmix-wipe-source"), st->paths, false);
		st->background = engine->addAsset(files[0]); // the project's own: the wipe opens nothing for it
		st->assetsBefore = engine->assets().size();
		WipeOptions options;
		options.backgroundAsset = st->background ? st->background->id : 0;
		options.captions = true;
		options.border = true;
		st->second = new WipeDeckWindow(engine);
		st->second->setOptions(options);
		st->second->showList(st->list); // its active video (the first) comes picked
		st->second->setView(2); // as a list, then small icons: the same videos and picks
		const bool asList = st->second->currentView() == 2 && st->second->tileCount() == 3;
		st->second->setView(1);
		st->listTiles = asList && st->second->tileCount() == 3 && st->second->picks().size() == 1 ? st->second->tileCount() : -1;
		st->second->setView(0);
		st->activeFirst = st->second->picks() == QStringList{files[1]};
		st->second->setFilter(QStringLiteral("WIPE 4"));
		st->filtered = st->second->visibleTiles();
		st->second->setFilter({});
		st->second->showList(st->source);
		st->second->toggle(st->paths[0]);
		st->mixed = st->second->create();
		st->second->toggle(st->paths[1]);
		st->second->setFilter(QStringLiteral("wipe-2"));
		st->second->reset();
		st->resetLeft = int(st->second->picks().size()) + (st->second->tileCount() - st->second->visibleTiles());
		delete st->second;
		if (st->mixed)
			engine->cutDirect(st->mixed);
	});
	add(3000, [this, st] {
		const QString name = QStringLiteral("wipe deck: videos de uma List do projeto, com fundo, legenda e borda");
		if (!st->mixed) {
			check(name, false, QStringLiteral("not made"));
		} else {
			const int one = Input::layerSlot(1), two = Input::layerSlot(2);
			const Asset *background = engine->layerAsset(st->mixed, Input::layerSlot(0));
			const Layer &listLayer = st->mixed->layers[size_t(one - 1)];
			const Layer &videoLayer = st->mixed->layers[size_t(two - 1)];
			const Asset *fromList = engine->layerAsset(st->mixed, one);
			const Asset *fromDeck = engine->layerAsset(st->mixed, two);
			const Placement &p = videoLayer.placement;
			const bool border = p.border && p.borderOutside && p.thickness == 5 && p.borderColour == QColor(0, 0, 0, 89);
			const bool captions = listLayer.caption && videoLayer.caption;
			const QImage image = render(st->mixed->sceneSource(), engine->baseWidth(), engine->baseHeight());
			const QRectF box = placementBox(listLayer.placement);
			const bool listShown = !image.isNull() &&
					       qAlpha(image.pixel(int(box.center().x() * image.width()), int(box.center().y() * image.height()))) > 200;
			const bool inOrder = fromList && fromList->path == files[1] && fromDeck && fromDeck->path == st->paths[0];
			const int opened = int(engine->assets().size() - st->assetsBefore); // both videos
			const bool onBackground = background && background == st->background;
			// Edit Wipe: its videos come picked; one swapped and one more (3: the windows take a layout), then
			// one swapped again with the same number (a window moved by hand stays where it is).
			const int id = st->mixed->id;
			const Asset *gone = fromDeck;
			auto *edit = new WipeDeckWindow(engine);
			edit->startEdit(st->mixed);
			const bool prefilled = edit->picks() == QStringList{files[1], st->paths[0]} && edit->shownListId() == st->list->id;
			edit->toggle(st->paths[0]);
			edit->toggle(st->paths[5]);
			edit->toggle(st->paths[6]);
			const bool applied = edit->create() == st->mixed;
			const QStringList three = engine->wipeVideos(st->mixed);
			const bool closed = std::none_of(engine->assets().begin(), engine->assets().end(), [gone](const auto &a) { return a.get() == gone; });
			Placement moved = engine->placement(st->mixed, Input::layerSlot(3));
			moved.panX = 0.37;
			engine->setPlacement(st->mixed, Input::layerSlot(3), moved);
			edit->startEdit(st->mixed);
			edit->toggle(st->paths[6]);
			edit->toggle(st->paths[7]);
			edit->create();
			const bool kept = engine->placement(st->mixed, Input::layerSlot(3)).panX == 0.37;
			const QStringList after = engine->wipeVideos(st->mixed);
			const QString renamed = st->mixed->name;
			delete edit;
			check(QStringLiteral("wipe deck: Edit Wipe troca e inclui videos no mesmo input"),
			      prefilled && applied && engine->findInput(id) == st->mixed &&
				      three == QStringList{files[1], st->paths[5], st->paths[6]} && closed && kept &&
				      after == QStringList{files[1], st->paths[5], st->paths[7]} &&
				      engine->layerAsset(st->mixed, Input::layerSlot(0)) == st->background && renamed.endsWith(QLatin1String("obsmix-wipe-8")),
			      QStringLiteral("picked from the wipe, its List shown %1, applied %2, videos %3 then %4; the one taken out closed %5; a window moved "
					     "by hand kept %6; background kept %7; name '%8'")
				      .arg(prefilled)
				      .arg(applied)
				      .arg(three.size())
				      .arg(after.size())
				      .arg(closed)
				      .arg(kept)
				      .arg(engine->layerAsset(st->mixed, Input::layerSlot(0)) == st->background)
				      .arg(renamed));
			engine->removeInput(st->mixed);
			const bool listStays = engine->findInput(st->list->id) == st->list &&
					       engine->findAsset(st->background->id) == st->background; // and the background
			check(name, st->listTiles == 3 && st->activeFirst && st->filtered == 1 && st->resetLeft == 0 && inOrder && listShown && opened == 2 && onBackground && captions && border && listStays,
			      QStringLiteral("the List shows %1 videos (its active one picked %10, filtered %11); picked in order %2, its picture %3; files opened %4 (background %5); "
					     "captions %6; border %7; the List and the background after removing the wipe %8; after Reset %9 picked or hidden")
				      .arg(st->listTiles)
				      .arg(inOrder)
				      .arg(listShown)
				      .arg(opened)
				      .arg(onBackground)
				      .arg(captions)
				      .arg(border)
				      .arg(listStays)
				      .arg(st->resetLeft)
				      .arg(st->activeFirst)
				      .arg(st->filtered));
		}
		if (st->list)
			engine->removeInput(st->list);
		if (st->source)
			engine->removeInput(st->source);
		if (st->background && engine->findAsset(st->background->id) == st->background)
			engine->removeAsset(st->background);
	});
	add(1500, [st] {
		for (const QString &p : st->paths)
			QFile::remove(p);
	});
}
