// Input Settings > Colour Adjust and Colour Key (docs/18), done with OBS's own filters on the
// input's source: "chroma_key_filter" or "luma_key_filter" first (it sees the camera's picture),
// then "color_filter". A filter exists only while its setting is not the default (no cost
// otherwise). A List also draws its image items through two still-image sources: they get the
// same filters, so the whole input looks the same whatever item is on screen.
#include "Engine.hpp"

#include "ChromaKey.hpp"

#include <QImage>
#include <QPointF>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

// OBS colours are 0xAABBGGRR.
int64_t obsColour(int r, int g, int b)
{
	return int64_t(uint32_t(std::clamp(r, 0, 255)) | uint32_t(std::clamp(g, 0, 255)) << 8 |
		       uint32_t(std::clamp(b, 0, 255)) << 16 | 0xFF000000u);
}

void putIf(QJsonObject &o, const char *key, double value, double fallback)
{
	if (std::abs(value - fallback) > 1e-9)
		o[QLatin1String(key)] = value;
}

} // namespace

QJsonObject ColourAdjust::toJson() const
{
	QJsonObject o;
	putIf(o, "brightness", brightness, 0);
	putIf(o, "contrast", contrast, 0);
	putIf(o, "gamma", gamma, 0);
	putIf(o, "saturation", saturation, 0);
	putIf(o, "hue", hue, 0);
	putIf(o, "red", red, 0);
	putIf(o, "green", green, 0);
	putIf(o, "blue", blue, 0);
	return o;
}

ColourAdjust ColourAdjust::fromJson(const QJsonObject &o)
{
	ColourAdjust a;
	a.brightness = std::clamp(o["brightness"].toDouble(), -1.0, 1.0);
	a.contrast = std::clamp(o["contrast"].toDouble(), -2.0, 2.0);
	a.gamma = std::clamp(o["gamma"].toDouble(), -1.0, 1.0);
	a.saturation = std::clamp(o["saturation"].toDouble(), -1.0, 5.0);
	a.hue = std::clamp(o["hue"].toDouble(), -180.0, 180.0);
	a.red = std::clamp(o["red"].toDouble(), -1.0, 1.0);
	a.green = std::clamp(o["green"].toDouble(), -1.0, 1.0);
	a.blue = std::clamp(o["blue"].toDouble(), -1.0, 1.0);
	return a;
}

QJsonObject ColourKey::toJson() const
{
	QJsonObject o;
	if (mode == Mode::Off)
		return o;
	o["mode"] = mode == Mode::Chroma ? QStringLiteral("chroma") : QStringLiteral("luma");
	if (mode == Mode::Chroma) {
		o["keyType"] = keyType;
		if (keyType == QLatin1String("custom"))
			o["colour"] = colour.name();
		if (!keyFilter)
			o["keyFilter"] = false;
		o["threshold"] = threshold;
		o["keyGap"] = keyGap;
		if (toleranceRed || toleranceGreen || toleranceBlue) {
			o["toleranceRed"] = toleranceRed;
			o["toleranceGreen"] = toleranceGreen;
			o["toleranceBlue"] = toleranceBlue;
		}
		if (antiAlias)
			o["antiAlias"] = antiAlias;
	} else {
		o["lumaMin"] = lumaMin;
		o["lumaMinSmooth"] = lumaMinSmooth;
		o["lumaMax"] = lumaMax;
		o["lumaMaxSmooth"] = lumaMaxSmooth;
	}
	return o;
}

ColourKey ColourKey::fromJson(const QJsonObject &o)
{
	ColourKey k;
	const QString mode = o["mode"].toString();
	k.mode = mode == QLatin1String("chroma") ? Mode::Chroma : mode == QLatin1String("luma") ? Mode::Luma : Mode::Off;
	const QString type = o["keyType"].toString(QStringLiteral("green"));
	k.keyType = QStringList{"green", "blue", "magenta", "custom"}.contains(type) ? type : QStringLiteral("green");
	const QColor c(o["colour"].toString());
	k.colour = c.isValid() ? c : QColor(0, 255, 0);
	// Projects from before this chroma key (tolerance / softness / spill...) start from preset 1:
	// the old numbers mean something else.
	k.keyFilter = o["keyFilter"].toBool(true);
	k.threshold = std::clamp(o["threshold"].toInt(ChromaKey::DefaultThreshold), 0, 100);
	k.keyGap = std::clamp(o["keyGap"].toInt(ChromaKey::DefaultKeyGap), 0, 64);
	k.toleranceRed = std::clamp(o["toleranceRed"].toInt(0), 0, 255);
	k.toleranceGreen = std::clamp(o["toleranceGreen"].toInt(0), 0, 255);
	k.toleranceBlue = std::clamp(o["toleranceBlue"].toInt(0), 0, 255);
	k.antiAlias = std::clamp(o["antiAlias"].toInt(0), 0, 3);
	k.lumaMin = std::clamp(o["lumaMin"].toDouble(0.0), 0.0, 1.0);
	k.lumaMinSmooth = std::clamp(o["lumaMinSmooth"].toDouble(0.0), 0.0, 1.0);
	k.lumaMax = std::clamp(o["lumaMax"].toDouble(1.0), 0.0, 1.0);
	k.lumaMaxSmooth = std::clamp(o["lumaMaxSmooth"].toDouble(0.0), 0.0, 1.0);
	return k;
}

void ColourKey::applyPreset(int preset)
{
	keyFilter = true;
	toleranceRed = toleranceGreen = toleranceBlue = 0;
	antiAlias = 0;
	if (preset == 3) {
		// The colour-difference key plus a hard cut round the key colour (its own channel wider).
		const QColor key = keyType == QLatin1String("custom") ? colour : presetColour(keyType);
		const bool blue = key.blue() > key.red() && key.blue() > key.green();
		toleranceRed = 64;
		toleranceGreen = blue ? 64 : 128;
		toleranceBlue = blue ? 128 : 64;
		keyGap = 16;
		threshold = 50;
	} else {
		keyGap = 64;
		threshold = preset == 2 ? 80 : 70;
		antiAlias = preset == 2 ? 1 : 0;
	}
}

QColor ColourKey::presetColour(const QString &keyType)
{
	if (keyType == QLatin1String("blue"))
		return QColor(0, 0, 255);
	if (keyType == QLatin1String("magenta"))
		return QColor(255, 0, 255);
	return QColor(0, 255, 0);
}

void Engine::setColourAdjust(Input *input, const ColourAdjust &adjust)
{
	if (!input)
		return;
	input->colourAdjust = adjust;
	applyColour(input);
	emit stateChanged(); // the project autosaves
}

void Engine::setColourKey(Input *input, const ColourKey &key)
{
	if (!input)
		return;
	input->colourKey = key;
	applyColour(input);
	emit stateChanged();
}

void Engine::applyColour(Input *input)
{
	const ColourKey &k = input->colourKey;
	const ColourAdjust &a = input->colourAdjust;

	// The current versions (the plain ids are OBS's obsolete first versions, with other ranges).
	const char *keyId = k.mode == ColourKey::Mode::Chroma ? ChromaKey::FilterId
			    : k.mode == ColourKey::Mode::Luma ? "luma_key_filter_v2"
							      : nullptr;
	OBSDataAutoRelease keySettings = obs_data_create();
	if (k.mode == ColourKey::Mode::Chroma) {
		// The colour as clicked: the key measures everything relative to the screen's own shade.
		const QColor key = k.keyType == QLatin1String("custom") ? k.colour : ColourKey::presetColour(k.keyType);
		obs_data_set_int(keySettings, "key_color", obsColour(key.red(), key.green(), key.blue()));
		obs_data_set_bool(keySettings, "filter", k.keyFilter);
		obs_data_set_int(keySettings, "threshold", k.threshold);
		obs_data_set_int(keySettings, "key_gap", k.keyGap);
		obs_data_set_int(keySettings, "tolerance_red", k.toleranceRed);
		obs_data_set_int(keySettings, "tolerance_green", k.toleranceGreen);
		obs_data_set_int(keySettings, "tolerance_blue", k.toleranceBlue);
		obs_data_set_int(keySettings, "anti_alias", k.antiAlias);
		obs_data_set_bool(keySettings, "view_matte", k.viewMatte);
	} else if (k.mode == ColourKey::Mode::Luma) {
		obs_data_set_double(keySettings, "luma_min", k.lumaMin);
		obs_data_set_double(keySettings, "luma_min_smooth", k.lumaMinSmooth);
		obs_data_set_double(keySettings, "luma_max", k.lumaMax);
		obs_data_set_double(keySettings, "luma_max_smooth", k.lumaMaxSmooth);
	}

	const char *adjustId = a.isDefault() ? nullptr : "color_filter_v2";
	OBSDataAutoRelease adjustSettings = obs_data_create();
	if (adjustId) {
		obs_data_set_double(adjustSettings, "brightness", a.brightness);
		obs_data_set_double(adjustSettings, "contrast", a.contrast);
		obs_data_set_double(adjustSettings, "gamma", a.gamma);
		obs_data_set_double(adjustSettings, "saturation", a.saturation);
		obs_data_set_double(adjustSettings, "hue_shift", a.hue);
		obs_data_set_double(adjustSettings, "opacity", 1.0);
		// White balance: a channel below 0 is multiplied down, above 0 lifted (added).
		auto mul = [](double v) { return int(std::lround(255.0 * (v < 0 ? 1.0 + v : 1.0))); };
		auto add = [](double v) { return int(std::lround(255.0 * (v > 0 ? v * 0.5 : 0.0))); };
		obs_data_set_int(adjustSettings, "color_multiply", obsColour(mul(a.red), mul(a.green), mul(a.blue)));
		obs_data_set_int(adjustSettings, "color_add", obsColour(add(a.red), add(a.green), add(a.blue)) & 0x00FFFFFF);
	}

	// Which filters each source must have, in order (the first added is applied first).
	obs_source_t *targets[3] = {input->source, input->listImage, input->listImageNext};
	for (size_t i = 0; i < 3; i++) {
		OBSSourceAutoRelease &key = input->keyFilters[i];
		OBSSourceAutoRelease &adjust = input->adjustFilters[i];
		const bool keyOk = key ? (keyId && std::strcmp(obs_source_get_id(key), keyId) == 0) : !keyId;
		const bool adjustOk = adjust ? adjustId != nullptr : !adjustId;
		if (!targets[i] || !keyOk || !adjustOk) {
			// The set of filters changes: take them off and put the right ones back, key first.
			for (OBSSourceAutoRelease *f : {&adjust, &key}) {
				if (*f) {
					if (obs_source_t *parent = obs_filter_get_parent(*f))
						obs_source_filter_remove(parent, *f);
					*f = nullptr;
				}
			}
			if (!targets[i])
				continue;
			const QByteArray name = input->name.toUtf8();
			if (keyId) {
				key = obs_source_create_private(keyId, (name + " key").constData(), keySettings);
				obs_source_filter_add(targets[i], key);
			}
			if (adjustId) {
				adjust = obs_source_create_private(adjustId, (name + " colour").constData(), adjustSettings);
				obs_source_filter_add(targets[i], adjust);
			}
			continue;
		}
		if (key)
			obs_source_update(key, keySettings);
		if (adjust)
			obs_source_update(adjust, adjustSettings);
	}
}

QImage Engine::pictureWithoutKey(Input *input)
{
	if (!input)
		return {};
	// The key is off just for this reading (otherwise the colour to pick is already gone). The
	// background layer is hidden too, so only the input's own picture is seen.
	const ColourKey saved = input->colourKey;
	input->colourKey.mode = ColourKey::Mode::Off;
	applyColour(input);
	obs_sceneitem_t *background = input->layers[size_t(Input::KeyBackground - 1)].item;
	const bool backgroundShown = background && obs_sceneitem_visible(background);
	if (backgroundShown)
		obs_sceneitem_set_visible(background, false);
	if (input->backItem)
		obs_sceneitem_set_visible(input->backItem, false);
	const QImage image = snapshot(input->sceneSource(), width, height);
	if (input->backItem)
		obs_sceneitem_set_visible(input->backItem, input->backColour.isValid());
	if (backgroundShown)
		obs_sceneitem_set_visible(background, true);
	input->colourKey = saved;
	applyColour(input);
	return image;
}

bool Engine::sampleColour(Input *input, const QPointF &at, QColor *colour)
{
	if (!input || !colour)
		return false;
	const QImage full = pictureWithoutKey(input);
	if (full.isNull())
		return false;
	const uint32_t w = 384, h = 216;
	const QImage image = full.scaled(int(w), int(h), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
	const int cx = std::clamp(int(at.x() * w), 0, int(w) - 1), cy = std::clamp(int(at.y() * h), 0, int(h) - 1);
	double r = 0, g = 0, b = 0;
	int n = 0;
	for (int y = std::max(0, cy - 2); y <= std::min(int(h) - 1, cy + 2); y++)
		for (int x = std::max(0, cx - 2); x <= std::min(int(w) - 1, cx + 2); x++) {
			const QColor p = image.pixelColor(x, y);
			if (p.alpha() < 128)
				continue;
			r += p.red();
			g += p.green();
			b += p.blue();
			n++;
		}
	if (!n)
		return false;
	*colour = QColor(int(std::lround(r / n)), int(std::lround(g / n)), int(std::lround(b / n)));
	return true;
}

void Engine::setKeyBackground(Input *input, Input *source, Asset *asset)
{
	if (asset)
		setLayerAsset(input, Input::KeyBackground, asset);
	else
		setLayerInput(input, Input::KeyBackground, source); // nullptr = none
}

QImage Engine::snapshot(obs_source_t *source, uint32_t w, uint32_t h) const
{
	QImage image;
	if (!source || !w || !h)
		return image;
	const uint32_t sw = obs_source_get_width(source), sh = obs_source_get_height(source);
	obs_enter_graphics();
	gs_texrender_t *texrender = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	gs_stagesurf_t *stage = gs_stagesurface_create(w, h, GS_RGBA);
	if (gs_texrender_begin(texrender, w, h)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		// The source at its own size, scaled into the snapshot.
		gs_ortho(0.0f, float(sw ? sw : w), 0.0f, float(sh ? sh : h), -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		obs_source_video_render(source);
		gs_blend_state_pop();
		gs_texrender_end(texrender);
		gs_stage_texture(stage, gs_texrender_get_texture(texrender));
		uint8_t *data = nullptr;
		uint32_t linesize = 0;
		if (gs_stagesurface_map(stage, &data, &linesize)) {
			image = QImage(data, int(w), int(h), int(linesize), QImage::Format_RGBA8888).copy();
			gs_stagesurface_unmap(stage);
		}
	}
	gs_stagesurface_destroy(stage);
	gs_texrender_destroy(texrender);
	obs_leave_graphics();
	return image;
}

bool Engine::autoWhiteBalance(Input *input, ColourAdjust *adjust)
{
	if (!input || !adjust)
		return false;
	// The picture without the white balance being changed (but after the key, so a keyed-out
	// green does not count): the colour filter is off for the reading.
	ColourAdjust saved = input->colourAdjust;
	ColourAdjust neutral = saved;
	neutral.red = neutral.green = neutral.blue = 0;
	input->colourAdjust = neutral;
	applyColour(input);
	obs_source_t *picture = Engine::listOnImage(input) ? input->listImage.Get() : input->source.Get();
	const QImage image = snapshot(picture, 160, 90);
	input->colourAdjust = saved;
	applyColour(input);
	if (image.isNull())
		return false;

	// Grey world: the average of the visible pixels, without the darkest and brightest ones.
	double sum[3] = {0, 0, 0};
	int count = 0;
	for (int y = 0; y < image.height(); y++)
		for (int x = 0; x < image.width(); x++) {
			const QColor c = image.pixelColor(x, y);
			if (c.alpha() < 128)
				continue;
			const int luma = (c.red() * 2 + c.green() * 5 + c.blue()) / 8;
			if (luma < 20 || luma > 245)
				continue;
			sum[0] += c.red();
			sum[1] += c.green();
			sum[2] += c.blue();
			count++;
		}
	if (count < 50)
		return false;
	// The colour filter multiplies / adds in linear light (its colours are given in sRGB), so the
	// gains are worked out there: a channel above the target is multiplied down, one below lifted.
	auto toLinear = [](double v) { return v <= 0.04045 ? v / 12.92 : std::pow((v + 0.055) / 1.055, 2.4); };
	auto toSrgb = [](double v) { return v <= 0.0031308 ? v * 12.92 : 1.055 * std::pow(v, 1.0 / 2.4) - 0.055; };
	double mean[3];
	for (int i = 0; i < 3; i++)
		mean[i] = toLinear(sum[i] / count / 255.0);
	const double target = (mean[0] + mean[1] + mean[2]) / 3.0;
	double values[3];
	for (int i = 0; i < 3; i++) {
		if (mean[i] > target)
			values[i] = toSrgb(target / mean[i]) - 1.0;    // multiply: (1 + v) in sRGB
		else
			values[i] = toSrgb(target - mean[i]) / 0.5;    // add: v * 0.5 in sRGB
		values[i] = std::clamp(values[i], -1.0, 1.0);
	}
	*adjust = saved;
	adjust->red = values[0];
	adjust->green = values[1];
	adjust->blue = values[2];
	return true;
}
