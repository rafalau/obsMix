// Assets (docs/17): videos and images kept in the project only to be used on layers, without
// being inputs (no tile, no mixer channel, no audio), organised in folders like an editor's bins.
// A video asset plays in a loop while a composition that shows it is on air; off air it pauses
// and goes back to its start.
#include "Engine.hpp"
#include "StillImage.hpp"

#include <QCollator>
#include <QFileInfo>
#include <QJsonArray>

#include <algorithm>
#include <functional>
#include <map>

namespace {

const QStringList AssetImageTypes = {"png", "jpg", "jpeg", "bmp", "gif", "tga", "webp", "tif", "tiff"};
const QStringList AssetVideoTypes = {"mp4", "m4v", "mov", "mkv", "avi", "wmv", "flv", "webm", "ts",
				     "mts", "m2ts", "mxf", "mpg", "mpeg", "ogv", "gif"};

// "Clip 2" before "Clip 10", case ignored.
bool byName(const QString &a, const QString &b)
{
	static const QCollator collator = [] {
		QCollator c;
		c.setNumericMode(true);
		c.setCaseSensitivity(Qt::CaseInsensitive);
		return c;
	}();
	return collator.compare(a, b) < 0;
}

} // namespace

bool Engine::isVideoFile(const QString &path)
{
	return AssetVideoTypes.contains(QFileInfo(path).suffix().toLower());
}

bool Engine::isAssetFile(const QString &path)
{
	const QString ext = QFileInfo(path).suffix().toLower();
	return AssetImageTypes.contains(ext) || AssetVideoTypes.contains(ext);
}

void Engine::assetsTouched()
{
	if (assetBatch > 0) {
		assetBatchDirty = true;
		return;
	}
	emit assetsChanged();
	emit stateChanged(); // the project autosaves
}

void Engine::endAssetBatch()
{
	if (assetBatch > 0 && --assetBatch == 0 && assetBatchDirty) {
		assetBatchDirty = false;
		assetsTouched();
	}
}

// The player of an asset: a video in a loop (paused until on air), or a still image decoded off the
// video thread. Muted, in no mixer: assets have no sound.
static OBSSourceAutoRelease createAssetSource(const QString &path, const QString &assetName, bool video)
{
	const QByteArray utf8 = path.toUtf8();
	const QByteArray name = QStringLiteral("asset %1").arg(assetName).toUtf8();
	OBSDataAutoRelease settings = obs_data_create();
	OBSSourceAutoRelease source;
	if (video) {
		obs_data_set_string(settings, "local_file", utf8.constData());
		obs_data_set_bool(settings, "looping", true);
		obs_data_set_bool(settings, "start_paused", true); // plays only while on air
		obs_data_set_bool(settings, "restart_on_activate", false);
		obs_data_set_bool(settings, "close_when_inactive", false);
		obs_data_set_bool(settings, "hw_decode", true);
		source = obs_source_create_private("ffmpeg_source", name.constData(), settings);
	} else {
		obs_data_set_string(settings, "file", utf8.constData());
		source = obs_source_create_private(StillImage::SourceId, name.constData(), settings);
	}
	return source;
}

Asset *Engine::addAsset(const QString &path, int folderId)
{
	const QString ext = QFileInfo(path).suffix().toLower();
	if (!isAssetFile(path))
		return nullptr;
	auto asset = std::make_unique<Asset>();
	asset->id = nextId++;
	asset->path = path;
	asset->name = QFileInfo(path).fileName();
	asset->folderId = findAssetFolder(folderId) ? folderId : 0;
	// Still images go through the off-thread decoder; GIFs are animated, so they go to the media
	// player like a video.
	asset->video = !AssetImageTypes.contains(ext) || ext == QLatin1String("gif");
	asset->source = createAssetSource(path, asset->name, asset->video);
	if (!asset->source)
		return nullptr;
	// No sound: the source is in no output channel and not in the mixer; muted to be sure.
	obs_source_set_muted(asset->source, true);
	obs_source_set_audio_mixers(asset->source, 0);
	obs_source_inc_showing(asset->source);
	Asset *raw = asset.get();
	assetList.push_back(std::move(asset));
	assetsTouched();
	return raw;
}

void Engine::removeAsset(Asset *asset)
{
	if (!asset)
		return;
	for (const auto &input : inputList)
		for (int layer = 1; layer <= Input::SlotCount; layer++)
			if (input->layers[size_t(layer - 1)].assetId == asset->id)
				setLayerInput(input.get(), layer, nullptr);
	obs_source_dec_showing(asset->source);
	for (auto it = assetList.begin(); it != assetList.end(); ++it) {
		if (it->get() == asset) {
			assetList.erase(it);
			break;
		}
	}
	assetsTouched();
}

bool Engine::reloadAsset(Asset *asset, const QString &path)
{
	if (!asset)
		return false;
	const QString file = path.isEmpty() ? asset->path : path;
	if (!isAssetFile(file) || !QFileInfo::exists(file))
		return false;
	const QString ext = QFileInfo(file).suffix().toLower();
	const bool video = !AssetImageTypes.contains(ext) || ext == QLatin1String("gif");
	// A name that was the old file's name follows the new file; a name the operator gave stays.
	QString name = asset->name;
	if (name == QFileInfo(asset->path).fileName())
		name = QFileInfo(file).fileName();
	OBSSourceAutoRelease fresh = createAssetSource(file, name, video);
	if (!fresh)
		return false;
	obs_source_set_muted(fresh, true);
	obs_source_set_audio_mixers(fresh, 0);
	obs_source_inc_showing(fresh);
	OBSSourceAutoRelease old = std::move(asset->source);
	asset->source = std::move(fresh);
	asset->path = file;
	asset->name = name;
	asset->video = video;
	// Every layer showing it now draws the new player (same proxy, same placement and settings).
	for (const auto &input : inputList)
		for (int layer = 1; layer <= Input::SlotCount; layer++)
			if (input->layers[size_t(layer - 1)].assetId == asset->id) {
				setLayerTarget(input.get(), layer, asset->source);
				applyLayerCaption(input.get(), layer);
			}
	if (isAssetOnAir(asset))
		playAsset(asset);
	obs_source_dec_showing(old); // released here; libobs closes it on its own threads
	blog(LOG_INFO, "[obsMix] asset '%s' %s: %s", asset->name.toUtf8().constData(),
	     path.isEmpty() ? "reloaded" : "now shows another file", QFileInfo(file).fileName().toUtf8().constData());
	assetsTouched();
	return true;
}

void Engine::removeAllAssets()
{
	beginAssetBatch();
	while (!assetList.empty())
		removeAsset(assetList.back().get());
	folderList.clear();
	assetBatchDirty = true;
	endAssetBatch();
}

void Engine::renameAsset(Asset *asset, const QString &name)
{
	const QString clean = name.trimmed();
	if (!asset || clean.isEmpty() || clean == asset->name)
		return;
	asset->name = clean;
	assetsTouched();
	emit inputsChanged(); // the layer lists show the new name
}

void Engine::moveAsset(Asset *asset, int folderId)
{
	if (!asset || (folderId && !findAssetFolder(folderId)) || asset->folderId == folderId)
		return;
	asset->folderId = folderId;
	assetsTouched();
}

Asset *Engine::findAsset(int id) const
{
	for (const auto &asset : assetList)
		if (asset->id == id)
			return asset.get();
	return nullptr;
}

AssetFolder *Engine::addAssetFolder(const QString &name, int parentId)
{
	auto folder = std::make_unique<AssetFolder>();
	folder->id = nextId++;
	folder->name = name.trimmed().isEmpty() ? QStringLiteral("Folder") : name.trimmed();
	folder->parentId = findAssetFolder(parentId) ? parentId : 0;
	AssetFolder *raw = folder.get();
	folderList.push_back(std::move(folder));
	assetsTouched();
	return raw;
}

void Engine::renameAssetFolder(AssetFolder *folder, const QString &name)
{
	const QString clean = name.trimmed();
	if (!folder || clean.isEmpty() || clean == folder->name)
		return;
	folder->name = clean;
	assetsTouched();
	emit inputsChanged(); // the layer lists show the folder in the asset names
}

bool Engine::moveAssetFolder(AssetFolder *folder, int parentId)
{
	if (!folder || (parentId && !findAssetFolder(parentId)))
		return false;
	for (int up = parentId; up; up = findAssetFolder(up) ? findAssetFolder(up)->parentId : 0)
		if (up == folder->id)
			return false; // into itself or one of its own subfolders
	if (folder->parentId != parentId) {
		folder->parentId = parentId;
		assetsTouched();
	}
	return true;
}

void Engine::removeAssetFolder(AssetFolder *folder)
{
	if (!folder)
		return;
	beginAssetBatch();
	for (AssetFolder *sub : assetSubfolders(folder->id))
		removeAssetFolder(sub);
	for (Asset *asset : assetsIn(folder->id))
		removeAsset(asset);
	for (auto it = folderList.begin(); it != folderList.end(); ++it) {
		if (it->get() == folder) {
			folderList.erase(it);
			break;
		}
	}
	assetBatchDirty = true;
	endAssetBatch();
}

AssetFolder *Engine::findAssetFolder(int id) const
{
	if (!id)
		return nullptr;
	for (const auto &folder : folderList)
		if (folder->id == id)
			return folder.get();
	return nullptr;
}

std::vector<AssetFolder *> Engine::assetSubfolders(int folderId) const
{
	std::vector<AssetFolder *> list;
	for (const auto &folder : folderList)
		if (folder->parentId == folderId)
			list.push_back(folder.get());
	std::stable_sort(list.begin(), list.end(),
			 [](const AssetFolder *a, const AssetFolder *b) { return byName(a->name, b->name); });
	return list;
}

std::vector<Asset *> Engine::assetsIn(int folderId) const
{
	std::vector<Asset *> list;
	for (const auto &asset : assetList)
		if (asset->folderId == folderId)
			list.push_back(asset.get());
	std::stable_sort(list.begin(), list.end(), [](const Asset *a, const Asset *b) { return byName(a->name, b->name); });
	return list;
}

std::vector<Asset *> Engine::assetsInOrder() const
{
	std::vector<Asset *> all;
	std::function<void(int)> walk = [&](int folderId) {
		for (AssetFolder *sub : assetSubfolders(folderId))
			walk(sub->id);
		for (Asset *asset : assetsIn(folderId))
			all.push_back(asset);
	};
	walk(0);
	return all;
}

QString Engine::assetLabel(const Asset *asset) const
{
	if (!asset)
		return {};
	QString label = asset->name;
	for (const AssetFolder *f = findAssetFolder(asset->folderId); f; f = findAssetFolder(f->parentId))
		label = f->name + QStringLiteral(" / ") + label;
	return label;
}

int Engine::assetNumber(const Asset *asset) const
{
	for (size_t i = 0; i < assetList.size(); i++)
		if (assetList[i].get() == asset)
			return int(i) + 1;
	return 0;
}

QStringList Engine::assetUsers(const Asset *asset) const
{
	QStringList names;
	for (const auto &input : inputList)
		for (const Layer &l : input->layers)
			if (asset && l.assetId == asset->id) {
				names << input->name;
				break;
			}
	return names;
}

bool Engine::isAssetOnAir(const Asset *asset) const
{
	// Through any depth of layers (an input used as a layer brings its layers along).
	if (showsAsset(programInput, asset))
		return true;
	for (Input *o : overlayInputs)
		if (showsAsset(o, asset))
			return true;
	return false;
}

void Engine::playAsset(Asset *asset)
{
	if (asset && asset->video && obs_source_media_get_state(asset->source) != OBS_MEDIA_STATE_PLAYING)
		obs_source_media_play_pause(asset->source, false);
}

void Engine::assetMaybeIdle(Asset *asset)
{
	if (!asset || !asset->video || isAssetOnAir(asset))
		return;
	// Paused on its first frame, so it starts from the beginning the next time it goes on air.
	obs_source_media_play_pause(asset->source, true);
	obs_source_media_set_time(asset->source, 0);
}

// "assetFolders": [{"name", "parent": n}] with parents before their subfolders (n = 1-based
// position in that list, 0 = top level); "assets": [{"path", "name" (if renamed), "folder": n}].
// The layers refer to an asset by its position in "assets".
void Engine::assetsToJson(QJsonObject &project) const
{
	std::map<int, int> folderNumber; // id -> 1-based position
	QJsonArray folders;
	std::function<void(int)> walk = [&](int parentId) {
		for (AssetFolder *f : assetSubfolders(parentId)) {
			QJsonObject o{{"name", f->name}};
			if (parentId)
				o["parent"] = folderNumber[parentId];
			folders.append(o);
			folderNumber[f->id] = int(folders.size());
			walk(f->id);
		}
	};
	walk(0);
	QJsonArray assets;
	for (const auto &asset : assetList) {
		QJsonObject o{{"path", asset->path}};
		if (asset->name != QFileInfo(asset->path).fileName())
			o["name"] = asset->name;
		if (asset->folderId)
			o["folder"] = folderNumber[asset->folderId];
		if (asset->deck)
			o["deck"] = true;
		assets.append(o);
	}
	if (!folders.isEmpty())
		project["assetFolders"] = folders;
	if (!assets.isEmpty())
		project["assets"] = assets;
}

void Engine::loadAssets(const QJsonObject &project, QStringList *missingFiles)
{
	beginAssetBatch();
	std::vector<int> folderIds; // by position in the file
	for (const QJsonValue &value : project["assetFolders"].toArray()) {
		const QJsonObject o = value.toObject();
		const int parent = o["parent"].toInt();
		const int parentId = parent >= 1 && parent <= int(folderIds.size()) ? folderIds[size_t(parent - 1)] : 0;
		folderIds.push_back(addAssetFolder(o["name"].toString(), parentId)->id);
	}
	// Missing files still become assets (they show nothing), so the layers keep their numbers.
	for (const QJsonValue &value : project["assets"].toArray()) {
		const QJsonObject o = value.toObject();
		const QString path = o["path"].toString();
		if (path.isEmpty())
			continue;
		if (missingFiles && !QFileInfo(path).isFile())
			*missingFiles << path;
		const int folder = o["folder"].toInt();
		Asset *asset = addAsset(path, folder >= 1 && folder <= int(folderIds.size()) ? folderIds[size_t(folder - 1)] : 0);
		if (asset && o.contains("name"))
			asset->name = o["name"].toString();
		if (asset)
			asset->deck = o["deck"].toBool();
	}
	endAssetBatch();
}
