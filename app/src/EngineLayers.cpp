// Input Settings > Position and Layers (docs/16): where the main picture of an input sits (zoom,
// pan, rotation, crop, border) and up to 10 other inputs drawn on top of it, each with its own
// placement. Everything is scene items and proxies in the input's own scene, so it shows the
// same in the input's tile, Preview, Output and the overlays.
#include "Engine.hpp"

#include "CaptionSource.hpp"
#include "VideoProxy.hpp"

#include <QFileInfo>
#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace {

double clamp01(double v)
{
	return std::clamp(v, 0.0, 1.0);
}

} // namespace

// ---------------------------------------------------------------------------
// Placement as JSON (project, clone, Copy/Paste)

QJsonObject Placement::toJson() const
{
	const Placement d;
	QJsonObject o;
	auto put = [&o](const char *key, double value, double fallback) {
		if (value != fallback)
			o[QLatin1String(key)] = value;
	};
	put("zoom", zoom, d.zoom);
	put("zoomX", zoomX, d.zoomX);
	put("zoomY", zoomY, d.zoomY);
	put("panX", panX, d.panX);
	put("panY", panY, d.panY);
	put("rotate", rotate, d.rotate);
	if (flipH)
		o["flipH"] = true;
	if (flipV)
		o["flipV"] = true;
	put("perspectiveX", perspectiveX, d.perspectiveX);
	put("perspectiveY", perspectiveY, d.perspectiveY);
	if (crop)
		o["crop"] = QJsonArray{cropX1, cropY1, cropX2, cropY2};
	if (border) {
		QJsonObject b{{"colour", borderColour.name(QColor::HexArgb)}, {"thickness", thickness}, {"radius", radius}};
		if (borderOutside)
			b["outside"] = true;
		if (!(borderTop && borderBottom && borderLeft && borderRight)) {
			QString sides; // the sides that have it: T, B, L, R
			if (borderTop)
				sides += QLatin1Char('T');
			if (borderBottom)
				sides += QLatin1Char('B');
			if (borderLeft)
				sides += QLatin1Char('L');
			if (borderRight)
				sides += QLatin1Char('R');
			b["sides"] = sides;
		}
		o["border"] = b;
	}
	return o;
}

Placement Placement::fromJson(const QJsonObject &o)
{
	Placement p;
	p.zoom = o["zoom"].toDouble(1.0);
	p.zoomX = o["zoomX"].toDouble(1.0);
	p.zoomY = o["zoomY"].toDouble(1.0);
	p.panX = o["panX"].toDouble();
	p.panY = o["panY"].toDouble();
	p.rotate = o["rotate"].toDouble();
	p.flipH = o["flipH"].toBool();
	p.flipV = o["flipV"].toBool();
	p.perspectiveX = std::clamp(o["perspectiveX"].toDouble(), -1.0, 1.0);
	p.perspectiveY = std::clamp(o["perspectiveY"].toDouble(), -1.0, 1.0);
	const QJsonArray crop = o["crop"].toArray();
	if (crop.size() == 4) {
		p.crop = true;
		p.cropX1 = clamp01(crop[0].toDouble());
		p.cropY1 = clamp01(crop[1].toDouble());
		p.cropX2 = clamp01(crop[2].toDouble(1.0));
		p.cropY2 = clamp01(crop[3].toDouble(1.0));
	}
	const QJsonObject border = o["border"].toObject();
	if (!border.isEmpty()) {
		p.border = true;
		const QColor c(border["colour"].toString());
		p.borderColour = c.isValid() ? c : QColor(Qt::white);
		p.thickness = std::max(0.0, border["thickness"].toDouble());
		p.radius = std::max(0.0, border["radius"].toDouble());
		p.borderOutside = border["outside"].toBool();
		if (border.contains("sides")) {
			const QString sides = border["sides"].toString();
			p.borderTop = sides.contains(QLatin1Char('T'));
			p.borderBottom = sides.contains(QLatin1Char('B'));
			p.borderLeft = sides.contains(QLatin1Char('L'));
			p.borderRight = sides.contains(QLatin1Char('R'));
		}
	}
	return p;
}

// ---------------------------------------------------------------------------
// Engine

Placement Engine::placement(const Input *input, int layer) const
{
	if (!input || layer < 0 || layer > Input::SlotCount)
		return {};
	return layer == 0 ? input->placement : input->layers[size_t(layer - 1)].placement;
}

void Engine::setPlacement(Input *input, int layer, const Placement &placement)
{
	if (!input || layer < 0 || layer > Input::SlotCount)
		return;
	(layer == 0 ? input->placement : input->layers[size_t(layer - 1)].placement) = placement;
	applyPlacement(input, layer);
	emit stateChanged(); // the project autosaves
}

Input *Engine::layerInput(const Input *input, int layer) const
{
	if (!input || layer < 1 || layer > Input::SlotCount)
		return nullptr;
	const int id = input->layers[size_t(layer - 1)].inputId;
	return id ? findInput(id) : nullptr;
}

Asset *Engine::layerAsset(const Input *input, int layer) const
{
	if (!input || layer < 1 || layer > Input::SlotCount)
		return nullptr;
	const int id = input->layers[size_t(layer - 1)].assetId;
	return id ? findAsset(id) : nullptr;
}

QString Engine::layerSourceName(const Input *input, int layer) const
{
	if (const Input *source = layerInput(input, layer))
		return source->name;
	if (const Asset *asset = layerAsset(input, layer))
		return asset->name;
	return {};
}

bool Engine::showsInput(const Input *outer, const Input *target, bool all, int depth) const
{
	if (!outer || !target || depth > 16)
		return false;
	for (const Layer &l : outer->layers) {
		if (!l.inputId || (!all && !l.enabled))
			continue;
		if (l.inputId == target->id)
			return true;
		if (showsInput(findInput(l.inputId), target, all, depth + 1))
			return true;
	}
	return false;
}

bool Engine::showsAsset(const Input *outer, const Asset *asset, int depth) const
{
	if (!outer || !asset || depth > 16)
		return false;
	for (const Layer &l : outer->layers) {
		if (!l.enabled)
			continue;
		if (l.assetId == asset->id || showsAsset(l.inputId ? findInput(l.inputId) : nullptr, asset, depth + 1))
			return true;
	}
	return false;
}

bool Engine::setLayerInput(Input *input, int layer, Input *source)
{
	// The layer shows the other input as it is composed (its picture, layers and key background),
	// so an input can never be shown inside itself, at any depth.
	if (!input || layer < 1 || layer > Input::SlotCount || source == input || showsInput(source, input, true))
		return false;
	Layer &l = input->layers[size_t(layer - 1)];
	Asset *oldAsset = layerAsset(input, layer);
	l.assetId = 0;
	if (!source) {
		l.inputId = 0;
		if (l.item)
			obs_sceneitem_remove(l.item);
		l.item = nullptr;
		l.proxy = nullptr;
		applyLayerCaption(input, layer);
		assetMaybeIdle(oldAsset);
		emit stateChanged();
		return true;
	}
	l.inputId = source->id;
	setLayerTarget(input, layer, source->sceneSource());
	applyLayerCaption(input, layer);
	assetMaybeIdle(oldAsset);
	if (l.enabled && isOnAir(input))
		autoPlay(source);
	emit stateChanged();
	return true;
}

bool Engine::setLayerAsset(Input *input, int layer, Asset *asset)
{
	if (!asset)
		return setLayerInput(input, layer, nullptr);
	if (!input || layer < 1 || layer > Input::SlotCount)
		return false;
	Layer &l = input->layers[size_t(layer - 1)];
	Asset *oldAsset = layerAsset(input, layer);
	Input *oldInput = layerInput(input, layer);
	l.inputId = 0;
	l.assetId = asset->id;
	setLayerTarget(input, layer, asset->source);
	applyLayerCaption(input, layer);
	if (oldAsset != asset)
		assetMaybeIdle(oldAsset);
	autoPauseIfIdle(oldInput);
	if (l.enabled && isOnAir(input))
		playAsset(asset);
	emit stateChanged();
	return true;
}

void Engine::setLayerTarget(Input *input, int layer, obs_source_t *target)
{
	Layer &l = input->layers[size_t(layer - 1)];
	if (l.proxy) {
		VideoProxy::setTarget(l.proxy, target);
	} else {
		const QByteArray name = QStringLiteral("%1 layer %2").arg(input->name).arg(Input::layerNumber(layer)).toUtf8();
		l.proxy = VideoProxy::create(target, name.constData());
	}
	if (!l.item && l.proxy) {
		l.item = obs_scene_add(input->scene, l.proxy);
		if (l.item && layer == Input::KeyBackground) {
			// The key background goes under everything, the main picture included; only the input's
			// background colour is lower.
			obs_sceneitem_set_order_position(l.item, input->backItem ? 1 : 0);
		} else if (l.item) {
			// Above the background colour, the key background, the main picture and the lower layers, below the higher ones.
			int below = input->layers[size_t(Input::KeyBackground - 1)].item ? 2 : 1;
			if (input->backItem)
				below++;
			for (int i = 0; i < layer - 1; i++)
				if (input->layers[size_t(i)].item)
					below++;
			obs_sceneitem_set_order_position(l.item, below);
		}
	}
	if (l.item)
		obs_sceneitem_set_visible(l.item, l.enabled);
	applyPlacement(input, layer);
}

void Engine::setLayerEnabled(Input *input, int layer, bool enabled)
{
	if (!input || layer < 1 || layer > Input::SlotCount)
		return;
	Layer &l = input->layers[size_t(layer - 1)];
	l.enabled = enabled;
	if (l.item)
		obs_sceneitem_set_visible(l.item, enabled);
	applyLayerCaption(input, layer);
	if (Input *source = layerInput(input, layer)) {
		if (enabled && isOnAir(input))
			autoPlay(source);
		else if (!enabled)
			autoPauseIfIdle(source);
	}
	if (Asset *asset = layerAsset(input, layer)) {
		if (enabled && isOnAir(input))
			playAsset(asset);
		else if (!enabled)
			assetMaybeIdle(asset);
	}
	emit stateChanged();
}

void Engine::applyPlacement(Input *input, int layer)
{
	if (!input || layer < 0 || layer > Input::SlotCount)
		return;
	const Placement &p = layer == 0 ? input->placement : input->layers[size_t(layer - 1)].placement;
	obs_sceneitem_t *item = layer == 0 ? input->item : input->layers[size_t(layer - 1)].item;
	obs_source_t *proxy = layer == 0 ? input->proxy : input->layers[size_t(layer - 1)].proxy.Get();
	if (!item || !proxy)
		return;

	// The picture keeps its aspect inside a box the size of the output times the zoom; Zoom X / Y
	// stretch the picture itself (in the proxy), so the box and the picture stretch together.
	const double W = width, H = height;
	const double zx = std::max(0.0, p.zoom * p.zoomX), zy = std::max(0.0, p.zoom * p.zoomY);
	VideoProxy::Frame f;
	f.stretchX = float(std::max(0.0, p.zoomX));
	f.stretchY = float(std::max(0.0, p.zoomY));
	f.boxWidth = float(W * zx);
	f.boxHeight = float(H * zy);
	if (p.crop) {
		f.cropLeft = float(clamp01(std::min(p.cropX1, p.cropX2)));
		f.cropRight = float(clamp01(std::max(p.cropX1, p.cropX2)));
		f.cropTop = float(clamp01(std::min(p.cropY1, p.cropY2)));
		f.cropBottom = float(clamp01(std::max(p.cropY1, p.cropY2)));
	}
	if (p.border) {
		f.thickness = float(std::max(0.0, p.thickness));
		f.radius = float(std::max(0.0, p.radius));
		const QColor c = p.borderColour;
		f.borderRgba[0] = float(c.redF());
		f.borderRgba[1] = float(c.greenF());
		f.borderRgba[2] = float(c.blueF());
		f.borderRgba[3] = float(c.alphaF());
		f.sides[0] = p.borderLeft ? 1.0f : 0.0f;
		f.sides[1] = p.borderTop ? 1.0f : 0.0f;
		f.sides[2] = p.borderRight ? 1.0f : 0.0f;
		f.sides[3] = p.borderBottom ? 1.0f : 0.0f;
		f.outside = p.borderOutside;
	}
	// The slider's -1..1 is kept short of a side shrinking to nothing.
	f.perspectiveX = float(std::clamp(p.perspectiveX, -1.0, 1.0) * 0.9);
	f.perspectiveY = float(std::clamp(p.perspectiveY, -1.0, 1.0) * 0.9);
	VideoProxy::setFrame(proxy, f);

	// An outside border makes the proxy bigger on its sides (VideoProxy::Frame): the box grows by the
	// same, so the picture keeps its size, and the centre moves so the picture stays in place.
	double grow[4] = {0, 0, 0, 0}; // left, top, right, bottom
	if (p.border && p.borderOutside && p.thickness > 0)
		for (int i = 0; i < 4; i++)
			grow[i] = f.sides[i] * std::max(0.0, p.thickness);
	vec2 bounds;
	vec2_set(&bounds, float(std::max(1.0, W * zx + grow[0] + grow[2])), float(std::max(1.0, H * zy + grow[1] + grow[3])));
	const double dx = (grow[2] - grow[0]) / 2, dy = (grow[3] - grow[1]) / 2;
	const double a = p.rotate * M_PI / 180.0;
	vec2 pos;
	vec2_set(&pos, float(W / 2 + p.panX * W / 2 + dx * std::cos(a) - dy * std::sin(a)),
		 float(H / 2 - p.panY * H / 2 + dx * std::sin(a) + dy * std::cos(a)));
	obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds(item, &bounds);
	obs_sceneitem_set_pos(item, &pos);
	obs_sceneitem_set_rot(item, float(p.rotate));
	// Flips: a negative scale; libobs keeps the picture in its box (the size comes from the bounds).
	vec2 scale;
	vec2_set(&scale, p.flipH ? -1.0f : 1.0f, p.flipV ? -1.0f : 1.0f);
	obs_sceneitem_set_scale(item, &scale);
	if (layer > 0)
		applyLayerCaption(input, layer);
}

void Engine::applyAllPlacements()
{
	for (const auto &input : inputList) {
		applyBackSize(input.get());
		for (int layer = 0; layer <= Input::SlotCount; layer++)
			applyPlacement(input.get(), layer);
	}
}

void Engine::clearLayersShowing(const Input *removed)
{
	for (const auto &input : inputList)
		for (int layer = 1; layer <= Input::SlotCount; layer++)
			if (input->layers[size_t(layer - 1)].inputId == removed->id)
				setLayerInput(input.get(), layer, nullptr);
}

bool Engine::isLayerOnAir(const Input *input) const
{
	if (showsInput(programInput, input))
		return true;
	for (Input *o : overlayInputs)
		if (showsInput(o, input))
			return true;
	return false;
}

void Engine::layersGoingOnAir(Input *input)
{
	if (!input)
		return;
	layersGoingOnAir(input, 0);
}

void Engine::layersGoingOnAir(Input *input, int depth)
{
	if (!input || depth > 16)
		return;
	// The layers' own layers too (an input used as a layer is shown with its layers).
	for (int layer = 1; layer <= Input::SlotCount; layer++) {
		if (!input->layers[size_t(layer - 1)].enabled)
			continue;
		if (Input *source = layerInput(input, layer)) {
			autoPlay(source);
			layersGoingOnAir(source, depth + 1);
		}
		playAsset(layerAsset(input, layer));
	}
}

void Engine::layersMaybeIdle(Input *input)
{
	if (!input)
		return;
	layersMaybeIdle(input, 0);
}

void Engine::layersMaybeIdle(Input *input, int depth)
{
	if (!input || depth > 16)
		return;
	for (int layer = 1; layer <= Input::SlotCount; layer++) {
		if (Input *source = layerInput(input, layer)) {
			autoPauseIfIdle(source);
			layersMaybeIdle(source, depth + 1);
		}
		assetMaybeIdle(layerAsset(input, layer));
	}
}

QJsonArray Engine::layersJson(const Input *input) const
{
	QJsonArray list;
	for (int layer = 1; layer <= Input::SlotCount; layer++) {
		const Layer &l = input->layers[size_t(layer - 1)];
		const Input *source = layerInput(input, layer);
		const Asset *asset = layerAsset(input, layer);
		if (!source && !asset && l.placement.isDefault() && l.enabled && !l.caption)
			continue;
		QJsonObject o;
		o["layer"] = layer;
		o["input"] = source ? numberOf(source) : 0;
		if (asset)
			o["asset"] = assetNumber(asset); // assets by position in the project's "assets"
		if (!l.enabled)
			o["enabled"] = false;
		const QJsonObject position = l.placement.toJson();
		if (!position.isEmpty())
			o["position"] = position;
		if (l.caption)
			o["caption"] = true;
		list.append(o);
	}
	return list;
}

void Engine::applyLayersJson(Input *input, const QJsonArray &layers, const std::function<Input *(int)> &byNumber)
{
	for (const QJsonValue &value : layers) {
		const QJsonObject o = value.toObject();
		const int layer = o["layer"].toInt();
		if (layer < 1 || layer > Input::SlotCount)
			continue;
		Layer &l = input->layers[size_t(layer - 1)];
		l.enabled = o["enabled"].toBool(true);
		l.placement = Placement::fromJson(o["position"].toObject());
		const int assetNo = o["asset"].toInt() + (o["asset"].toInt() > 0 ? layerAssetBase : 0);
		if (assetNo >= 1 && assetNo <= int(assetList.size()))
			setLayerAsset(input, layer, assetList[size_t(assetNo - 1)].get());
		else if (Input *source = byNumber(o["input"].toInt()))
			setLayerInput(input, layer, source);
		setLayerCaption(input, layer, o["caption"].toBool());
	}
}

// Background: a colour source as big as the output, at the very bottom of the input's scene. Kept (hidden)
// once made, so the layers' order never changes on air.
void Engine::setBackColour(Input *input, const QColor &colour)
{
	if (!input || !input->scene || input->backColour == colour)
		return;
	input->backColour = colour;
	if (colour.isValid()) {
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_int(s, "color", 0xFF000000u | (uint32_t(colour.blue()) << 16) | (uint32_t(colour.green()) << 8) |
						     uint32_t(colour.red())); // ABGR
		if (input->backSource) {
			obs_source_update(input->backSource, s);
		} else {
			const QByteArray name = QStringLiteral("%1 background").arg(input->name).toUtf8();
			input->backSource = obs_source_create_private("color_source", name.constData(), s);
			if (input->backSource)
				input->backItem = obs_scene_add(input->scene, input->backSource);
			if (input->backItem)
				obs_sceneitem_set_order(input->backItem, OBS_ORDER_MOVE_BOTTOM);
			applyBackSize(input);
		}
	}
	if (input->backItem)
		obs_sceneitem_set_visible(input->backItem, colour.isValid());
	emit stateChanged(); // the project autosaves
}

void Engine::applyBackSize(Input *input)
{
	if (!input->backItem)
		return;
	vec2 size;
	vec2_set(&size, float(width), float(height));
	obs_sceneitem_set_bounds_type(input->backItem, OBS_BOUNDS_STRETCH);
	obs_sceneitem_set_bounds(input->backItem, &size);
}

// Show Caption: a caption source (as big as the output, the box drawn at the bottom) on top of the
// input's scene. Made the first time it is shown, hidden (not removed) when turned off. Layers added
// later go below it (they are placed counting from the bottom).
void Engine::setCaption(Input *input, bool on)
{
	if (!input || !input->scene || input->caption == on)
		return;
	input->caption = on;
	if (on && !input->captionSource) {
		input->captionShown = captionText(input);
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_string(s, "text", input->captionShown.toUtf8().constData());
		const QByteArray name = QStringLiteral("%1 caption").arg(input->name).toUtf8();
		input->captionSource = obs_source_create_private(CaptionSource::SourceId, name.constData(), s);
		if (input->captionSource)
			input->captionItem = obs_scene_add(input->scene, input->captionSource);
	}
	if (input->captionItem) {
		obs_sceneitem_set_order(input->captionItem, OBS_ORDER_MOVE_TOP);
		obs_sceneitem_set_visible(input->captionItem, on);
	}
	emit stateChanged();
}

// The caption's text: the input's name; a List shows its current video and a Video still named
// after its file the file's name, both without the extension.
QString Engine::captionText(const Input *input) const
{
	if (input->type == InputType::List) {
		if (input->listIndex >= 0 && input->listIndex < int(input->list.size()) && input->list[size_t(input->listIndex)].enabled)
			return QFileInfo(input->list[size_t(input->listIndex)].path).completeBaseName();
		return input->name;
	}
	if (input->type == InputType::Video) {
		OBSDataAutoRelease s = obs_source_get_settings(input->source);
		const QFileInfo file(QString::fromUtf8(obs_data_get_string(s, "local_file")));
		if (!file.fileName().isEmpty() && input->name == file.fileName())
			return file.completeBaseName();
	}
	return input->name;
}

void Engine::updateCaption(Input *input)
{
	if (!input)
		return;
	// The layers showing it (in any input) follow too.
	for (const auto &owner : inputList)
		for (int layer = 1; layer <= Input::SlotCount; layer++) {
			const Layer &l = owner->layers[size_t(layer - 1)];
			if (l.captionSource && l.inputId == input->id)
				applyLayerCaption(owner.get(), layer);
		}
	if (!input->captionSource)
		return;
	const QString text = captionText(input);
	if (text == input->captionShown)
		return;
	input->captionShown = text;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "text", text.toUtf8().constData());
	obs_source_update(input->captionSource, s);
}

// Show Caption on one layer: the caption of the input (or asset) it shows, at the bottom of the
// layer's picture, only there - not on the input itself. In the owner's scene on top (layers added
// later go below it), made the first time, then shown / hidden.
void Engine::setLayerCaption(Input *input, int layer, bool on)
{
	if (!input || !input->scene || layer < 1 || layer > Input::SlotCount)
		return;
	Layer &l = input->layers[size_t(layer - 1)];
	if (l.caption == on)
		return;
	l.caption = on;
	if (on && !l.captionSource) {
		const QByteArray name = QStringLiteral("%1 layer %2 caption").arg(input->name).arg(Input::layerNumber(layer)).toUtf8();
		l.captionSource = obs_source_create_private(CaptionSource::SourceId, name.constData(), nullptr);
		if (l.captionSource)
			l.captionItem = obs_scene_add(input->scene, l.captionSource);
		if (l.captionItem)
			obs_sceneitem_set_order(l.captionItem, OBS_ORDER_MOVE_TOP);
	}
	applyLayerCaption(input, layer);
	emit stateChanged();
}

void Engine::applyLayerCaption(Input *input, int layer)
{
	Layer &l = input->layers[size_t(layer - 1)];
	if (!l.captionSource)
		return;
	const Input *shown = layerInput(input, layer);
	const Asset *asset = layerAsset(input, layer);
	const QString text = shown ? captionText(shown) : asset ? QFileInfo(asset->name).completeBaseName() : QString();
	if (text != l.captionShown) {
		l.captionShown = text;
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_string(s, "text", text.toUtf8().constData());
		obs_source_update(l.captionSource, s);
	}
	// The layer's box (as applyPlacement makes it): the caption goes under the picture in it.
	const Placement &p = l.placement;
	const double zx = std::max(0.0, p.zoom * p.zoomX), zy = std::max(0.0, p.zoom * p.zoomY);
	CaptionSource::setAnchor(l.captionSource, width / 2.0 + p.panX * width / 2.0, height / 2.0 - p.panY * height / 2.0,
				 width * zx, height * zy, l.proxy.Get());
	if (l.captionItem)
		obs_sceneitem_set_visible(l.captionItem, l.caption && l.enabled && l.item && !text.isEmpty());
}
