#pragma once

#include <QColor>
#include <QHash>
#include <QImage>
#include <QMarginsF>
#include <QJsonObject>
#include <QPointF>
#include <QSet>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QStringList>
#include <QVector>

// Titles (docs/14): the model of a title, its file format (.obstitle, JSON) and rendering. Everything here is plain data + QPainter and runs on worker
// threads; the obs source that shows it is TitleSource.
namespace Title {

struct GradientStop {
	double position = 0.0;
	QColor color;
};

struct Brush {
	enum Kind { None, Solid, Linear, Radial, Bitmap } kind = None;
	QColor color;
	QPointF start{0.5, 0.0}, end{0.5, 1.0}; // gradient line, 0..1 of the element box
	QVector<GradientStop> stops;
	QString bitmap; // Bitmap brush: image (resource name or file)
};

struct Shadow {
	bool enabled = false;
	double blur = 0.0;
	QPointF offset;
	QColor color{0, 0, 0, 0xC0};
};

// One animation of an element: obsMix's own model (docs/14), kept on the element it moves.
//  in / out: fade, slide, zoom, grow, wipe, rotate (several at once combine: fade + slide...)
//  loop:     spin, scroll, blink, pulse (all the time the title is shown)
//  change:   played when the element's value changes (out with the old value, then in with the new)
struct Motion {
	QString effect;
	QString direction;     // left / right / up / down. slide: the side it comes from (in) or goes to
			       // (out); wipe / grow: the way it opens
	double delay = 0.0;    // seconds after the start of its phase
	double duration = 0.5; // seconds
	QString easing;        // empty / "linear", or sine, quad, cubic, quart, quint, expo, circ, back, bounce,
			       // elastic + In / Out / InOut ("cubicOut"); TitleAnim::ease
	double amount = 0.0;   // slide: distance in px (0 = from outside the picture); zoom: the scale it
			       // starts from (0..); rotate: degrees; pulse: how much it grows (0.05 = 5 %)
	double speed = 0.0;    // loop: times per second (spin: turns; scroll: box widths); 0 = default
	QString field;         // change only: explicit GT trigger (empty = this element / its children)
};

// A text that runs across its box (a ticker / crawl), clipped to the box, all the time the title
// is shown (TitleTicker.cpp). Continuous: the text again and again, `gap` pixels apart. Pass: the
// text comes in on one side, goes all the way out on the other, then comes in again.
struct Ticker {
	bool on = false;
	bool toRight = false;   // false: right to left (the usual crawl)
	double speed = 120.0;   // pixels per second
	bool continuous = true; // false: pass
	double gap = 120.0;     // continuous: pixels between the end of the text and its next start
};

struct Animations {
	QVector<Motion> in, out, loop, changeOut, changeIn;
	bool isEmpty() const
	{
		return in.isEmpty() && out.isEmpty() && loop.isEmpty() && changeOut.isEmpty() && changeIn.isEmpty();
	}
};

struct Element {
	enum Kind { Group, Rectangle, Ellipse, Triangle, RightTriangle, Text, Image, QRCode };
	Kind kind = Rectangle;
	QString name;
	QRectF rect; // in composition pixels, parents' offsets already applied
	double rotation = 0.0; // degrees, around the centre
	double skew = 0.0;     // degrees, horizontal
	double opacity = 1.0;
	bool visible = true;
	bool locked = false; // Title Designer: not moved or picked on the canvas
	Brush fill, stroke;
	double strokeWidth = 0.0;
	bool strokeOutside = true; // the border all outside the shape / letters (else centred on the edge); default (user, 2026-11-28)
	QSizeF radius;
	Shadow shadow;
	QRectF crop{0, 0, 1, 1}; // normalized GT crop edges
	QMarginsF feather;       // soft edge extent, in design pixels
	// Text / QRCode
	QString text;
	QString fontFamily = QStringLiteral("Arial");
	double fontSize = 40.0; // GT default when FontSize is absent (matches its thumbnails)
	int fontWeight = 400; // CSS-like 100..900
	bool italic = false;
	// The family's style by name ("Condensed Black", "Light Italic"): several styles can share a weight
	// (a variable font's widths). Empty: by weight and italic only; also the fallback where it is missing.
	QString fontStyle;
	Qt::Alignment align = Qt::AlignLeft | Qt::AlignTop;
	bool wrap = true;
	bool shrink = false; // AutoSize="Shrink": scale the text down to fit the box
	bool uppercase = false;
	double letterSpacing = 0.0; // pixels added after every letter (Photoshop's tracking)
	Ticker ticker; // a single line running across the box
	// Image
	QString source;
	bool stretch = false; // otherwise keep the aspect ratio inside the box
	bool cube = false;    // GT Geometry Type="Cube": the picture on every face of a box `depth` deep
	double depth = 0.0;
	// Group (GT Layer): children, clipped to rect
	QVector<Element> children;
	Animations animations;
};

struct Document {
	QSize size{1920, 1080};
	QVector<Element> elements;
	QHash<QString, QByteArray> resources; // embedded images by the name the elements use
	// Title Designer guides (title pixels): vertical lines at guidesX, horizontal at guidesY. Only for
	// designing: never drawn in the title.
	QVector<double> guidesX, guidesY;
	// Fonts the file asks for that this computer does not have ("Open Sans Bold"). Set when a
	// Photoshop file is opened; not saved.
	QStringList missingFonts;
};

// GT storyboards (.gtzip, and .obstitle version 1 which copied them), turned into the elements'
// own animations when read (TitleConvert.cpp). GT names: TransitionIn / TransitionOut /
// Continuous / DataChangeOut / DataChangeIn; Fade, Fly, ZoomFade, Zoom, Expand, Reveal,
// RotateContinuous, FillOffset, Blink, None.
struct GtAnimation {
	QString type, object, direction, interpolation;
	double delay = 0.0;
	double duration = 1.0; // GT's default
	double speed = 0.0;
};
struct GtStoryboard {
	QString type;
	QString dataName; // DataChangeIn/Out: the field whose change plays it ("LANCE.Text")
	QVector<GtAnimation> animations;
};
void applyGtStoryboards(Document *doc, const QVector<GtStoryboard> &boards);

// A field the operator can edit (names: "NOME.Text", "LOGO.Source").
struct Field {
	QString name;
	bool image = false;
	QString value; // the design's own value
	QJsonObject style; // base typography for a text field; empty for images / QR codes
};

// Per-input typography lives in values["ELEMENT.Style"] as JSON, preserving the original file.
QJsonObject textStyle(const Element &element);
Element styledText(const Element &element, const QHash<QString, QString> &values);

// Title files. Disk I/O: call these from a worker thread.
// obsMix's own format, ".obstitle" (TitleFile.cpp): JSON — either a plain text file (images are
// files next to it) or a zip holding title.json, thumbnail.png and images/.
// ".gtzip" (GT titles) is read only as a temporary bridge for existing titles; it goes away before
// the project is published (CLAUDE.md "Cuidados").
bool load(const QString &path, Document *doc, QString *error);
bool save(const Document &doc, const QString &path, QString *error); // always .obstitle (zip)
QImage thumbnail(const QString &path); // the stored thumbnail, else the title drawn; null if unreadable
QJsonObject toJson(const Document &doc);
bool fromJson(const QJsonObject &o, Document *doc, QString *error);

bool loadGtzip(const QString &path, Document *doc, QString *error); // Title.cpp
// Photoshop (.psd / .psb): layers as elements, text layers as editable text (TitlePsd.cpp).
bool loadPsd(const QString &path, Document *doc, QString *error);
bool isPsd(const QString &path);
QImage gtzipThumbnail(const QString &path);

QVector<Field> fields(const Document &doc);
// Draws the title with the given field values (missing fields keep the design's value).
QImage render(const Document &doc, const QHash<QString, QString> &values);

// The title in pieces, for animation (TitleAnim, TitleSource): each element (or group) named in
// `animated` is drawn alone; the elements between them are drawn together. In drawing order.
struct Sprite {
	QString object; // the animated element / group; empty for a run of still elements
	QImage image;   // premultiplied, at `origin` on the composition
	QPoint origin;
	QRectF box; // the element's own box (what Fly, Zoom, Expand move around)
	double depth = 0.0; // a cube's depth
	// A ticker (TitleTicker.cpp): `image` is one copy of the text (text + gap when continuous), a
	// strip `textWidth` wide drawn from x = 0; `origin.y` is its top. Drawn clipped to `box`.
	bool isTicker = false;
	Ticker ticker;
	double textWidth = 0.0, period = 0.0;
	int part = -1; // stable run within an unchanged document
};
// A ticker element alone as a strip (one copy of its text; with the gap when continuous).
Sprite tickerSprite(const Document &doc, const QHash<QString, QString> &values, const Element &e);
// Draws one element (and nothing else) into `area` of the composition.
QImage drawOne(const Document &doc, const QHash<QString, QString> &values, const Element &e, const QRect &area);
// Which parts of a ticker's strip show, and where, `clock` seconds after the title appeared.
struct TickerSegment {
	double from, to; // in the strip (pixels from its left)
	double x;        // where `from` lands on the composition
};
QVector<TickerSegment> tickerSegments(const Sprite &s, double clock);
QVector<Sprite> sprites(const Document &doc, const QHash<QString, QString> &values, const QSet<QString> &animated,
			const QVector<Sprite> *previous = nullptr, const QSet<QString> &dirty = {});
// One animated element alone with its fill moved by `fillShift` widths (FillOffset), at the
// position/size of its sprite.
QImage spriteImage(const Document &doc, const QHash<QString, QString> &values, const QString &object, double fillShift,
		   const QRect &area);

} // namespace Title
