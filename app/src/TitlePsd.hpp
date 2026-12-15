#pragma once

#include <QColor>
#include <QImage>
#include <QPoint>
#include <QVariant>

// Photoshop files (.psd / .psb) opened as titles (docs/14): our own reader, no outside library.
// TitlePsd.cpp reads the file into Title::Document; this header is what its two halves share.
namespace TitlePsd {

// Layer effects Photoshop keeps apart from the layer's pixels ("lfx2").
struct Effects {
	struct Shadow {
		bool on = false;
		QColor color{0, 0, 0};
		double opacity = 0.75; // 0..1
		QPointF offset;
		double size = 0.0;   // blur, pixels
		double spread = 0.0; // 0..1
	} shadow, glow;
	struct Stroke {
		bool on = false;
		QColor color{0, 0, 0};
		double opacity = 1.0;
		double size = 0.0;
		int position = 0; // 0 outside, 1 inside, 2 centre
	} stroke;
	struct Overlay {
		bool on = false;
		QColor color;
		double opacity = 1.0;
	} overlay;
	bool any() const { return shadow.on || glow.on || stroke.on || overlay.on; }
};

// Reads "lfx2" (the effects descriptor, already parsed). globalAngle: the file's light angle.
Effects effectsFrom(const QVariantMap &lfx2, double globalAngle);

// The layer's pixels (ARGB32, not premultiplied, at `origin`) with its effects drawn in, as
// Photoshop shows them: shadow and glow under, colour overlay on the pixels, stroke around.
// fillOpacity fades the pixels only (Photoshop's Fill), not the effects. `origin` moves out by the
// room the effects need.
QImage bake(const QImage &pixels, QPoint *origin, const Effects &fx, double fillOpacity);

// Photoshop's text engine data (a PostScript-like dictionary inside the text layer).
QVariant parseEngineData(const QByteArray &data);

} // namespace TitlePsd
