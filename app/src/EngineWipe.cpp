// Wipe Deck (docs/45): a list of videos kept in the project, and wipes made with them: a new transparent input with
// 2 to 8 windows side by side, each on its own layer. The videos are Assets (no sound, in a loop while on air); the
// project's Lists are shown as they are (layers of the input).
#include "Engine.hpp"

#include <QFileInfo>
#include <QJsonArray>

#include <algorithm>

void Engine::addToWipeDeck(const QStringList &paths)
{
	const qsizetype before = deckFiles.size();
	for (const QString &path : paths)
		if (isVideoFile(path) && !deckFiles.contains(path))
			deckFiles << path;
	if (deckFiles.size() == before)
		return;
	emit wipeDeckChanged();
	emit stateChanged(); // the project autosaves
}

void Engine::removeFromWipeDeck(const QStringList &paths)
{
	const QStringList gone = paths; // it may be the deck itself
	if (!deckFiles.removeIf([&gone](const QString &p) { return gone.contains(p); }))
		return;
	emit wipeDeckChanged();
	emit stateChanged();
}

Input *Engine::addWipe(const std::vector<WipePick> &picks, const std::vector<Placement> &windows, const WipeOptions &options)
{
	const int count = int(picks.size());
	if (count < WipeMin || count > WipeMax || windows.size() < size_t(count))
		return nullptr;
	QStringList names;
	for (const WipePick &pick : picks) {
		if (pick.input) {
			const bool here = std::any_of(inputList.begin(), inputList.end(), [&pick](const auto &in) { return in.get() == pick.input; });
			if (!here)
				return nullptr;
			names << pick.input->name;
		} else if (isVideoFile(pick.path)) {
			names << QFileInfo(pick.path).completeBaseName();
		} else {
			return nullptr;
		}
	}
	Input *wipe = addColourInput(QColor(0, 0, 0, 0), names.join(QStringLiteral(" + ")));
	if (!wipe)
		return nullptr;
	// The same file in two wipes is opened once.
	auto deckAsset = [this](const QString &path) {
		for (const auto &a : assetList)
			if (a->deck && a->path == path)
				return a.get();
		Asset *asset = addAsset(path);
		if (asset)
			asset->deck = true;
		return asset;
	};
	beginAssetBatch();
	// Layer 0 (under the windows, as in the ready-made layouts) holds the background.
	if (!options.background.isEmpty())
		if (Asset *background = deckAsset(options.background))
			setLayerAsset(wipe, Input::layerSlot(0), background);
	for (int i = 0; i < count; i++) {
		const int slot = Input::layerSlot(i + 1);
		const WipePick &pick = picks[size_t(i)];
		if (pick.input)
			setLayerInput(wipe, slot, pick.input); // a List plays as it is: no second player
		else
			setLayerAsset(wipe, slot, deckAsset(pick.path));
		Placement window = windows[size_t(i)];
		if (options.border) {
			window.border = true;
			window.borderColour = QColor(0, 0, 0, 115); // 45 % opaque
			window.thickness = 10;
			window.borderOutside = true;
		}
		setPlacement(wipe, slot, window);
		if (options.captions)
			setLayerCaption(wipe, slot, true);
	}
	endAssetBatch();
	emit inputsChanged();
	return wipe;
}

// "wipeDeck": [{"path"}]
void Engine::wipeDeckToJson(QJsonObject &project) const
{
	QJsonArray files;
	for (const QString &path : deckFiles)
		files.append(QJsonObject{{"path", path}});
	if (!files.isEmpty())
		project["wipeDeck"] = files;
}

void Engine::loadWipeDeck(const QJsonObject &project)
{
	QStringList files;
	for (const QJsonValue &v : project["wipeDeck"].toArray())
		files << v.toObject()["path"].toString();
	addToWipeDeck(files);
}
