// Wipe Deck (docs/45): a list of videos kept in the project, and wipes made with them: a new transparent input with
// 2 to 8 videos side by side, each on its own layer. The videos are Assets (no sound, in a loop while on air), picked
// from the deck or from the project's Lists.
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

Input *Engine::addWipe(const QStringList &paths, const std::vector<Placement> &windows, const WipeOptions &options)
{
	const int count = int(paths.size());
	if (count < WipeMin || count > WipeMax || windows.size() < size_t(count))
		return nullptr;
	QStringList names;
	for (const QString &path : paths) {
		if (!isVideoFile(path))
			return nullptr;
		names << QFileInfo(path).completeBaseName();
	}
	Input *wipe = addColourInput(QColor(0, 0, 0, 0), names.join(QStringLiteral(" + ")));
	if (!wipe)
		return nullptr;
	if (!updateWipe(wipe, paths, &windows, options)) {
		removeInput(wipe);
		return nullptr;
	}
	emit inputsChanged();
	return wipe;
}

namespace {

void wipeBorder(Placement &window, bool on)
{
	window.border = on;
	if (!on)
		return;
	window.borderColour = QColor(0, 0, 0, 89); // 65 % transparent
	window.thickness = 5;
	window.radius = 0;
	window.borderOutside = true;
	window.borderTop = window.borderBottom = window.borderLeft = window.borderRight = true;
}

} // namespace

// The same file in two wipes is opened once.
Asset *Engine::wipeAsset(const QString &path)
{
	for (const auto &a : assetList)
		if (a->deck && a->path == path)
			return a.get();
	Asset *asset = addAsset(path);
	if (asset)
		asset->deck = true;
	return asset;
}

bool Engine::isWipe(const Input *input) const
{
	if (!input || input->type != InputType::Colour)
		return false;
	for (int n = 1; n <= WipeMax; n++) {
		const Asset *asset = layerAsset(input, Input::layerSlot(n));
		if (asset && asset->deck)
			return true;
	}
	return false;
}

QStringList Engine::wipeVideos(const Input *wipe) const
{
	QStringList paths;
	for (int n = 1; n <= WipeMax; n++)
		if (const Asset *asset = layerAsset(wipe, Input::layerSlot(n)); asset && asset->deck)
			paths << asset->path;
	return paths;
}

WipeOptions Engine::wipeOptions(const Input *wipe) const
{
	WipeOptions options;
	const int under = Input::layerSlot(0), first = Input::layerSlot(1);
	if (const Input *in = layerInput(wipe, under))
		options.backgroundInput = in->id;
	else if (const Asset *asset = layerAsset(wipe, under))
		options.backgroundAsset = asset->id;
	options.captions = wipe->layers[size_t(first - 1)].caption;
	options.border = wipe->layers[size_t(first - 1)].placement.border;
	return options;
}

bool Engine::updateWipe(Input *wipe, const QStringList &paths, const std::vector<Placement> *windows, const WipeOptions &options)
{
	const int count = int(paths.size());
	if (!wipe || count < WipeMin || count > WipeMax || (windows && windows->size() < size_t(count)))
		return false;
	if (!windows && count != int(wipeVideos(wipe).size()))
		return false; // other number of windows: a layout is needed
	for (const QString &path : paths)
		if (!isVideoFile(path))
			return false;
	auto nameOf = [](const QStringList &files) {
		QStringList names;
		for (const QString &path : files)
			names << QFileInfo(path).completeBaseName();
		return names.join(QStringLiteral(" + "));
	};
	const QStringList before = wipeVideos(wipe);
	std::vector<int> oldAssets;
	for (const Layer &l : wipe->layers)
		if (l.assetId)
			oldAssets.push_back(l.assetId);

	beginAssetBatch();
	// Layer 0 (under the windows, as in the ready-made layouts) holds the background.
	const int under = Input::layerSlot(0);
	if (Input *background = findInput(options.backgroundInput))
		setLayerInput(wipe, under, background);
	else if (Asset *picture = findAsset(options.backgroundAsset))
		setLayerAsset(wipe, under, picture);
	else
		setLayerInput(wipe, under, nullptr);
	for (int n = 1; n <= WipeMax; n++) {
		const int slot = Input::layerSlot(n);
		if (n > count) {
			setLayerCaption(wipe, slot, false);
			setLayerInput(wipe, slot, nullptr);
			setPlacement(wipe, slot, Placement());
			continue;
		}
		setLayerAsset(wipe, slot, wipeAsset(paths[n - 1]));
		Placement window = windows ? (*windows)[size_t(n - 1)] : placement(wipe, slot);
		if (windows || window.border != options.border) // a border set by hand stays while the choice is the same
			wipeBorder(window, options.border);
		setPlacement(wipe, slot, window);
		setLayerCaption(wipe, slot, options.captions);
	}
	endAssetBatch();
	// The name follows the videos, unless the operator gave it another.
	if (before.isEmpty() || wipe->name == nameOf(before))
		renameInput(wipe, nameOf(paths));
	// The videos no wipe shows any more close.
	for (int id : oldAssets)
		if (Asset *asset = findAsset(id); asset && asset->deck && assetUsers(asset).isEmpty())
			removeAsset(asset);
	emit stateChanged();
	return true;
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
