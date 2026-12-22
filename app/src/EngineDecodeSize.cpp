// Engine: the size each video is shown at, given to its player so that a picture decoded on the GPU is made that
// small there before it is copied (OBS patch, media-playback: obsmix_set_max_size). A video shown in a quarter of the
// screen (Wipe Deck, layers) does not go up to the GPU again at 1920x1080 (docs/tricaster-newtek, "decodificar menor").
//
// Never below what is seen: the size is the largest place the video is drawn at among what can be on air (Program,
// Preview, the overlays, an output showing an input), counted with its own Position and every layer showing it.
#include "Engine.hpp"

#include <obs.h>
#include <graphics/matrix4.h>

#include <QDateTime>
#include <QHash>
#include <QSizeF>

#include <algorithm>
#include <cmath>

namespace {

// The drawn size of a scene item in its scene (canvas pixels), from its box transform.
QSizeF boxSize(obs_sceneitem_t *item)
{
	matrix4 m;
	obs_sceneitem_get_box_transform(item, &m);
	return QSizeF(std::hypot(m.x.x, m.x.y), std::hypot(m.y.x, m.y.y));
}

// A picture cropped to part of itself needs more of its pixels for the same drawn size.
QSizeF uncropped(QSizeF drawn, const Placement &p)
{
	if (!p.crop)
		return drawn;
	const double fx = std::max(0.05, p.cropX2 - p.cropX1), fy = std::max(0.05, p.cropY2 - p.cropY1);
	return QSizeF(drawn.width() / fx, drawn.height() / fy);
}

void grow(QHash<obs_source_t *, QSizeF> &need, obs_source_t *source, QSizeF size)
{
	QSizeF &s = need[source];
	s = QSizeF(std::max(s.width(), size.width()), std::max(s.height(), size.height()));
}

} // namespace

void Engine::updateDecodeSizes()
{
	if (!started)
		return;
	QHash<obs_source_t *, QSizeF> need; // media source -> the largest it is drawn at (canvas pixels)
	const double canvasW = width, canvasH = height;

	// An input shown at `scale` of the canvas: its own picture, and the inputs / assets its layers show.
	auto visit = [&](Input *in, double scale) {
		if (!in)
			return;
		if (in->item && in->source && (in->type == InputType::Video || in->type == InputType::List))
			grow(need, in->source, uncropped(boxSize(in->item), in->placement) * scale);
		for (int i = 1; i <= Input::LayerCount; i++) {
			const Layer &l = in->layers[size_t(i)];
			if (!l.enabled || !l.item || !obs_sceneitem_visible(l.item))
				continue;
			const QSizeF drawn = uncropped(boxSize(l.item), l.placement) * scale;
			if (Input *shown = l.inputId ? findInput(l.inputId) : nullptr) {
				if (shown->source && (shown->type == InputType::Video || shown->type == InputType::List)) {
					// the layer draws the other input's picture as its main item draws it, at the layer's size
					grow(need, shown->source, drawn);
				}
			} else if (Asset *asset = l.assetId ? findAsset(l.assetId) : nullptr) {
				if (asset->video && asset->source)
					grow(need, asset->source, drawn);
			}
		}
	};
	visit(programInput, 1.0);
	visit(previewInput, 1.0);
	for (Input *overlay : overlayInputs)
		visit(overlay, 1.0);
	for (const OutputSettings &o : netConfig.outputs)
		if (o.source == OutputSettings::Source::Input && o.inputNumber >= 1 && o.inputNumber <= int(inputList.size()))
			visit(inputList[size_t(o.inputNumber - 1)].get(), 1.0);

	// Every video player: the size to decode at (0x0 = its own), told only when it changes: the exact size it is shown
	// at, rounded up to 16 px. Growing is told at once; a smaller size only once it has held for 2 s (a zoom or a
	// layout change in progress does not rebuild the scaler on every step).
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	auto area = [](QSize s, double w, double h) { return s.isEmpty() ? w * h : double(s.width()) * s.height(); };
	auto tell = [&](obs_source_t *source) {
		const QSizeF n = need.value(source, QSizeF(-1, -1));
		QSize size(0, 0); // its own size
		// Not seen anywhere but its tile: its own size (what Input Settings shows, what a cut straight to it shows,
		// what the selftest reads back from a recording); a paused video costs nothing anyway.
		if (n.width() >= 0 && n.width() < canvasW * 0.9 && n.height() < canvasH * 0.9) {
			auto up16 = [](double v) { return std::max(16, int(std::ceil(v / 16.0)) * 16); };
			size = QSize(up16(n.width()), up16(n.height()));
		}
		auto it = decodeSizes.find(source);
		const bool known = it != decodeSizes.end();
		if (known && it.value() == size) {
			decodeShrinkSince.remove(source);
			return;
		}
		if (known && area(size, canvasW, canvasH) < area(it.value(), canvasW, canvasH)) {
			const qint64 since = decodeShrinkSince.value(source, 0);
			if (!since) {
				decodeShrinkSince.insert(source, now);
				return;
			}
			if (now - since < 2000)
				return;
		}
		decodeShrinkSince.remove(source);
		decodeSizes.insert(source, size);
		calldata_t cd = {};
		calldata_set_int(&cd, "width", size.width());
		calldata_set_int(&cd, "height", size.height());
		proc_handler_call(obs_source_get_proc_handler(source), "obsmix_set_max_size", &cd);
		calldata_free(&cd);
		blog(LOG_INFO, "[obsMix] '%s' decoded at %s (shown at most %.0fx%.0f)", obs_source_get_name(source),
		     size.isEmpty() ? "its own size" : QStringLiteral("%1x%2").arg(size.width()).arg(size.height()).toUtf8().constData(),
		     std::max(0.0, n.width()), std::max(0.0, n.height()));
	};
	QHash<obs_source_t *, QSize> before;
	before.swap(decodeSizes);
	for (const auto &in : inputList)
		if (in->source && (in->type == InputType::Video || in->type == InputType::List)) {
			if (before.contains(in->source))
				decodeSizes.insert(in->source, before.value(in->source));
			tell(in->source);
		}
	for (const auto &asset : assetList)
		if (asset->video && asset->source) {
			if (before.contains(asset->source))
				decodeSizes.insert(asset->source, before.value(asset->source));
			tell(asset->source);
		}
}
