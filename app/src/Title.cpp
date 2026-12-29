#include "Title.hpp"

#include <qrcodegen.hpp>

#include <QFile>
#include <QDataStream>
#include <QFileInfo>
#include <QFontMetricsF>
#include <QHash>
#include <QJsonDocument>
#include <QMutex>
#include <QPainter>
#include <QPainterPath>
#include <QTextLayout>
#include <QXmlStreamReader>
#include <QtCore/private/qzipreader_p.h>

#include <algorithm>
#include <cmath>
#include <vector>

namespace Title {
namespace {

// ---------------------------------------------------------------------------
// GT document.xml → a small tree, then → the model.

struct Node {
	QString name;
	QHash<QString, QString> attrs;
	QVector<Node> children;

	QString attr(const char *key, const QString &fallback = {}) const { return attrs.value(QLatin1String(key), fallback); }
	const Node *child(const QString &childName) const
	{
		for (const Node &c : children)
			if (c.name == childName)
				return &c;
		return nullptr;
	}
};

// GT files say encoding="utf-16" but are often UTF-8: decode by the BOM and hand the reader text,
// which makes it ignore the declaration.
QString decodeXml(const QByteArray &data)
{
	if (data.startsWith("\xFF\xFE") || data.startsWith("\xFE\xFF")) {
		const bool little = data.startsWith("\xFF\xFE");
		QString text;
		text.reserve((data.size() - 2) / 2);
		for (qsizetype i = 2; i + 1 < data.size(); i += 2) {
			const auto lo = uchar(data[i]), hi = uchar(data[i + 1]);
			text.append(QChar(little ? char16_t(lo | (hi << 8)) : char16_t(hi | (lo << 8))));
		}
		return text;
	}
	return QString::fromUtf8(data.startsWith("\xEF\xBB\xBF") ? data.mid(3) : data);
}

bool parseXml(const QByteArray &data, Node *root, QString *error)
{
	QXmlStreamReader xml(decodeXml(data));
	QVector<Node *> stack;
	while (!xml.atEnd()) {
		xml.readNext();
		if (xml.isStartElement()) {
			Node node;
			node.name = xml.name().toString();
			for (const QXmlStreamAttribute &a : xml.attributes())
				node.attrs.insert(a.name().toString(), a.value().toString());
			if (stack.isEmpty()) {
				*root = node;
				stack.push_back(root);
			} else {
				stack.back()->children.push_back(node);
				stack.push_back(&stack.back()->children.back());
			}
		} else if (xml.isEndElement()) {
			if (!stack.isEmpty())
				stack.pop_back();
		}
	}
	if (xml.hasError()) {
		*error = xml.errorString();
		return false;
	}
	return !root->name.isEmpty();
}

QVector<double> numbers(const QString &text)
{
	QVector<double> out;
	for (const QString &part : text.split(QLatin1Char(','), Qt::SkipEmptyParts))
		out.push_back(part.trimmed().toDouble());
	return out;
}

QPointF point(const QString &text, QPointF fallback = {})
{
	const QVector<double> v = numbers(text);
	return v.size() >= 2 ? QPointF(v[0], v[1]) : fallback;
}

QColor color(const QString &text, const QColor &fallback = Qt::transparent)
{
	const QColor c = QColor::fromString(text.trimmed()); // "#AARRGGBB" like WPF
	return c.isValid() ? c : fallback;
}

Brush brushFrom(const Node *holder)
{
	Brush brush;
	if (!holder)
		return brush;
	const Node *b = holder->child(QStringLiteral("Brush"));
	if (!b)
		return brush;
	const QString type = b->attr("Type");
	brush.color = color(b->attr("Color"), Qt::white);
	// GT follows WPF: a gradient without StartPoint/EndPoint runs from (0,0) to (1,1) (checked: a
	// brush with only EndPoint="1,0" spans the whole box, as in the GT thumbnail).
	brush.start = point(b->attr("StartPoint"), QPointF(0.0, 0.0));
	brush.end = point(b->attr("EndPoint"), QPointF(1.0, 1.0));
	if (const Node *stops = b->child(QStringLiteral("Brush.Stops")))
		for (const Node &s : stops->children)
			brush.stops.push_back({s.attr("Position", QStringLiteral("0")).toDouble(), color(s.attr("Color"), Qt::transparent)}); // WPF: no Color = transparent
	if (type == QLatin1String("Transparent")) {
		brush.kind = Brush::None;
	} else if (type == QLatin1String("LinearGradient")) {
		brush.kind = brush.stops.isEmpty() ? Brush::Solid : Brush::Linear;
	} else if (type == QLatin1String("RadialGradient")) {
		brush.kind = brush.stops.isEmpty() ? Brush::Solid : Brush::Radial;
	} else if (type == QLatin1String("Bitmap")) {
		brush.kind = Brush::Bitmap;
		if (const Node *holderBitmap = b->child(QStringLiteral("Brush.Bitmap")))
			if (const Node *bitmap = holderBitmap->child(QStringLiteral("Bitmap")))
				brush.bitmap = bitmap->attr("Source");
	} else {
		brush.kind = Brush::Solid; // no Type: the plain Color (stops, if any, are unused)
	}
	return brush;
}

int weightOf(const QString &name)
{
	static const QHash<QString, int> weights = {
		{QStringLiteral("Thin"), 100},      {QStringLiteral("ExtraLight"), 200}, {QStringLiteral("Light"), 300},
		{QStringLiteral("Normal"), 400},    {QStringLiteral("Regular"), 400},    {QStringLiteral("Medium"), 500},
		{QStringLiteral("DemiBold"), 600},  {QStringLiteral("SemiBold"), 600},   {QStringLiteral("Bold"), 700},
		{QStringLiteral("ExtraBold"), 800}, {QStringLiteral("Black"), 900},      {QStringLiteral("ExtraBlack"), 900},
	};
	return weights.value(name, 400);
}

bool convert(const Node &n, QPointF offset, Element *out);

void convertChildren(const Node &composition, QPointF offset, QVector<Element> *out)
{
	for (const Node &c : composition.children) {
		Element e;
		if (convert(c, offset, &e))
			out->push_back(std::move(e));
	}
}

bool convert(const Node &n, QPointF offset, Element *out)
{
	static const QHash<QString, Element::Kind> kinds = {
		{QStringLiteral("Layer"), Element::Group},
		{QStringLiteral("Rectangle"), Element::Rectangle},
		{QStringLiteral("Ellipse"), Element::Ellipse},
		{QStringLiteral("Triangle"), Element::Triangle},
		{QStringLiteral("RightTriangle"), Element::RightTriangle},
		{QStringLiteral("TextBlock"), Element::Text},
		{QStringLiteral("Ticker"), Element::Text}, // shown as still text for now
		{QStringLiteral("Image"), Element::Image},
		{QStringLiteral("QRCode"), Element::QRCode},
	};
	if (!kinds.contains(n.name))
		return false;
	Element &e = *out;
	e.kind = kinds.value(n.name);
	e.name = n.attr("Name");
	const QVector<double> dim = numbers(n.attr("Dimensions"));
	const QPointF location = point(n.attr("Location"));
	e.rect = QRectF(offset + location, QSizeF(dim.value(0), dim.value(1)));
	e.opacity = n.attr("Opacity", QStringLiteral("1")).toDouble();
	e.visible = n.attr("Visible") != QLatin1String("False");
	e.strokeWidth = n.attr("StrokeThickness", QStringLiteral("0")).toDouble();
	const QPointF radius = point(n.attr("Radius"));
	e.radius = QSizeF(radius.x(), radius.y());
	e.fill = brushFrom(n.child(n.name + QStringLiteral(".Fill")));
	e.stroke = brushFrom(n.child(n.name + QStringLiteral(".Stroke")));
	e.depth = dim.value(2);
	if (const Node *holder = n.child(n.name + QStringLiteral(".Crop"))) {
		if (const Node *crop = holder->child(QStringLiteral("Crop"))) {
			const auto range = numbers(crop->attr("Range")), feather = numbers(crop->attr("Feather"));
			if (range.size() == 4) {
				e.crop = QRectF(QPointF(range[0], range[1]), QPointF(range[2], range[3])).normalized();
			}
			if (feather.size() == 4) {
				e.feather = QMarginsF(std::max(0.0, feather[0]), std::max(0.0, feather[1]),
						      std::max(0.0, feather[2]), std::max(0.0, feather[3]));
			}
		}
	}
	if (const Node *g = n.child(n.name + QStringLiteral(".Geometry")))
		if (const Node *geometry = g->child(QStringLiteral("Geometry")))
			e.cube = geometry->attr("Type") == QLatin1String("Cube");

	if (const Node *t = n.child(n.name + QStringLiteral(".Transform")))
		if (const Node *transform = t->child(QStringLiteral("Transform"))) {
			const QVector<double> r = numbers(transform->attr("Rotate"));
			e.rotation = r.value(2) * 180.0 / M_PI;
		}
	if (const Node *effects = n.child(n.name + QStringLiteral(".Effects")))
		for (const Node &fx : effects->children) {
			const QString type = fx.attr("Type");
			if (type == QLatin1String("Shadow")) {
				e.shadow.enabled = true;
				// GT's BlurAmount reaches about 3 standard deviations; ours (3 box passes) is about one.
				e.shadow.blur = fx.attr("BlurAmount", QStringLiteral("5")).toDouble() / 3.0;
				if (fx.attrs.contains(QStringLiteral("Offset"))) {
					e.shadow.offset = point(fx.attr("Offset"));
				} else if (fx.attrs.contains(QStringLiteral("Angle"))) {
					const double a = fx.attr("Angle").toDouble() * M_PI / 180.0;
					e.shadow.offset = QPointF(5.0 * std::cos(a), 5.0 * std::sin(a));
				}
				if (fx.attrs.contains(QStringLiteral("Color")))
					e.shadow.color = color(fx.attr("Color"), e.shadow.color);
			} else if (type == QLatin1String("Skew")) {
				e.skew = numbers(fx.attr("Angle")).value(0); // "10,0"
			}
		}

	switch (e.kind) {
	case Element::Group:
		if (const Node *holder = n.child(QStringLiteral("Layer.Composition")))
			if (const Node *composition = holder->child(QStringLiteral("Composition")))
				convertChildren(*composition, e.rect.topLeft(), &e.children);
		break;
	case Element::Text: {
		e.text = n.attr("Text");
		e.fontFamily = n.attr("FontFamily", e.fontFamily);
		e.fontSize = n.attr("FontSize", QString::number(e.fontSize)).toDouble();
		e.fontWeight = weightOf(n.attr("FontWeight", QStringLiteral("Normal")));
		e.italic = n.attr("FontStyle") == QLatin1String("Italic");
		const QString h = n.attr("TextAlign", QStringLiteral("Left"));
		const QString v = n.attr("VerticalAlign", QStringLiteral("Top"));
		Qt::Alignment align = h == QLatin1String("Center")  ? Qt::AlignHCenter
				      : h == QLatin1String("Right") ? Qt::AlignRight
								    : Qt::AlignLeft;
		align |= v == QLatin1String("Center")   ? Qt::AlignVCenter
			 : v == QLatin1String("Bottom") ? Qt::AlignBottom
							: Qt::AlignTop;
		e.align = align;
		e.wrap = n.attr("TextWordWrapping") != QLatin1String("NoWrap");
		e.shrink = n.attr("AutoSize") == QLatin1String("Shrink");
		e.uppercase = n.attr("TextEffect") == QLatin1String("Uppercase");
		if (n.name == QLatin1String("Ticker")) {
			e.wrap = false;
			e.ticker.on = true; // GT's Ticker runs right to left
		}
		break;
	}
	case Element::Image:
		if (const Node *holder = n.child(QStringLiteral("Image.Bitmap")))
			if (const Node *bitmap = holder->child(QStringLiteral("Bitmap")))
				e.source = bitmap->attr("Source");
		e.stretch = n.attr("SizeMode") == QLatin1String("Stretch");
		break;
	case Element::QRCode:
		e.text = n.attr("Text");
		break;
	default:
		break;
	}
	return true;
}

// ---------------------------------------------------------------------------
// Drawing

// Images used by titles, decoded once (renders happen every data change).
QImage cachedImage(const Document &doc, const QString &source)
{
	static QMutex mutex;
	static QHash<QString, QImage> cache;
	if (source.isEmpty())
		return {};
	const QByteArray embedded = doc.resources.value(source);
	const QString key = embedded.isEmpty() ? source : QStringLiteral("res:%1:%2").arg(source).arg(qHash(embedded));
	{
		QMutexLocker lock(&mutex);
		auto it = cache.constFind(key);
		if (it != cache.constEnd())
			return *it;
	}
	QImage image;
	if (!embedded.isEmpty())
		image.loadFromData(embedded);
	else if (QFileInfo::exists(source))
		image.load(source);
	image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
	QMutexLocker lock(&mutex);
	if (cache.size() > 64)
		cache.clear();
	cache.insert(key, image);
	return image;
}

// FillOffset (a continuous animation): fills drawn on this thread move by this many widths of
// their box to the right; gradients reflect, bitmaps tile. Set only by spriteImage().
thread_local double fillShift = 0.0;

QBrush qbrush(const Document &doc, const Brush &b, const QRectF &box)
{
	switch (b.kind) {
	case Brush::None:
		return Qt::NoBrush;
	case Brush::Solid:
		return b.color;
	case Brush::Linear:
	case Brush::Radial: {
		QGradientStops stops;
		for (const GradientStop &s : b.stops)
			stops.push_back({std::clamp(s.position, 0.0, 1.0), s.color});
		std::stable_sort(stops.begin(), stops.end(), [](const auto &a, const auto &c) { return a.first < c.first; });
		auto at = [&box](QPointF p) {
			return QPointF(box.left() + p.x() * box.width(), box.top() + p.y() * box.height());
		};
		if (b.kind == Brush::Radial) {
			QRadialGradient g(box.center(), std::max(box.width(), box.height()) / 2.0);
			g.setStops(stops);
			return g;
		}
		const QPointF gradient = at(b.end) - at(b.start);
		const double lengthSquared = gradient.x() * gradient.x() + gradient.y() * gradient.y();
		const double projected = lengthSquared > 0.0 ? fillShift * box.width() * gradient.x() / lengthSquared
							     : 0.0;
		const double period = std::fmod(projected, 2.0);
		const QPointF shift = gradient * period;
		QLinearGradient g(at(b.start) + shift, at(b.end) + shift);
		g.setStops(stops);
		if (fillShift != 0.0)
			g.setSpread(QGradient::ReflectSpread);
		return g;
	}
	case Brush::Bitmap: {
		const QImage image = cachedImage(doc, b.bitmap);
		if (image.isNull())
			return Qt::NoBrush;
		QBrush brush(image.scaled(box.size().toSize().expandedTo(QSize(1, 1)), Qt::IgnoreAspectRatio,
					  Qt::SmoothTransformation));
		brush.setTransform(QTransform::fromTranslate(box.left() + fillShift * box.width(), box.top()));
		return brush;
	}
	}
	return Qt::NoBrush;
}

QString valueOf(const Element &e, const QHash<QString, QString> &values, const char *suffix, const QString &own)
{
	auto it = values.constFind(e.name + QLatin1String(suffix));
	return it != values.constEnd() ? *it : own;
}

// The glyphs of a text element as a path, laid out in its box (alignment, wrapping, Shrink).
QPainterPath textPath(const Element &e, QString text)
{
	while (text.endsWith(QLatin1Char('\n')) || text.endsWith(QLatin1Char('\r')))
		text.chop(1);
	text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
	if (e.uppercase)
		text = text.toUpper();
	QPainterPath path;
	if (text.isEmpty() || e.rect.width() <= 0 || e.rect.height() <= 0)
		return path;

	QFont font(e.fontFamily);
	font.setPixelSize(std::max(1, int(std::lround(e.fontSize))));
	font.setWeight(QFont::Weight(e.fontWeight));
	font.setItalic(e.italic);
	if (!e.fontStyle.isEmpty())
		font.setStyleName(e.fontStyle);
	if (e.letterSpacing != 0.0)
		font.setLetterSpacing(QFont::AbsoluteSpacing, e.letterSpacing);
	font.setHintingPreference(QFont::PreferNoHinting);
	const QFontMetricsF metrics(font);
	const double lineHeight = metrics.height();
	auto measuredWidth = [&metrics](QString line) {
		while (!line.isEmpty() && line.back().isSpace()) {
			line.chop(1);
		}
		return metrics.horizontalAdvance(line); // GT centers the ink before trailing padding spaces
	};

	struct Line {
		QString text;
		double width;
	};
	// Lays the text out in `width` (wrapping when the element wraps).
	auto layout = [&](double width) {
		std::vector<Line> lines;
		for (const QString &paragraph : text.split(QLatin1Char('\n'))) {
			if (!e.wrap || paragraph.isEmpty()) {
				lines.push_back({paragraph, metrics.horizontalAdvance(paragraph)});
				continue;
			}
			QTextLayout tl(paragraph, font);
			QTextOption option;
			option.setWrapMode(QTextOption::WordWrap);
			tl.setTextOption(option);
			tl.beginLayout();
			for (QTextLine line = tl.createLine(); line.isValid(); line = tl.createLine()) {
				line.setLineWidth(width);
				const QString part = paragraph.mid(line.textStart(), line.textLength()).trimmed();
				lines.push_back({part, metrics.horizontalAdvance(part)});
			}
			tl.endLayout();
		}
		return lines;
	};

	double scale = 1.0;
	std::vector<Line> lines = layout(e.rect.width());
	if (e.shrink) {
		// Scale down (never up) until the block fits the box.
		for (int i = 0; i < 12; i++) {
			double widest = 0.0;
			for (const Line &l : lines)
				widest = std::max(widest, l.width);
			const double fit = std::min(e.rect.width() / std::max(widest * scale, 1.0),
						    e.rect.height() / std::max(lineHeight * lines.size() * scale, 1.0));
			if (fit >= 0.999)
				break;
			scale *= e.wrap ? std::max(fit, 0.9) : fit;
			if (e.wrap)
				lines = layout(e.rect.width() / scale);
			if (!e.wrap)
				break;
		}
	}

	const QSizeF box = e.rect.size() / scale; // layout space before scaling
	const double total = lineHeight * double(lines.size());
	double y = 0.0;
	if (e.align & Qt::AlignVCenter)
		y = (box.height() - total) / 2.0;
	else if (e.align & Qt::AlignBottom)
		y = box.height() - total;
	for (const Line &l : lines) {
		double x = 0.0;
		if (e.align & Qt::AlignHCenter)
			x = (box.width() - measuredWidth(l.text)) / 2.0;
		else if (e.align & Qt::AlignRight)
			x = box.width() - measuredWidth(l.text);
		path.addText(x, y + metrics.ascent(), font, l.text);
		y += lineHeight;
	}
	QTransform place;
	place.translate(e.rect.left(), e.rect.top());
	place.scale(scale, scale);
	QPainterPath placed = place.map(path);
	// Variable fonts (the Roboto installed today is one file, all weights) draw a letter with
	// overlapping pieces; the default odd-even fill leaves the overlaps empty, a "cracked" look.
	placed.setFillRule(Qt::WindingFill);
	return placed;
}

// The fill and the border. The border is centred on the edge (half of it over the fill), or with
// Outside all of it outside: drawn first twice as wide, the fill on top hides the inner half.
template <typename BrushOf>
void fillAndBorder(QPainter &p, const Element &e, const QPainterPath &path, BrushOf brushFor, bool mergeOutline = false)
{
	const bool border = e.strokeWidth > 0 && e.stroke.kind != Brush::None;
	const QPainterPath outline = border && mergeOutline ? path.simplified() : path;
	if (border && e.strokeOutside)
		p.strokePath(outline, QPen(brushFor(e.stroke), e.strokeWidth * 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
	if (e.fill.kind != Brush::None)
		p.fillPath(path, brushFor(e.fill));
	if (border && !e.strokeOutside)
		p.strokePath(outline, QPen(brushFor(e.stroke), e.strokeWidth));
}

QPainterPath shapePath(const Element &e)
{
	QPainterPath path;
	const QRectF r = e.rect;
	switch (e.kind) {
	case Element::Rectangle:
		if (e.radius.width() > 0 || e.radius.height() > 0)
			path.addRoundedRect(r, std::min(e.radius.width(), r.width() / 2), std::min(e.radius.height(), r.height() / 2));
		else
			path.addRect(r);
		break;
	case Element::Ellipse:
		path.addEllipse(r);
		break;
	case Element::Triangle:
		path.addPolygon(QPolygonF({QPointF(r.center().x(), r.top()), r.bottomRight(), r.bottomLeft(), QPointF(r.center().x(), r.top())}));
		break;
	case Element::RightTriangle:
		path.addPolygon(QPolygonF({r.topLeft(), r.bottomRight(), r.bottomLeft(), r.topLeft()}));
		break;
	default:
		break;
	}
	return path;
}

void drawQr(QPainter &p, const Element &e, const QString &text)
{
	if (text.isEmpty())
		return;
	try {
		const qrcodegen::QrCode qr =
			qrcodegen::QrCode::encodeText(text.toUtf8().constData(), qrcodegen::QrCode::Ecc::MEDIUM);
		const int n = qr.getSize() + 2; // one module of quiet zone
		const double side = std::min(e.rect.width(), e.rect.height());
		const double m = side / n;
		const QPointF origin(e.rect.center().x() - side / 2, e.rect.center().y() - side / 2);
		p.fillRect(QRectF(origin, QSizeF(side, side)), Qt::white);
		QPainterPath dark;
		for (int y = 0; y < qr.getSize(); y++)
			for (int x = 0; x < qr.getSize(); x++)
				if (qr.getModule(x, y))
					dark.addRect(QRectF(origin.x() + (x + 1) * m, origin.y() + (y + 1) * m, m + 0.02, m + 0.02));
		p.fillPath(dark, Qt::black);
	} catch (...) {
		// Text too long for a QR code: nothing drawn.
	}
}

// Draws the element's own content (no transform/shadow). `solid` paints everything in one colour
// (the shadow's silhouette).
void drawRawContent(QPainter &p, const Document &doc, const Element &e, const QHash<QString, QString> &values,
		    const QColor *solid)
{
	auto brushFor = [&](const Brush &b) { return solid ? QBrush(*solid) : qbrush(doc, b, e.rect); };
	switch (e.kind) {
	case Element::Rectangle:
	case Element::Ellipse:
	case Element::Triangle:
	case Element::RightTriangle: {
		fillAndBorder(p, e, shapePath(e), brushFor);
		break;
	}
	case Element::Text:
		// The outline of the letters, not of each overlapping piece (variable fonts, see textPath).
		fillAndBorder(p, e, textPath(e, valueOf(e, values, ".Text", e.text)), brushFor, true);
		break;
	case Element::Image: {
		const QImage image = cachedImage(doc, valueOf(e, values, ".Source", e.source));
		if (image.isNull())
			break;
		QRectF target = e.rect;
		if (!e.stretch) {
			const QSizeF fitted = QSizeF(image.size()).scaled(e.rect.size(), Qt::KeepAspectRatio);
			target = QRectF(QPointF(e.rect.center().x() - fitted.width() / 2, e.rect.center().y() - fitted.height() / 2),
					fitted);
		}
		if (solid) {
			QImage silhouette = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
			QPainter mask(&silhouette);
			mask.setCompositionMode(QPainter::CompositionMode_SourceIn);
			mask.fillRect(silhouette.rect(), *solid);
			mask.end();
			p.drawImage(target, silhouette);
		} else {
			p.drawImage(target, image);
		}
		break;
	}
	case Element::QRCode: {
		// Like GT: an empty QR code still shows a code (of its name) so the layout is visible.
		const QString text = valueOf(e, values, ".Text", e.text);
		drawQr(p, e, text.isEmpty() ? e.name : text);
		break;
	}
	case Element::Group:
		break;
	}
}

// GT feathers extend outside a cropped edge. Full, uncropped edges retain their opacity.
QImage cropMask(const Element &e, const QRect &pixels)
{
	static QMutex mutex;
	static QHash<QByteArray, QImage> masks;
	QByteArray key;
	QDataStream stream(&key, QIODevice::WriteOnly);
	stream << e.rect << e.crop << e.feather << pixels;
	{
		QMutexLocker lock(&mutex);
		auto it = masks.constFind(key);
		if (it != masks.cend()) {
			return *it;
		}
	}
	QImage mask(pixels.size(), QImage::Format_ARGB32_Premultiplied);
	const double left = e.rect.left() + e.crop.left() * e.rect.width(),
		     right = e.rect.left() + e.crop.right() * e.rect.width();
	const double top = e.rect.top() + e.crop.top() * e.rect.height(),
		     bottom = e.rect.top() + e.crop.bottom() * e.rect.height();
	auto ramp = [](double distance, double feather) {
		return distance <= 0 ? 1.0 : feather > 0 ? std::clamp(1.0 - distance / feather, 0.0, 1.0) : 0.0;
	};
	for (int y = 0; y < mask.height(); ++y) {
		auto *row = reinterpret_cast<QRgb *>(mask.scanLine(y));
		const double py = pixels.top() + y + 0.5;
		for (int x = 0; x < mask.width(); ++x) {
			const double px = pixels.left() + x + 0.5;
			double opacity = 1;
			if (e.crop.left() > 0) {
				opacity *= ramp(left - px, e.feather.left());
			}
			if (e.crop.right() < 1) {
				opacity *= ramp(px - right, e.feather.right());
			}
			if (e.crop.top() > 0) {
				opacity *= ramp(top - py, e.feather.top());
			}
			if (e.crop.bottom() < 1) {
				opacity *= ramp(py - bottom, e.feather.bottom());
			}
			const int alpha = int(std::lround(opacity * 255));
			row[x] = qRgba(alpha, alpha, alpha, alpha);
		}
	}
	{
		QMutexLocker lock(&mutex);
		if (masks.size() > 128) {
			masks.clear();
		}
		masks.insert(key, mask);
	}
	return mask;
}

void drawContent(QPainter &p, const Document &doc, const Element &e, const QHash<QString, QString> &values,
		 const QColor *solid)
{
	if (e.crop == QRectF(0, 0, 1, 1)) {
		drawRawContent(p, doc, e, values, solid);
		return;
	}
	const QRect pixels = e.rect.toAlignedRect();
	if (pixels.isEmpty()) {
		return;
	}
	QImage image(pixels.size(), QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	{
		QPainter layer(&image);
		layer.setRenderHints(p.renderHints());
		layer.translate(-pixels.topLeft());
		drawRawContent(layer, doc, e, values, solid);
	}
	{
		QPainter layer(&image);
		layer.setCompositionMode(QPainter::CompositionMode_DestinationIn);
		layer.drawImage(QPoint(0, 0), cropMask(e, pixels));
	}
	p.drawImage(pixels.topLeft(), image);
}

// Box blur (3 passes ≈ gaussian) on a premultiplied image, in place.
void blur(QImage &image, int radius)
{
	if (radius < 1)
		return;
	const int w = image.width(), h = image.height();
	std::vector<uint32_t> line(size_t(std::max(w, h)));
	auto pass = [&](bool horizontal) {
		const int outer = horizontal ? h : w, inner = horizontal ? w : h;
		for (int o = 0; o < outer; o++) {
			auto px = [&](int i) -> uint32_t & {
				return horizontal ? reinterpret_cast<uint32_t *>(image.scanLine(o))[i]
						  : reinterpret_cast<uint32_t *>(image.scanLine(i))[o];
			};
			for (int i = 0; i < inner; i++)
				line[size_t(i)] = px(i);
			int sum[4] = {0, 0, 0, 0};
			const int window = 2 * radius + 1;
			for (int i = -radius; i <= radius; i++) {
				const uint32_t c = line[size_t(std::clamp(i, 0, inner - 1))];
				for (int k = 0; k < 4; k++)
					sum[k] += int((c >> (8 * k)) & 0xFF);
			}
			for (int i = 0; i < inner; i++) {
				uint32_t out = 0;
				for (int k = 0; k < 4; k++)
					out |= uint32_t(sum[k] / window) << (8 * k);
				px(i) = out;
				const uint32_t add = line[size_t(std::clamp(i + radius + 1, 0, inner - 1))];
				const uint32_t sub = line[size_t(std::clamp(i - radius, 0, inner - 1))];
				for (int k = 0; k < 4; k++)
					sum[k] += int((add >> (8 * k)) & 0xFF) - int((sub >> (8 * k)) & 0xFF);
			}
		}
	};
	for (int i = 0; i < 3; i++) {
		pass(true);
		pass(false);
	}
}

QTransform transformOf(const Element &e)
{
	QTransform t;
	if (e.rotation == 0.0 && e.skew == 0.0)
		return t;
	const QPointF c = e.rect.center();
	t.translate(c.x(), c.y());
	if (e.rotation != 0.0)
		t.rotate(e.rotation);
	if (e.skew != 0.0)
		t.shear(-std::tan(e.skew * M_PI / 180.0), 0.0);
	t.translate(-c.x(), -c.y());
	return t;
}

void drawElement(QPainter &p, const Document &doc, const Element &original, const QHash<QString, QString> &values)
{
	Element styled;
	const bool hasStyle = original.kind == Element::Text &&
			      !values.value(original.name + QStringLiteral(".Style")).isEmpty();
	if (hasStyle) {
		styled = styledText(original, values);
	}
	const Element &e = hasStyle ? styled : original;
	if (!e.visible || e.opacity <= 0.0)
		return;
	p.save();
	p.setOpacity(p.opacity() * std::clamp(e.opacity, 0.0, 1.0));
	if (e.kind == Element::Group) {
		if (e.rect.width() > 0 && e.rect.height() > 0)
			p.setClipRect(e.rect, Qt::IntersectClip);
		for (const Element &c : e.children)
			drawElement(p, doc, c, values);
		p.restore();
		return;
	}

	if (e.ticker.on && e.kind == Element::Text && e.rect.width() > 0 && e.rect.height() > 0)
		p.setClipRect(transformOf(e).mapRect(e.rect).adjusted(0, -4 - e.strokeWidth, 0, 4 + e.strokeWidth), Qt::IntersectClip); // a ticker shows inside its box only
	const QTransform local = transformOf(e);
	if (e.shadow.enabled) {
		// Silhouette in the shadow colour, blurred, drawn under the element.
		const int margin = int(std::ceil(e.shadow.blur * 2.0)) + 2;
		// Elements carry absolute coordinates and groups only clip, so the painter is untransformed here.
		const QRectF bounds = local.mapRect(e.rect).adjusted(-margin, -margin, margin, margin);
		QImage layer(bounds.size().toSize().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
		layer.fill(Qt::transparent);
		{
			QPainter lp(&layer);
			lp.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
			lp.translate(-bounds.topLeft());
			lp.setTransform(local, true);
			drawContent(lp, doc, e, values, &e.shadow.color);
		}
		blur(layer, int(std::lround(e.shadow.blur)));
		p.drawImage(bounds.topLeft() + e.shadow.offset, layer);
	}
	p.setTransform(local, true);
	drawContent(p, doc, e, values, nullptr);
	p.restore();
}

void collectFields(const QVector<Element> &elements, QVector<Field> *out)
{
	for (const Element &e : elements) {
		if (e.kind == Element::Group) {
			collectFields(e.children, out);
		} else if (!e.name.isEmpty()) {
			if (e.kind == Element::Text || e.kind == Element::QRCode)
				out->push_back({e.name + QStringLiteral(".Text"), false, e.text, textStyle(e)});
			else if (e.kind == Element::Image)
				out->push_back({e.name + QStringLiteral(".Source"), true, e.source});
		}
	}
}

} // namespace

QJsonObject textStyle(const Element &e)
{
	if (e.kind != Element::Text) {
		return {};
	}
	return {{"family", e.fontFamily},
		{"size", e.fontSize},
		{"weight", e.fontWeight},
		{"italic", e.italic},
		{"color", e.fill.color.isValid() ? e.fill.color.name(QColor::HexArgb) : QStringLiteral("#ffffffff")},
		{"align", int(e.align & Qt::AlignHorizontal_Mask)}};
}

Element styledText(const Element &original, const QHash<QString, QString> &values)
{
	Element e = original;
	if (e.kind != Element::Text) {
		return e;
	}
	const QJsonObject style =
		QJsonDocument::fromJson(values.value(e.name + QStringLiteral(".Style")).toUtf8()).object();
	if (style.value("family").isString() && !style["family"].toString().trimmed().isEmpty()) {
		e.fontFamily = style["family"].toString();
		e.fontStyle.clear();
	}
	const double size = style.value("size").toDouble(e.fontSize);
	if (std::isfinite(size) && size >= 1 && size <= 2000) {
		e.fontSize = size;
	}
	if (style.value("weight").isDouble()) {
		e.fontWeight = std::clamp(style["weight"].toInt(e.fontWeight), 100, 900);
		e.fontStyle.clear();
	}
	if (style.value("italic").isBool()) {
		e.italic = style["italic"].toBool();
		e.fontStyle.clear();
	}
	const QColor color(style.value("color").toString());
	if (color.isValid()) {
		e.fill.kind = Brush::Solid;
		e.fill.color = color;
	}
	const int align = style.value("align").toInt(int(e.align & Qt::AlignHorizontal_Mask));
	if (align == Qt::AlignLeft || align == Qt::AlignHCenter || align == Qt::AlignRight ||
	    align == Qt::AlignJustify) {
		e.align = (e.align & Qt::AlignVertical_Mask) | Qt::Alignment(align);
	}
	return e;
}

bool loadGtzip(const QString &path, Document *doc, QString *error)
{
	QZipReader zip(path);
	if (!zip.isReadable()) {
		*error = QStringLiteral("cannot open %1").arg(path);
		return false;
	}
	Node root;
	if (!parseXml(zip.fileData(QStringLiteral("document.xml")), &root, error))
		return false;
	if (root.name != QLatin1String("Composition")) {
		*error = QStringLiteral("not a GT title (no Composition)");
		return false;
	}
	*doc = Document();
	doc->size = QSize(root.attr("Width", QStringLiteral("1920")).toInt(), root.attr("Height", QStringLiteral("1080")).toInt());
	convertChildren(root, QPointF(), &doc->elements);
	QVector<GtStoryboard> boards;
	for (const Node &c : root.children) {
		if (c.name != QLatin1String("Storyboard"))
			continue;
		GtStoryboard sb;
		sb.type = c.attr("Type", QStringLiteral("TransitionIn"));
		sb.dataName = c.attr("DataName");
		if (const Node *animations = c.child(QStringLiteral("Storyboard.Animations")))
			for (const Node &a : animations->children) {
				GtAnimation anim;
				anim.type = a.name;
				anim.object = a.attr("Object");
				anim.direction = a.attr("Direction");
				anim.interpolation = a.attr("Interpolation");
				anim.delay = a.attr("Delay", QStringLiteral("0")).toDouble();
				anim.duration = a.attr("Duration", QStringLiteral("1")).toDouble();
				anim.speed = a.attr("Speed", QStringLiteral("0")).toDouble();
				sb.animations.push_back(anim);
			}
		boards.push_back(sb);
	}
	applyGtStoryboards(doc, boards);

	// Embedded images: resources.xml maps the name elements use to the zip entry holding it.
	Node resources;
	QString ignored;
	if (parseXml(zip.fileData(QStringLiteral("resources.xml")), &resources, &ignored))
		for (const Node &r : resources.children) {
			const QString name = r.attr("filename");
			const Node *source = r.child(QStringLiteral("source"));
			const QString entry = source ? source->attr("guid") : QString();
			if (!name.isEmpty() && !entry.isEmpty())
				doc->resources.insert(name, zip.fileData(entry));
		}
	return true;
}

QImage gtzipThumbnail(const QString &path)
{
	QZipReader zip(path);
	if (!zip.isReadable())
		return {};
	QImage image;
	image.loadFromData(zip.fileData(QStringLiteral("thumbnail.png")));
	return image;
}

QVector<Field> fields(const Document &doc)
{
	// Lists the texts first, then the images, each from the top-most element (drawn last) down.
	QVector<Field> all;
	collectFields(doc.elements, &all);
	QVector<Field> out;
	for (int image = 0; image < 2; image++)
		for (auto it = all.crbegin(); it != all.crend(); ++it)
			if (it->image == bool(image))
				out.push_back(*it);
	return out;
}

QImage render(const Document &doc, const QHash<QString, QString> &values)
{
	QImage image(doc.size.expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
	for (const Element &e : doc.elements)
		drawElement(p, doc, e, values);
	return image;
}

namespace {

// A leaf element as it is drawn: the clip and opacity of the groups around it, and the animated
// object it belongs to (itself or an animated group around it; empty when still).
struct Leaf {
	const Element *element;
	QRectF clip; // empty: none
	double opacity;
	QString object;
};

void flatten(const QVector<Element> &elements, const QSet<QString> &animated, const QRectF &clip, double opacity,
	     const QString &object, std::vector<Leaf> *out)
{
	for (const Element &e : elements) {
		if (!e.visible || e.opacity <= 0.0)
			continue;
		const QString owner = animated.contains(e.name) ? e.name : object;
		if (e.kind == Element::Group) {
			QRectF inner = clip;
			if (e.rect.width() > 0 && e.rect.height() > 0)
				inner = clip.isEmpty() ? e.rect : clip.intersected(e.rect);
			flatten(e.children, animated, inner, opacity * std::clamp(e.opacity, 0.0, 1.0), owner, out);
		} else {
			out->push_back({&e, clip, opacity, owner});
		}
	}
}

// Where a leaf can paint: its box (rotated), stroke, shadow, and text that runs past the box.
QRectF paintedArea(const Element &original, const QHash<QString, QString> &values)
{
	Element styled;
	const bool hasStyle = original.kind == Element::Text &&
			      !values.value(original.name + QStringLiteral(".Style")).isEmpty();
	if (hasStyle) {
		styled = styledText(original, values);
	}
	const Element &e = hasStyle ? styled : original;
	QRectF area = e.rect;
	if (e.kind == Element::Text && !e.ticker.on) // a ticker stays inside its box
		area = area.united(textPath(e, valueOf(e, values, ".Text", e.text)).boundingRect());
	area = transformOf(e).mapRect(area).adjusted(-e.strokeWidth, -e.strokeWidth, e.strokeWidth, e.strokeWidth);
	if (e.shadow.enabled) {
		const double m = std::ceil(e.shadow.blur * 2.0) + 2.0;
		area = area.united(area.translated(e.shadow.offset).adjusted(-m, -m, m, m));
	}
	return area.adjusted(-2, -2, 2, 2);
}

QImage drawLeaves(const Document &doc, const QHash<QString, QString> &values, const std::vector<const Leaf *> &leaves,
		  const QRect &area)
{
	QImage image(area.size().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
	p.translate(-area.topLeft());
	for (const Leaf *leaf : leaves) {
		p.save();
		if (!leaf->clip.isEmpty())
			p.setClipRect(leaf->clip);
		p.setOpacity(leaf->opacity);
		drawElement(p, doc, *leaf->element, values);
		p.restore();
	}
	return image;
}

} // namespace

QVector<Sprite> sprites(const Document &doc, const QHash<QString, QString> &values, const QSet<QString> &animated,
			const QVector<Sprite> *previous, const QSet<QString> &dirty)
{
	std::vector<Leaf> leaves;
	flatten(doc.elements, animated, QRectF(), 1.0, QString(), &leaves);
	const QRect canvas(QPoint(0, 0), doc.size);
	QVector<Sprite> out;
	size_t i = 0;
	int part = 0;
	while (i < leaves.size()) {
		const int currentPart = part++;
		// A run: the leaves of one animated object, or still leaves up to the next animated one.
		const QString object = leaves[i].object;
		std::vector<const Leaf *> run;
		QRectF area, box;
		double depth = 0.0;
		bool changed = !previous;
		for (; i < leaves.size() && leaves[i].object == object; i++) {
			const Leaf &leaf = leaves[i];
			const Element &e = *leaf.element;
			changed = changed || dirty.contains(e.name + QStringLiteral(".Text")) ||
				  dirty.contains(e.name + QStringLiteral(".Source")) ||
				  dirty.contains(e.name + QStringLiteral(".Style"));
			run.push_back(&leaf);
		}
		if (!changed) {
			auto old = std::find_if(previous->cbegin(), previous->cend(),
						[currentPart](const Sprite &s) { return s.part == currentPart; });
			if (old != previous->cend()) {
				out.push_back(*old);
			}
			continue; // also preserve an empty run
		}
		for (const Leaf *leaf : run) {
			QRectF painted = paintedArea(*leaf->element, values);
			if (!leaf->clip.isEmpty()) {
				painted = painted.intersected(leaf->clip);
			}
			area = area.united(painted);
			box = box.united(leaf->element->rect);
			if (leaf->element->cube) {
				depth = leaf->element->depth;
			}
		}
		// A ticker on its own: a strip of its text, moved across its box while shown.
		if (run.size() == 1 && !object.isEmpty() && run.front()->element->ticker.on &&
		    run.front()->element->kind == Element::Text) {
			Sprite s = tickerSprite(doc, values, *run.front()->element);
			s.object = object;
			s.part = currentPart;
			out.push_back(s);
			continue;
		}
		const QRect pixels = area.toAlignedRect().intersected(canvas);
		if (pixels.isEmpty())
			continue;
		out.push_back({object, drawLeaves(doc, values, run, pixels), pixels.topLeft(), box, depth});
		out.back().part = currentPart;
	}
	return out;
}

QImage drawOne(const Document &doc, const QHash<QString, QString> &values, const Element &e, const QRect &area)
{
	QImage image(area.size().expandedTo(QSize(1, 1)), QImage::Format_ARGB32_Premultiplied);
	image.fill(Qt::transparent);
	QPainter p(&image);
	p.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform | QPainter::TextAntialiasing);
	p.translate(-area.topLeft());
	drawElement(p, doc, e, values);
	return image;
}

QImage spriteImage(const Document &doc, const QHash<QString, QString> &values, const QString &object, double shift,
		   const QRect &area)
{
	std::vector<Leaf> leaves;
	flatten(doc.elements, {object}, QRectF(), 1.0, QString(), &leaves);
	std::vector<const Leaf *> run;
	for (const Leaf &leaf : leaves)
		if (leaf.object == object)
			run.push_back(&leaf);
	fillShift = shift;
	QImage image = drawLeaves(doc, values, run, area);
	fillShift = 0.0;
	return image;
}

} // namespace Title
