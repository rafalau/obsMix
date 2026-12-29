// obsMix title files (.obstitle, docs/14): the Title::Document as JSON, readable and versioned.
//
// {
//   "format": "obsmix-title", "version": 1, "width": 1920, "height": 1080,
//   "elements": [ { "type": "rectangle", "name": "Bar", "x": 0, "y": 0, "w": 100, "h": 50,
//                   "fill": {"color": "#ff121d40"} | {"linear": [[0, "#ff..."], [1, "#ff..."]], "from": [0,0.5], "to": [1,0.5]},
//                   "radius": 10, "stroke": {...}, "strokeWidth": 2, "strokeOutside": false (default true), "opacity": 1, "rotation": 0, "skew": 0,
//                   "shadow": {"blur": 5, "offset": [3,3], "color": "#c0000000"} },
//                 { "type": "text", "name": "Name", "text": "NAME", "font": "Roboto", "size": 50, "weight": 700,
//                   "italic": false, "align": "left|center|right", "valign": "top|center|bottom",
//                   "wrap": false, "shrink": true, "uppercase": false, "fill": {...},
//                   "ticker": {"direction": "left", "speed": 120, "mode": "continuous", "gap": 120} },
//                 { "type": "image", "name": "Logo", "source": "logo.png", "stretch": false,
//                   "cube": false, "depth": 0 },   (cube: the picture on each face of a turning box)
//                 { "type": "qrcode", "name": "Code", "text": "https://..." },
//                 { "type": "group", "name": "Layer", "x":..., "children": [ ... ] } ]
// }
// Any element can have "animations" (version 2; Title::Motion):
//   "animations": { "in":   [ {"effect": "slide", "direction": "left", "delay": 0, "duration": 0.5, "easing": "cubicOut"},
//                             {"effect": "fade", "duration": 0.3} ],
//                   "out":  [ {"effect": "wipe", "direction": "right", "duration": 0.4} ],
//                   "loop": [ {"effect": "spin", "speed": 0.2} ],
//                   "changeOut": [ {"effect": "fade", "duration": 0.2} ], "changeIn": [ ... ] }
//   in / out: fade, slide, zoom, grow, wipe, rotate; loop: spin, scroll, blink, pulse; change: played
//   when the element's value (or a value inside a group) changes. TitleAnim.cpp.
// Version 1 had GT's storyboards ("storyboards": [ {"type": "TransitionIn", "animations": [ {"type":
// "Fly", "object": "Bar", ...} ] } ]): read and turned into the elements' animations.
// Element positions are absolute (composition pixels). Image sources are paths relative to the
// title file (plain JSON) or entries under images/ (zip).
#include "Title.hpp"

#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QtCore/private/qzipreader_p.h>
#include <QtCore/private/qzipwriter_p.h>

#include <algorithm>
#include <utility>

namespace Title {
namespace {

const char *Format = "obsmix-title";
constexpr int Version = 2;

QString colorText(const QColor &c)
{
	return c.name(QColor::HexArgb);
}

QJsonObject brushJson(const Brush &b)
{
	switch (b.kind) {
	case Brush::None:
		return {};
	case Brush::Solid:
		return {{"color", colorText(b.color)}};
	case Brush::Linear:
	case Brush::Radial: {
		QJsonArray stops;
		for (const GradientStop &s : b.stops)
			stops.append(QJsonArray{s.position, colorText(s.color)});
		QJsonObject o{{b.kind == Brush::Linear ? "linear" : "radial", stops}};
		if (b.kind == Brush::Linear) {
			o["from"] = QJsonArray{b.start.x(), b.start.y()};
			o["to"] = QJsonArray{b.end.x(), b.end.y()};
		}
		return o;
	}
	case Brush::Bitmap:
		return {{"image", b.bitmap}};
	}
	return {};
}

Brush brushFrom(const QJsonValue &v)
{
	Brush b;
	const QJsonObject o = v.toObject();
	if (o.contains("color")) {
		b.kind = Brush::Solid;
		b.color = QColor::fromString(o["color"].toString());
	} else if (o.contains("linear") || o.contains("radial")) {
		b.kind = o.contains("linear") ? Brush::Linear : Brush::Radial;
		for (const QJsonValue &s : o[b.kind == Brush::Linear ? "linear" : "radial"].toArray()) {
			const QJsonArray a = s.toArray();
			b.stops.push_back({a.at(0).toDouble(), QColor::fromString(a.at(1).toString())});
		}
		const QJsonArray from = o["from"].toArray(), to = o["to"].toArray();
		if (from.size() == 2)
			b.start = QPointF(from[0].toDouble(), from[1].toDouble());
		if (to.size() == 2)
			b.end = QPointF(to[0].toDouble(), to[1].toDouble());
	} else if (o.contains("image")) {
		b.kind = Brush::Bitmap;
		b.bitmap = o["image"].toString();
	}
	return b;
}

const char *kindName(Element::Kind k)
{
	switch (k) {
	case Element::Group:
		return "group";
	case Element::Rectangle:
		return "rectangle";
	case Element::Ellipse:
		return "ellipse";
	case Element::Triangle:
		return "triangle";
	case Element::RightTriangle:
		return "righttriangle";
	case Element::Text:
		return "text";
	case Element::Image:
		return "image";
	case Element::QRCode:
		return "qrcode";
	}
	return "rectangle";
}

QJsonArray motionsJson(const QVector<Motion> &list);

QJsonObject elementJson(const Element &e)
{
	QJsonObject o{{"type", kindName(e.kind)}, {"name", e.name}, {"x", e.rect.x()}, {"y", e.rect.y()},
		      {"w", e.rect.width()}, {"h", e.rect.height()}};
	if (e.rotation != 0.0)
		o["rotation"] = e.rotation;
	if (e.skew != 0.0)
		o["skew"] = e.skew;
	if (e.opacity != 1.0)
		o["opacity"] = e.opacity;
	if (!e.visible)
		o["visible"] = false;
	if (e.locked)
		o["locked"] = true;
	if (e.fill.kind != Brush::None)
		o["fill"] = brushJson(e.fill);
	if (e.strokeWidth > 0 && e.stroke.kind != Brush::None) {
		o["stroke"] = brushJson(e.stroke);
		o["strokeWidth"] = e.strokeWidth;
		if (!e.strokeOutside)
			o["strokeOutside"] = false; // outside is the default
	}
	if (e.radius.width() > 0 || e.radius.height() > 0)
		o["radius"] = e.radius.width() == e.radius.height() ? QJsonValue(e.radius.width())
								     : QJsonValue(QJsonArray{e.radius.width(), e.radius.height()});
	if (e.crop != QRectF(0, 0, 1, 1) || !e.feather.isNull()) {
		o["crop"] = QJsonArray{e.crop.left(), e.crop.top(), e.crop.right(), e.crop.bottom()};
		o["feather"] = QJsonArray{e.feather.left(), e.feather.top(), e.feather.right(), e.feather.bottom()};
	}
	if (e.shadow.enabled)
		o["shadow"] = QJsonObject{{"blur", e.shadow.blur},
					  {"offset", QJsonArray{e.shadow.offset.x(), e.shadow.offset.y()}},
					  {"color", colorText(e.shadow.color)}};
	switch (e.kind) {
	case Element::Text:
		o["text"] = e.text;
		o["font"] = e.fontFamily;
		o["size"] = e.fontSize;
		o["weight"] = e.fontWeight;
		if (e.italic)
			o["italic"] = true;
		if (!e.fontStyle.isEmpty())
			o["style"] = e.fontStyle;
		o["align"] = (e.align & Qt::AlignHCenter) ? "center" : (e.align & Qt::AlignRight) ? "right" : "left";
		o["valign"] = (e.align & Qt::AlignVCenter) ? "center" : (e.align & Qt::AlignBottom) ? "bottom" : "top";
		o["wrap"] = e.wrap;
		o["shrink"] = e.shrink;
		if (e.uppercase)
			o["uppercase"] = true;
		if (e.letterSpacing != 0.0)
			o["letterSpacing"] = e.letterSpacing;
		if (e.ticker.on)
			o["ticker"] = QJsonObject{{"direction", e.ticker.toRight ? "right" : "left"},
						  {"speed", e.ticker.speed},
						  {"mode", e.ticker.continuous ? "continuous" : "pass"},
						  {"gap", e.ticker.gap}};
		break;
	case Element::QRCode:
		o["text"] = e.text;
		break;
	case Element::Image:
		o["source"] = e.source;
		if (e.stretch)
			o["stretch"] = true;
		if (e.cube) {
			o["cube"] = true;
			o["depth"] = e.depth;
		}
		break;
	case Element::Group: {
		QJsonArray children;
		for (const Element &c : e.children)
			children.append(elementJson(c));
		o["children"] = children;
		break;
	}
	default:
		break;
	}
	if (!e.animations.isEmpty()) {
		const Animations &a = e.animations;
		QJsonObject ao;
		const std::pair<const char *, const QVector<Motion> *> lists[] = {
			{"in", &a.in}, {"out", &a.out}, {"loop", &a.loop}, {"changeOut", &a.changeOut}, {"changeIn", &a.changeIn}};
		for (const auto &[key, list] : lists)
			if (!list->isEmpty())
				ao[QLatin1String(key)] = motionsJson(*list);
		o["animations"] = ao;
	}
	return o;
}

QJsonArray motionsJson(const QVector<Motion> &list)
{
	QJsonArray a;
	for (const Motion &m : list) {
		QJsonObject mo{{"effect", m.effect}, {"delay", m.delay}, {"duration", m.duration}};
		if (!m.field.isEmpty()) {
			mo["field"] = m.field;
		}
		if (!m.direction.isEmpty())
			mo["direction"] = m.direction;
		if (!m.easing.isEmpty())
			mo["easing"] = m.easing;
		if (m.amount != 0.0)
			mo["amount"] = m.amount;
		if (m.speed > 0.0)
			mo["speed"] = m.speed;
		a.append(mo);
	}
	return a;
}

QVector<Motion> motionsFrom(const QJsonValue &v)
{
	QVector<Motion> list;
	for (const QJsonValue &mv : v.toArray()) {
		const QJsonObject mo = mv.toObject();
		Motion m;
		m.field = mo["field"].toString();
		m.effect = mo["effect"].toString();
		m.direction = mo["direction"].toString();
		m.delay = mo["delay"].toDouble(0.0);
		m.duration = mo["duration"].toDouble(0.5);
		m.easing = mo["easing"].toString();
		m.amount = mo["amount"].toDouble(0.0);
		m.speed = mo["speed"].toDouble(0.0);
		if (!m.effect.isEmpty())
			list.push_back(m);
	}
	return list;
}

Element elementFrom(const QJsonObject &o)
{
	static const QHash<QString, Element::Kind> kinds = {
		{"group", Element::Group}, {"rectangle", Element::Rectangle}, {"ellipse", Element::Ellipse},
		{"triangle", Element::Triangle}, {"righttriangle", Element::RightTriangle}, {"text", Element::Text},
		{"image", Element::Image}, {"qrcode", Element::QRCode}};
	Element e;
	e.kind = kinds.value(o["type"].toString().toLower(), Element::Rectangle);
	e.name = o["name"].toString();
	e.rect = QRectF(o["x"].toDouble(), o["y"].toDouble(), o["w"].toDouble(), o["h"].toDouble());
	e.rotation = o["rotation"].toDouble(0.0);
	e.skew = o["skew"].toDouble(0.0);
	e.opacity = o["opacity"].toDouble(1.0);
	e.visible = o["visible"].toBool(true);
	e.locked = o["locked"].toBool(false);
	e.fill = brushFrom(o["fill"]);
	e.stroke = brushFrom(o["stroke"]);
	e.strokeWidth = o["strokeWidth"].toDouble(0.0);
	e.strokeOutside = o["strokeOutside"].toBool(true);
	if (o["radius"].isArray())
		e.radius = QSizeF(o["radius"].toArray().at(0).toDouble(), o["radius"].toArray().at(1).toDouble());
	else
		e.radius = QSizeF(o["radius"].toDouble(0.0), o["radius"].toDouble(0.0));
	if (o.contains("crop")) {
		const auto c = o["crop"].toArray(), f = o["feather"].toArray();
		if (c.size() == 4) {
			e.crop = QRectF(QPointF(c[0].toDouble(), c[1].toDouble()),
					QPointF(c[2].toDouble(), c[3].toDouble()));
		}
		if (f.size() == 4) {
			e.feather = QMarginsF(f[0].toDouble(), f[1].toDouble(), f[2].toDouble(), f[3].toDouble());
		}
	}
	if (o.contains("shadow")) {
		const QJsonObject s = o["shadow"].toObject();
		e.shadow.enabled = true;
		e.shadow.blur = s["blur"].toDouble(5.0);
		const QJsonArray off = s["offset"].toArray();
		e.shadow.offset = QPointF(off.at(0).toDouble(3.0), off.at(1).toDouble(3.0));
		if (s.contains("color"))
			e.shadow.color = QColor::fromString(s["color"].toString());
	}
	e.text = o["text"].toString();
	e.fontFamily = o["font"].toString(e.fontFamily);
	e.fontSize = o["size"].toDouble(e.fontSize);
	e.fontWeight = o["weight"].toInt(e.fontWeight);
	e.italic = o["italic"].toBool(false);
	e.fontStyle = o["style"].toString();
	const QString h = o["align"].toString(), v = o["valign"].toString();
	e.align = (h == "center" ? Qt::AlignHCenter : h == "right" ? Qt::AlignRight : Qt::AlignLeft) |
		  (v == "center" ? Qt::AlignVCenter : v == "bottom" ? Qt::AlignBottom : Qt::AlignTop);
	e.wrap = o["wrap"].toBool(false);
	e.shrink = o["shrink"].toBool(true);
	e.uppercase = o["uppercase"].toBool(false);
	e.letterSpacing = o["letterSpacing"].toDouble(0.0);
	if (o.contains("ticker")) {
		const QJsonObject t = o["ticker"].toObject();
		e.ticker.on = true;
		e.ticker.toRight = t["direction"].toString() == QLatin1String("right");
		e.ticker.speed = std::clamp(t["speed"].toDouble(120.0), 1.0, 5000.0);
		e.ticker.continuous = t["mode"].toString() != QLatin1String("pass");
		e.ticker.gap = std::clamp(t["gap"].toDouble(120.0), 0.0, 10000.0);
	}
	e.source = o["source"].toString();
	e.stretch = o["stretch"].toBool(false);
	e.cube = o["cube"].toBool(false);
	e.depth = o["depth"].toDouble(0.0);
	for (const QJsonValue &c : o["children"].toArray())
		e.children.push_back(elementFrom(c.toObject()));
	const QJsonObject ao = o["animations"].toObject();
	e.animations.in = motionsFrom(ao["in"]);
	e.animations.out = motionsFrom(ao["out"]);
	e.animations.loop = motionsFrom(ao["loop"]);
	e.animations.changeOut = motionsFrom(ao["changeOut"]);
	e.animations.changeIn = motionsFrom(ao["changeIn"]);
	return e;
}

// Image paths in a plain JSON title are relative to the file: make them absolute once loaded.
void resolvePaths(QVector<Element> &elements, const Document &doc, const QDir &base)
{
	auto resolve = [&](QString &path) {
		if (path.isEmpty() || doc.resources.contains(path))
			return;
		// GT names its pictures "folderile"; a zip keeps entries with "/".
		QString slashed = path;
		slashed.replace(QLatin1Char('\\'), QLatin1Char('/'));
		if (doc.resources.contains(slashed))
			path = slashed;
		else if (QFileInfo(path).isRelative())
			path = base.absoluteFilePath(path);
	};
	for (Element &e : elements) {
		resolve(e.source);
		resolve(e.fill.bitmap);
		resolvePaths(e.children, doc, base);
	}
}

} // namespace

QJsonObject toJson(const Document &doc)
{
	QJsonArray elements;
	for (const Element &e : doc.elements)
		elements.append(elementJson(e));
	QJsonObject o{{"format", Format}, {"version", Version}, {"width", doc.size.width()}, {"height", doc.size.height()},
		      {"elements", elements}};
	if (!doc.guidesX.isEmpty() || !doc.guidesY.isEmpty()) {
		QJsonArray xs, ys;
		for (double x : doc.guidesX)
			xs.append(x);
		for (double y : doc.guidesY)
			ys.append(y);
		o["guides"] = QJsonObject{{"x", xs}, {"y", ys}}; // the Title Designer's guides
	}
	return o;
}

bool fromJson(const QJsonObject &o, Document *doc, QString *error)
{
	if (o["format"].toString() != QLatin1String(Format)) {
		*error = QStringLiteral("not an obsMix title");
		return false;
	}
	if (o["version"].toInt() > Version) {
		*error = QStringLiteral("made by a newer obsMix (format version %1)").arg(o["version"].toInt());
		return false;
	}
	*doc = Document();
	doc->size = QSize(o["width"].toInt(1920), o["height"].toInt(1080));
	for (const QJsonValue &e : o["elements"].toArray())
		doc->elements.push_back(elementFrom(e.toObject()));
	const QJsonObject guides = o["guides"].toObject();
	for (const QJsonValue &x : guides["x"].toArray())
		doc->guidesX.push_back(x.toDouble());
	for (const QJsonValue &y : guides["y"].toArray())
		doc->guidesY.push_back(y.toDouble());
	// Version 1: GT's storyboards.
	QVector<GtStoryboard> boards;
	for (const QJsonValue &v : o["storyboards"].toArray()) {
		const QJsonObject so = v.toObject();
		GtStoryboard sb;
		sb.type = so["type"].toString(QStringLiteral("TransitionIn"));
		sb.dataName = so["field"].toString();
		for (const QJsonValue &av : so["animations"].toArray()) {
			const QJsonObject a = av.toObject();
			GtAnimation anim;
			anim.type = a["type"].toString();
			anim.object = a["object"].toString();
			anim.direction = a["direction"].toString();
			anim.interpolation = a["easing"].toString();
			anim.delay = a["delay"].toDouble(0.0);
			anim.duration = a["duration"].toDouble(1.0);
			anim.speed = a["speed"].toDouble(0.0);
			sb.animations.push_back(anim);
		}
		boards.push_back(sb);
	}
	applyGtStoryboards(doc, boards);
	return true;
}

bool load(const QString &path, Document *doc, QString *error)
{
	if (path.endsWith(QLatin1String(".gtzip"), Qt::CaseInsensitive))
		return loadGtzip(path, doc, error);
	if (isPsd(path))
		return loadPsd(path, doc, error);
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		*error = file.errorString();
		return false;
	}
	const QByteArray bytes = file.readAll();
	QByteArray json = bytes;
	QHash<QString, QByteArray> images;
	if (bytes.startsWith("PK")) { // zipped: title.json + images/
		QByteArray copy = bytes;
		QBuffer buffer(&copy);
		buffer.open(QIODevice::ReadOnly);
		QZipReader zip(&buffer);
		json = zip.fileData(QStringLiteral("title.json"));
		for (const QZipReader::FileInfo &f : zip.fileInfoList())
			if (f.isFile && f.filePath.startsWith(QLatin1String("images/")))
				images.insert(f.filePath.mid(7), zip.fileData(f.filePath));
	}
	QJsonParseError parseError;
	const QJsonDocument parsed = QJsonDocument::fromJson(json, &parseError);
	if (!parsed.isObject()) {
		*error = QStringLiteral("JSON: %1").arg(parseError.errorString());
		return false;
	}
	if (!fromJson(parsed.object(), doc, error))
		return false;
	doc->resources = images;
	resolvePaths(doc->elements, *doc, QFileInfo(path).absoluteDir());
	return true;
}

bool save(const Document &doc, const QString &path, QString *error)
{
	QBuffer out;
	out.open(QIODevice::WriteOnly);
	{
		QZipWriter zip(&out);
		zip.addFile(QStringLiteral("title.json"), QJsonDocument(toJson(doc)).toJson(QJsonDocument::Indented));
		for (auto it = doc.resources.begin(); it != doc.resources.end(); ++it)
			zip.addFile(QStringLiteral("images/") + it.key(), it.value());
		QImage thumb = render(doc, {}).scaled(480, 270, Qt::KeepAspectRatio, Qt::SmoothTransformation);
		QByteArray png;
		QBuffer pngBuffer(&png);
		pngBuffer.open(QIODevice::WriteOnly);
		thumb.save(&pngBuffer, "PNG");
		zip.addFile(QStringLiteral("thumbnail.png"), png);
		zip.close();
	}
	QSaveFile file(path);
	if (!file.open(QIODevice::WriteOnly) || file.write(out.data()) != out.data().size() || !file.commit()) {
		*error = file.errorString();
		return false;
	}
	return true;
}

QImage thumbnail(const QString &path)
{
	if (path.endsWith(QLatin1String(".gtzip"), Qt::CaseInsensitive))
		return gtzipThumbnail(path);
	QFile file(path);
	if (file.open(QIODevice::ReadOnly) && file.peek(2) == "PK") {
		QZipReader zip(&file);
		QImage image;
		if (image.loadFromData(zip.fileData(QStringLiteral("thumbnail.png"))))
			return image;
	}
	file.close();
	Document doc;
	QString error;
	if (!load(path, &doc, &error))
		return {};
	return render(doc, {});
}

} // namespace Title
