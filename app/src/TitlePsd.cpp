#include "Title.hpp"
#include "TitlePsd.hpp"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QPainter>
#include <QSet>
#include <QtMath>

#include <util/base.h>

#include <algorithm>
#include <cmath>
#include <functional>

// Photoshop files (.psd, .psb) opened as titles (docs/14). Our own reader of the published
// format: every layer becomes an element of the title in its place. Text layers become text that can
// be edited (and bound to data), with their font, size, colour, shadow and stroke; picture layers
// become pictures with their effects drawn in; groups stay groups.
namespace Title {

using namespace TitlePsd;

namespace {

struct Reader {
	const uchar *p = nullptr;
	qint64 size = 0, pos = 0;
	bool ok = true, psb = false;

	bool need(qint64 n)
	{
		if (n < 0 || pos + n > size) {
			ok = false;
			return false;
		}
		return true;
	}
	quint64 big(int n)
	{
		if (!need(n))
			return 0;
		quint64 v = 0;
		for (int i = 0; i < n; i++)
			v = (v << 8) | p[pos + i];
		pos += n;
		return v;
	}
	quint8 u8() { return quint8(big(1)); }
	quint16 u16() { return quint16(big(2)); }
	quint32 u32() { return quint32(big(4)); }
	qint16 i16() { return qint16(u16()); }
	qint32 i32() { return qint32(u32()); }
	qint64 i64() { return qint64(big(8)); }
	quint64 length() { return psb ? big(8) : big(4); } // section lengths: 8 bytes in a .psb
	double f64()
	{
		const quint64 bits = big(8);
		double d;
		memcpy(&d, &bits, sizeof d);
		return d;
	}
	QByteArray bytes(qint64 n)
	{
		if (!need(n))
			return {};
		QByteArray b(reinterpret_cast<const char *>(p + pos), int(n));
		pos += n;
		return b;
	}
	void skip(qint64 n)
	{
		if (need(n))
			pos += n;
	}
	QString unicode()
	{
		const quint32 n = u32();
		if (!need(qint64(n) * 2))
			return {};
		QString s;
		s.reserve(int(n));
		for (quint32 i = 0; i < n; i++)
			s.append(QChar(u16()));
		while (s.endsWith(QChar(0)))
			s.chop(1);
		return s;
	}
	QString key()
	{
		const quint32 n = u32();
		return QString::fromLatin1(bytes(n ? n : 4));
	}
};

// ---------------------------------------------------------------------------
// Action descriptors (text and effects settings)

QVariantMap descriptor(Reader &r, int depth = 0);

QVariant item(Reader &r, const QByteArray &type, int depth)
{
	if (!r.ok || depth > 32) {
		r.ok = false;
		return {};
	}
	if (type == "Objc" || type == "GlbO")
		return descriptor(r, depth + 1);
	if (type == "VlLs") {
		QVariantList list;
		const quint32 n = r.u32();
		for (quint32 i = 0; i < n && r.ok; i++)
			list.push_back(item(r, r.bytes(4), depth + 1));
		return list;
	}
	if (type == "doub")
		return r.f64();
	if (type == "UntF") {
		r.skip(4); // unit (#Pxl, #Prc, #Ang, #Pnt...)
		return r.f64();
	}
	if (type == "UnFl") {
		r.skip(4);
		QVariantList list;
		const quint32 n = r.u32();
		for (quint32 i = 0; i < n && r.ok; i++)
			list.push_back(r.f64());
		return list;
	}
	if (type == "TEXT")
		return r.unicode();
	if (type == "enum") {
		r.key();
		return r.key();
	}
	if (type == "long")
		return r.i32();
	if (type == "comp")
		return r.i64();
	if (type == "bool")
		return r.u8() != 0;
	if (type == "type" || type == "GlbC") {
		r.unicode();
		return r.key();
	}
	if (type == "alis" || type == "tdta" || type == "Pth ")
		return r.bytes(r.u32());
	if (type == "ObAr") {
		r.u32();
		return descriptor(r, depth + 1);
	}
	if (type == "obj ") {
		const quint32 n = r.u32();
		for (quint32 i = 0; i < n && r.ok; i++) {
			const QByteArray kind = r.bytes(4);
			if (kind == "prop") {
				r.unicode();
				r.key();
				r.key();
			} else if (kind == "Clss") {
				r.unicode();
				r.key();
			} else if (kind == "Enmr") {
				r.unicode();
				r.key();
				r.key();
				r.key();
			} else if (kind == "rele") {
				r.unicode();
				r.key();
				r.u32();
			} else if (kind == "Idnt" || kind == "indx") {
				r.u32();
			} else if (kind == "name") {
				r.unicode();
				r.key();
				r.unicode();
			} else {
				r.ok = false;
			}
		}
		return {};
	}
	r.ok = false; // unknown: the rest cannot be read
	return {};
}

QVariantMap descriptor(Reader &r, int depth)
{
	QVariantMap map;
	r.unicode(); // class name
	r.key();     // class id
	const quint32 n = r.u32();
	for (quint32 i = 0; i < n && r.ok; i++) {
		const QString k = r.key();
		map.insert(k, item(r, r.bytes(4), depth));
	}
	return map;
}

QVariant path(const QVariant &root, std::initializer_list<const char *> keys)
{
	QVariant v = root;
	for (const char *k : keys) {
		bool isIndex = false;
		const int index = QByteArray(k).toInt(&isIndex);
		if (isIndex)
			v = v.toList().value(index);
		else
			v = v.toMap().value(QLatin1String(k));
	}
	return v;
}

// ---------------------------------------------------------------------------
// Layers

struct Channel {
	int id = 0;
	quint64 length = 0;
	QByteArray data; // decoded, one byte per pixel
};

struct Layer {
	QRect rect;
	QVector<Channel> channels;
	QByteArray blend;
	int opacity = 255;
	bool clipping = false;
	bool hidden = false;
	QString name;
	QRect maskRect;
	int maskDefault = 255;
	bool hasMask = false;
	int section = 0; // 1/2 group (open / closed), 3 the end of a group (in file order, its start)
	int fillOpacity = 255;
	bool hasText = false;
	double transform[6] = {1, 0, 0, 1, 0, 0};
	QVariantMap text;
	QVariantMap fx;
	QImage image; // ARGB32, not premultiplied
};

bool decodeChannel(Reader &r, quint64 length, int width, int height, int depth, QByteArray *out)
{
	const qint64 end = r.pos + qint64(length);
	if (length < 2 || !r.need(qint64(length)))
		return false;
	const int compression = r.u16();
	const int sampleBytes = depth / 8;
	const qint64 rowBytes = qint64(width) * sampleBytes;
	QByteArray raw;
	if (width <= 0 || height <= 0) {
		r.pos = end;
		return true;
	}
	if (compression == 0) {
		raw = r.bytes(rowBytes * height);
	} else if (compression == 1) {
		QVector<quint32> counts(height);
		for (int y = 0; y < height; y++)
			counts[y] = r.psb ? r.u32() : r.u16();
		raw.resize(rowBytes * height);
		char *dst = raw.data();
		for (int y = 0; y < height && r.ok; y++) {
			const qint64 rowEnd = r.pos + counts[y];
			qint64 written = 0;
			while (r.pos < rowEnd && r.ok && written < rowBytes) {
				const int n = qint8(r.u8());
				if (n >= 0) {
					const qint64 count = std::min<qint64>(n + 1, rowBytes - written);
					const QByteArray lit = r.bytes(n + 1);
					memcpy(dst + y * rowBytes + written, lit.constData(), size_t(count));
					written += count;
				} else if (n != -128) {
					const char v = char(r.u8());
					const qint64 count = std::min<qint64>(1 - n, rowBytes - written);
					memset(dst + y * rowBytes + written, v, size_t(count));
					written += count;
				}
			}
			r.pos = rowEnd;
		}
	} else if (compression == 2 || compression == 3) {
		QByteArray z = r.bytes(qint64(length) - 2);
		const quint32 expected = quint32(rowBytes * height);
		z.prepend(char(expected & 0xFF));
		z.prepend(char((expected >> 8) & 0xFF));
		z.prepend(char((expected >> 16) & 0xFF));
		z.prepend(char((expected >> 24) & 0xFF));
		raw = qUncompress(z);
		if (raw.size() != qsizetype(expected))
			return false;
		if (compression == 3) { // prediction: each sample is the difference from the one on its left
			for (int y = 0; y < height; y++) {
				uchar *row = reinterpret_cast<uchar *>(raw.data()) + y * rowBytes;
				if (sampleBytes == 1) {
					for (int x = 1; x < width; x++)
						row[x] = uchar(row[x] + row[x - 1]);
				} else if (sampleBytes == 2) {
					for (int x = 1; x < width; x++) {
						const quint16 prev = quint16((row[(x - 1) * 2] << 8) | row[(x - 1) * 2 + 1]);
						const quint16 cur = quint16((row[x * 2] << 8) | row[x * 2 + 1]);
						const quint16 v = quint16(prev + cur);
						row[x * 2] = uchar(v >> 8);
						row[x * 2 + 1] = uchar(v);
					}
				}
			}
		}
	} else {
		return false;
	}
	r.pos = end;
	if (raw.size() < rowBytes * height)
		return false;
	if (sampleBytes == 1) {
		*out = raw;
	} else { // 16 bits: the high byte
		out->resize(qsizetype(width) * height);
		for (qint64 i = 0; i < qint64(width) * height; i++)
			(*out)[i] = raw[i * sampleBytes];
	}
	return true;
}

// The layer's channels into one picture (and its mask applied to the alpha).
QImage picture(const Layer &l, int mode)
{
	const int w = l.rect.width(), h = l.rect.height();
	if (w <= 0 || h <= 0)
		return {};
	auto plane = [&](int id) -> const QByteArray * {
		for (const Channel &c : l.channels)
			if (c.id == id && !c.data.isEmpty())
				return &c.data;
		return nullptr;
	};
	const QByteArray *c0 = plane(0), *c1 = plane(1), *c2 = plane(2), *c3 = plane(3), *alpha = plane(-1), *mask = plane(-2);
	if (!c0)
		return {};
	QImage image(w, h, QImage::Format_ARGB32);
	for (int y = 0; y < h; y++) {
		QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
		for (int x = 0; x < w; x++) {
			const int i = y * w + x;
			auto at = [&](const QByteArray *b, int fallback) { return b && i < b->size() ? uchar((*b)[i]) : fallback; };
			int r, g, b;
			if (mode == 1 || mode == 8) { // grayscale, duotone
				r = g = b = at(c0, 0);
			} else if (mode == 4) { // CMYK, stored as 255 = no ink
				const int k = at(c3, 255);
				r = at(c0, 255) * k / 255;
				g = at(c1, 255) * k / 255;
				b = at(c2, 255) * k / 255;
			} else {
				r = at(c0, 0);
				g = at(c1, 0);
				b = at(c2, 0);
			}
			int a = at(alpha, 255);
			if (mask) {
				const QPoint pt(l.rect.left() + x, l.rect.top() + y);
				int m = l.maskDefault;
				if (l.maskRect.contains(pt)) {
					const int mi = (pt.y() - l.maskRect.top()) * l.maskRect.width() + (pt.x() - l.maskRect.left());
					if (mi < mask->size())
						m = uchar((*mask)[mi]);
				}
				a = a * m / 255;
			}
			line[x] = qRgba(r, g, b, a);
		}
	}
	return image;
}

bool readLayerInfo(Reader &r, quint64 length, int depth, int mode, QVector<Layer> *layers)
{
	const qint64 end = r.pos + qint64(length);
	if (length == 0)
		return true;
	const int count = std::abs(int(r.i16()));
	for (int i = 0; i < count && r.ok; i++) {
		Layer l;
		const int top = r.i32(), left = r.i32(), bottom = r.i32(), right = r.i32();
		l.rect = QRect(QPoint(left, top), QPoint(right - 1, bottom - 1));
		const int channels = r.u16();
		for (int c = 0; c < channels && r.ok; c++) {
			Channel ch;
			ch.id = r.i16();
			ch.length = r.length();
			l.channels.push_back(ch);
		}
		r.skip(4); // 8BIM
		l.blend = r.bytes(4);
		l.opacity = r.u8();
		l.clipping = r.u8() != 0;
		const int flags = r.u8();
		l.hidden = flags & 0x02;
		r.skip(1);
		const quint32 extra = r.u32();
		const qint64 extraEnd = r.pos + extra;
		// Layer mask
		const quint32 maskSize = r.u32();
		const qint64 maskEnd = r.pos + maskSize;
		if (maskSize >= 18) {
			const int mt = r.i32(), ml = r.i32(), mb = r.i32(), mr = r.i32();
			l.maskRect = QRect(QPoint(ml, mt), QPoint(mr - 1, mb - 1));
			l.maskDefault = r.u8();
			const int maskFlags = r.u8();
			l.hasMask = !(maskFlags & 0x02); // bit 1: mask disabled
		}
		r.pos = maskEnd;
		r.skip(r.u32()); // blending ranges
		const int nameLength = r.u8();
		l.name = QString::fromLocal8Bit(r.bytes(nameLength));
		r.skip((4 - ((nameLength + 1) % 4)) % 4);
		// Additional information
		while (r.ok && r.pos + 12 <= extraEnd) {
			const QByteArray sig = r.bytes(4);
			if (sig != "8BIM" && sig != "8B64")
				break;
			const QByteArray key = r.bytes(4);
			static const QSet<QByteArray> longKeys = {"LMsk", "Lr16", "Lr32", "Layr", "Mt16", "Mt32", "Mtrn",
								  "Alph", "FMsk", "lnk2", "FEid", "FXid", "PxSD"};
			const quint64 len = (r.psb && longKeys.contains(key)) ? r.big(8) : r.u32();
			const qint64 blockEnd = r.pos + qint64(len);
			if (blockEnd > extraEnd) {
				r.pos = extraEnd;
				break;
			}
			if (key == "luni") {
				const QString n = r.unicode();
				if (!n.isEmpty())
					l.name = n;
			} else if (key == "lsct" || key == "lsdk") {
				l.section = int(r.u32());
			} else if (key == "iOpa") {
				l.fillOpacity = r.u8();
			} else if (key == "lfx2") {
				r.u32(); // effects version
				r.u32(); // descriptor version
				Reader sub = r;
				l.fx = descriptor(sub);
			} else if (key == "TySh") {
				r.u16(); // version
				for (double &t : l.transform)
					t = r.f64();
				r.u16(); // text version
				r.u32(); // descriptor version
				Reader sub = r;
				l.text = descriptor(sub);
				l.hasText = sub.ok && l.text.contains(QStringLiteral("Txt "));
			}
			r.pos = blockEnd;
		}
		r.pos = extraEnd;
		layers->push_back(l);
	}
	// The pixels, layer after layer, channel after channel.
	for (Layer &l : *layers) {
		for (Channel &c : l.channels) {
			if (!r.ok)
				break;
			const QRect area = c.id == -2 ? l.maskRect : c.id < -2 ? QRect() : l.rect;
			const qint64 start = r.pos;
			if (c.id < -2 || !decodeChannel(r, c.length, area.width(), area.height(), depth, &c.data))
				c.data.clear();
			r.pos = start + qint64(c.length);
		}
		if (!l.hasMask) // without a usable mask its plane is not applied
			for (Channel &c : l.channels)
				if (c.id == -2)
					c.data.clear();
		l.image = picture(l, mode);
		for (Channel &c : l.channels)
			c.data.clear();
	}
	if (r.ok)
		r.pos = end;
	return r.ok;
}

// The flattened picture at the end of the file (a file saved without layers).
QImage composite(Reader &r, int width, int height, int channels, int depth, int mode)
{
	const int compression = r.u16();
	const int sampleBytes = depth / 8;
	const qint64 rowBytes = qint64(width) * sampleBytes;
	const int planes = std::min(channels, 4);
	Layer l;
	l.rect = QRect(0, 0, width, height);
	QVector<quint32> counts;
	if (compression == 1)
		for (int i = 0; i < channels * height; i++)
			counts.push_back(r.psb ? r.u32() : r.u16());
	for (int c = 0; c < planes && r.ok; c++) {
		Channel ch;
		ch.id = (mode == 3 && c == 3) || (mode == 1 && c == 1) ? -1 : c;
		qint64 length;
		if (compression == 1) {
			length = 0;
			for (int y = 0; y < height; y++)
				length += counts[c * height + y];
			// decodeChannel reads the counts itself: hand it a copy with this plane's counts in front.
			QByteArray copy;
			for (int y = 0; y < height; y++) {
				const quint32 n = counts[c * height + y];
				if (r.psb)
					copy.append(char(n >> 24)).append(char(n >> 16));
				copy.append(char(n >> 8)).append(char(n));
			}
			QByteArray data = QByteArray(2, 0);
			data[1] = 1;
			data += copy + r.bytes(length);
			Reader sub;
			sub.p = reinterpret_cast<const uchar *>(data.constData());
			sub.size = data.size();
			sub.psb = r.psb;
			decodeChannel(sub, quint64(data.size()), width, height, depth, &ch.data);
		} else if (compression == 0) {
			QByteArray data = QByteArray(2, 0) + r.bytes(rowBytes * height);
			Reader sub;
			sub.p = reinterpret_cast<const uchar *>(data.constData());
			sub.size = data.size();
			decodeChannel(sub, quint64(data.size()), width, height, depth, &ch.data);
		} else {
			return {};
		}
		l.channels.push_back(ch);
	}
	return picture(l, mode);
}

// ---------------------------------------------------------------------------
// Fonts: Photoshop keeps the PostScript name ("Montserrat-ExtraBoldItalic", "ArialMT").

QString squash(QString s)
{
	s.remove(QLatin1Char(' '));
	s.remove(QLatin1Char('-'));
	s.remove(QLatin1Char('_'));
	return s.toLower();
}

void applyFont(Element &e, const QString &postscript, QStringList *missing)
{
	QString familyPart = postscript.section(QLatin1Char('-'), 0, 0);
	QString stylePart = postscript.section(QLatin1Char('-'), 1);
	for (const char *tail : {"PSMT", "MT", "PS"}) {
		if (familyPart.endsWith(QLatin1String(tail)) && familyPart.size() > int(strlen(tail)) + 2)
			familyPart.chop(int(strlen(tail)));
		if (stylePart.endsWith(QLatin1String(tail)))
			stylePart.chop(int(strlen(tail)));
	}
	const QStringList families = QFontDatabase::families();
	QString family;
	const QString wanted = squash(familyPart);
	for (const QString &f : families)
		if (squash(f) == wanted) {
			family = f;
			break;
		}
	if (family.isEmpty()) { // "OpenSansCondensed" when the family is "Open Sans" with a "Condensed" style
		for (const QString &f : families)
			if (!squash(f).isEmpty() && wanted.startsWith(squash(f)) && squash(f).size() > squash(family).size())
				family = f;
		if (!family.isEmpty())
			stylePart = familyPart.mid(squash(family).size()) + stylePart;
	}
	if (family.isEmpty()) {
		e.fontFamily = familyPart;
		if (missing && !missing->contains(postscript))
			missing->push_back(postscript);
	} else {
		e.fontFamily = family;
	}
	const QString style = squash(stylePart.isEmpty() ? QStringLiteral("Regular") : stylePart);
	if (!family.isEmpty())
		for (const QString &s : QFontDatabase::styles(family))
			if (squash(s) == style || (style == QLatin1String("regular") && squash(s) == QLatin1String("normal"))) {
				e.fontStyle = s;
				e.fontWeight = QFontDatabase::weight(family, s);
				e.italic = QFontDatabase::italic(family, s);
				return;
			}
	// Not installed under that style: weight and italic from the name.
	struct Word {
		const char *word;
		int weight;
	};
	static const Word words[] = {{"thin", 100},     {"hairline", 100}, {"extralight", 200}, {"ultralight", 200},
				     {"light", 300},    {"book", 400},     {"regular", 400},    {"medium", 500},
				     {"semibold", 600}, {"demibold", 600}, {"extrabold", 800},  {"ultrabold", 800},
				     {"black", 900},    {"heavy", 900},    {"bold", 700}};
	e.fontWeight = 400;
	for (const Word &w : words)
		if (style.contains(QLatin1String(w.word))) {
			e.fontWeight = w.weight;
			break;
		}
	e.italic = style.contains(QLatin1String("italic")) || style.contains(QLatin1String("oblique"));
}

// A text layer Photoshop draws with several styles (colours, fonts, sizes) or with a font this
// computer does not have: kept as its picture, so it looks as designed.
bool textAsPicture(const Layer &l, QStringList *missing)
{
	const QVariant engine = parseEngineData(l.text.value(QStringLiteral("EngineData")).toByteArray());
	const QVariantList runs = path(engine, {"EngineDict", "StyleRun", "RunArray"}).toList();
	const QString text = l.text.value(QStringLiteral("Txt ")).toString();
	const QVariantList lengths = path(engine, {"EngineDict", "StyleRun", "RunLengthArray"}).toList();
	QVariantMap first;
	for (int i = 0; i < runs.size(); i++) {
		// A run of only the closing line break does not count.
		if (i < lengths.size() && i == runs.size() - 1 && lengths[i].toInt() <= 1 && i > 0)
			break;
		const QVariantMap s = path(runs[i], {"StyleSheet", "StyleSheetData"}).toMap();
		const QVariantMap look{{QStringLiteral("Font"), s.value(QStringLiteral("Font"))},
				       {QStringLiteral("FontSize"), s.value(QStringLiteral("FontSize"))},
				       {QStringLiteral("FillColor"), s.value(QStringLiteral("FillColor"))}};
		if (i == 0)
			first = look;
		else if (look != first)
			return true;
	}
	const QVariantList fonts = path(engine, {"ResourceDict", "FontSet"}).toList();
	Element probe;
	QStringList none;
	applyFont(probe, path(fonts, {QByteArray::number(first.value(QStringLiteral("Font")).toInt()).constData(), "Name"}).toString(),
		  &none);
	if (!none.isEmpty()) {
		missing->append(none);
		return true;
	}
	Q_UNUSED(text);
	return false;
}

// A text layer as editable text.
Element textElement(const Layer &l, const Effects &fx, QStringList *missing)
{
	Element e;
	e.kind = Element::Text;
	QString text = l.text.value(QStringLiteral("Txt ")).toString();
	text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
	while (text.endsWith(QLatin1Char('\n')))
		text.chop(1);
	e.text = text;

	const double *t = l.transform;
	const double sx = std::hypot(t[0], t[1]), sy = std::hypot(t[2], t[3]);
	e.rotation = qRadiansToDegrees(std::atan2(t[1], t[0]));

	const QVariant engine = parseEngineData(l.text.value(QStringLiteral("EngineData")).toByteArray());
	const QVariantList fonts = path(engine, {"ResourceDict", "FontSet"}).toList();
	const QVariantMap style = path(engine, {"EngineDict", "StyleRun", "RunArray", "0", "StyleSheet", "StyleSheetData"}).toMap();
	const QVariantMap paragraph =
		path(engine, {"EngineDict", "ParagraphRun", "RunArray", "0", "ParagraphSheet", "Properties"}).toMap();
	const int shapeType = path(engine, {"EngineDict", "Rendered", "Shapes", "Children", "0", "ShapeType"}).toInt();

	const int fontIndex = style.value(QStringLiteral("Font")).toInt();
	applyFont(e, path(fonts, {QByteArray::number(fontIndex).constData(), "Name"}).toString(), missing);
	if (style.value(QStringLiteral("FauxBold")).toBool())
		e.fontWeight = std::max(e.fontWeight, 700);
	if (style.value(QStringLiteral("FauxItalic")).toBool())
		e.italic = true;
	e.uppercase = style.value(QStringLiteral("FontCaps")).toInt() == 2;
	e.fontSize = std::max(1.0, style.value(QStringLiteral("FontSize"), 40.0).toDouble() * sy);
	e.letterSpacing = style.value(QStringLiteral("Tracking")).toDouble() / 1000.0 * e.fontSize; // 1/1000 em
	const QVariantList values = path(style, {"FillColor", "Values"}).toList();
	QColor color = Qt::black;
	if (values.size() >= 4)
		color = QColor::fromRgbF(std::clamp(values[1].toDouble(), 0.0, 1.0), std::clamp(values[2].toDouble(), 0.0, 1.0),
					 std::clamp(values[3].toDouble(), 0.0, 1.0), std::clamp(values[0].toDouble(), 0.0, 1.0));
	if (fx.overlay.on)
		color = fx.overlay.color;
	color.setAlphaF(color.alphaF() * std::clamp(l.fillOpacity / 255.0, 0.0, 1.0));
	e.fill.kind = Brush::Solid;
	e.fill.color = color;

	const int justify = paragraph.value(QStringLiteral("Justification")).toInt();
	const Qt::Alignment h = justify == 1 ? Qt::AlignRight : justify == 2 ? Qt::AlignHCenter : Qt::AlignLeft;
	e.align = h | Qt::AlignTop;

	// The box in the text's own space (the anchor at 0,0; a point text's baseline at y = 0).
	const QVariantMap bounds = l.text.value(QStringLiteral("bounds")).toMap();
	double left = bounds.value(QStringLiteral("Left")).toDouble(), right = bounds.value(QStringLiteral("Rght")).toDouble();
	double top = bounds.value(QStringLiteral("Top ")).toDouble(), bottom = bounds.value(QStringLiteral("Btom")).toDouble();
	QFont font(e.fontFamily);
	font.setPixelSize(std::max(1, int(std::lround(e.fontSize))));
	font.setWeight(QFont::Weight(e.fontWeight));
	font.setItalic(e.italic);
	if (!e.fontStyle.isEmpty())
		font.setStyleName(e.fontStyle);
	if (e.letterSpacing != 0.0)
		font.setLetterSpacing(QFont::AbsoluteSpacing, e.letterSpacing);
	const QFontMetricsF metrics(font);
	const int lines = int(text.count(QLatin1Char('\n'))) + 1;
	if (shapeType == 1) { // paragraph text: its box, wrapping in it
		e.wrap = true;
	} else { // point text: a line from the anchor, never wrapping
		e.wrap = false;
		top = -metrics.ascent() / std::max(sy, 0.0001);
		bottom = top + metrics.height() * lines / std::max(sy, 0.0001);
		// Room either side for a font that comes out a little wider here.
		const double width = right - left;
		if (h == Qt::AlignLeft)
			right += width * 0.25;
		else if (h == Qt::AlignRight)
			left -= width * 0.25;
		else {
			left -= width * 0.125;
			right += width * 0.125;
		}
	}
	const QPointF centre((left + right) / 2.0, (top + bottom) / 2.0);
	const QPointF placed(t[0] * centre.x() + t[2] * centre.y() + t[4], t[1] * centre.x() + t[3] * centre.y() + t[5]);
	const QSizeF size((right - left) * sx, (bottom - top) * sy);
	e.rect = QRectF(placed - QPointF(size.width() / 2, size.height() / 2), size);

	// Photoshop's own drawing of the text (the layer's pixels) is where the letters really are: move
	// ours onto it. Fonts measure their lines a little differently from Photoshop's text engine.
	if (std::abs(e.rotation) < 0.01 && !e.wrap && !l.image.isNull()) {
		QRectF ink;
		double y = 0.0;
		for (QString line : text.split(QLatin1Char('\n'))) {
			if (e.uppercase)
				line = line.toUpper();
			const double width = metrics.horizontalAdvance(line);
			const double x = h == Qt::AlignHCenter ? (e.rect.width() - width) / 2.0 : h == Qt::AlignRight ? e.rect.width() - width : 0.0;
			const QRectF tight = metrics.tightBoundingRect(line).translated(e.rect.left() + x, e.rect.top() + y + metrics.ascent());
			if (!tight.isEmpty())
				ink = ink.isNull() ? tight : ink.united(tight);
			y += metrics.height();
		}
		const QRectF real = QRectF(l.rect);
		if (!ink.isNull()) {
			const double dx = h == Qt::AlignHCenter ? real.center().x() - ink.center().x()
					  : h == Qt::AlignRight  ? real.right() - ink.right()
								 : real.left() - ink.left();
			e.rect.translate(dx, real.center().y() - ink.center().y());
		}
	}

	if (fx.shadow.on) {
		e.shadow.enabled = true;
		e.shadow.color = fx.shadow.color;
		e.shadow.color.setAlphaF(fx.shadow.opacity);
		e.shadow.offset = fx.shadow.offset;
		e.shadow.blur = fx.shadow.size / 3.0;
	}
	if (fx.stroke.on) {
		e.stroke.kind = Brush::Solid;
		e.stroke.color = fx.stroke.color;
		e.stroke.color.setAlphaF(fx.stroke.opacity);
		e.strokeWidth = fx.stroke.size;
		e.strokeOutside = fx.stroke.position != 2;
	}
	// Gradients: Photoshop lays them over the letters' own extent (the layer's pixels).
	const QRectF ink = l.image.isNull() ? e.rect : QRectF(l.rect);
	auto gradientBrush = [&](const Gradient &g, const QRectF &box, double alpha, Brush *out) {
		out->kind = g.type == Gradient::Radial ? Brush::Radial : Brush::Linear;
		QGradientStops stops;
		g.linear(box, e.rect, &out->start, &out->end, &stops);
		out->stops.clear();
		for (const auto &s : stops) {
			QColor c = s.second;
			c.setAlphaF(c.alphaF() * alpha);
			out->stops.push_back({s.first, c});
		}
	};
	if (fx.gradientOverlay.on && !fx.overlay.on) // a colour overlay covers it
		gradientBrush(fx.gradientOverlay, ink, fx.gradientOverlay.opacity * std::clamp(l.fillOpacity / 255.0, 0.0, 1.0), &e.fill);
	if (fx.stroke.on && fx.stroke.gradient.on) {
		const double grow = fx.stroke.position == 1 ? 0.0 : fx.stroke.size;
		gradientBrush(fx.stroke.gradient, ink.adjusted(-grow, -grow, grow, grow), fx.stroke.opacity, &e.stroke);
	}
	return e;
}

QByteArray png(const QImage &image)
{
	QByteArray bytes;
	QBuffer buffer(&bytes);
	buffer.open(QIODevice::WriteOnly);
	image.save(&buffer, "PNG");
	return bytes;
}

QRectF boundsOf(const QVector<Element> &elements)
{
	QRectF r;
	for (const Element &e : elements) {
		QRectF b = e.rect;
		if (e.kind == Element::Text)
			b.adjust(-e.strokeWidth - e.shadow.blur * 3 - std::abs(e.shadow.offset.x()),
				 -e.strokeWidth - e.shadow.blur * 3 - std::abs(e.shadow.offset.y()),
				 e.strokeWidth + e.shadow.blur * 3 + std::abs(e.shadow.offset.x()),
				 e.strokeWidth + e.shadow.blur * 3 + std::abs(e.shadow.offset.y()));
		r = r.isNull() ? b : r.united(b);
	}
	return r;
}

} // namespace

bool isPsd(const QString &path)
{
	return path.endsWith(QLatin1String(".psd"), Qt::CaseInsensitive) || path.endsWith(QLatin1String(".psb"), Qt::CaseInsensitive);
}

bool loadPsd(const QString &path, Document *doc, QString *error)
{
	QFile file(path);
	if (!file.open(QIODevice::ReadOnly)) {
		*error = file.errorString();
		return false;
	}
	const QByteArray bytes = file.readAll();
	Reader r;
	r.p = reinterpret_cast<const uchar *>(bytes.constData());
	r.size = bytes.size();
	if (r.bytes(4) != "8BPS") {
		*error = QStringLiteral("not a Photoshop file");
		return false;
	}
	const int version = r.u16();
	if (version != 1 && version != 2) {
		*error = QStringLiteral("Photoshop file version %1 is not supported").arg(version);
		return false;
	}
	r.psb = version == 2;
	r.skip(6);
	const int channels = r.u16();
	const int height = int(r.u32()), width = int(r.u32());
	const int depth = r.u16(), mode = r.u16();
	if (depth != 8 && depth != 16) {
		*error = QStringLiteral("%1-bit Photoshop files are not supported (save it as 8 or 16 bits)").arg(depth);
		return false;
	}
	if (mode != 1 && mode != 3 && mode != 4 && mode != 8) {
		*error = QStringLiteral("this Photoshop colour mode is not supported (save it as RGB)");
		return false;
	}
	if (width <= 0 || height <= 0 || width > 30000 || height > 30000) {
		*error = QStringLiteral("picture size %1 x %2 is not supported").arg(width).arg(height);
		return false;
	}
	r.skip(r.u32()); // colour mode data
	// Image resources: the light angle the effects share (1037).
	double globalAngle = 120.0;
	{
		const quint32 length = r.u32();
		const qint64 end = r.pos + length;
		while (r.ok && r.pos + 12 <= end) {
			if (r.bytes(4) != "8BIM")
				break;
			const int id = r.u16();
			const int nameLength = r.u8();
			r.skip(nameLength + ((nameLength + 1) % 2));
			const quint32 size = r.u32();
			const qint64 next = r.pos + size + (size % 2);
			if (id == 1037 && size >= 4)
				globalAngle = r.i32();
			r.pos = next;
		}
		r.pos = end;
	}
	// Layers
	QVector<Layer> layers;
	{
		const quint64 length = r.length();
		const qint64 end = r.pos + qint64(length);
		if (length > 0) {
			const quint64 infoLength = r.length();
			const qint64 infoStart = r.pos;
			readLayerInfo(r, infoLength, depth, mode, &layers);
			r.pos = infoStart + qint64(infoLength);
			if (r.ok && r.pos + 4 <= end)
				r.skip(r.u32()); // global layer mask
			// 16-bit files keep their layers in a block here instead.
			while (r.ok && layers.isEmpty() && r.pos + 12 <= end) {
				const QByteArray sig = r.bytes(4);
				if (sig != "8BIM" && sig != "8B64")
					break;
				const QByteArray key = r.bytes(4);
				const bool wide = r.psb && (key == "Lr16" || key == "Lr32" || key == "Layr" || key == "LMsk");
				const quint64 len = wide ? r.big(8) : r.u32();
				const qint64 next = r.pos + qint64(len);
				if (key == "Lr16" || key == "Layr")
					readLayerInfo(r, len, depth, mode, &layers);
				r.pos = next;
				if (r.pos > end)
					break;
			}
		}
		r.ok = r.ok || !layers.isEmpty();
		r.pos = end;
	}

	doc->size = QSize(width, height);
	doc->elements.clear();
	doc->resources.clear();
	doc->guidesX.clear();
	doc->guidesY.clear();

	QStringList missingFonts;
	QSet<QString> usedNames;
	auto uniqueName = [&](QString name) {
		name = name.trimmed();
		if (name.isEmpty())
			name = QStringLiteral("Layer");
		QString candidate = name;
		for (int n = 2; usedNames.contains(candidate); n++)
			candidate = QStringLiteral("%1 %2").arg(name).arg(n);
		usedNames.insert(candidate);
		return candidate;
	};
	int pictures = 0;
	auto addPicture = [&](const QImage &image, QPoint origin, const QString &name) {
		const QString resource = QStringLiteral("psd-%1.png").arg(++pictures);
		doc->resources.insert(resource, png(image));
		Element e;
		e.kind = Element::Image;
		e.name = uniqueName(name);
		e.source = resource;
		e.stretch = true;
		e.rect = QRectF(origin, QSizeF(image.size()));
		return e;
	};

	// Bottom to top, as Photoshop stores them; a group's end marker comes before its layers, the
	// group itself after them.
	QVector<QVector<Element>> stack(1);
	struct Open {
		const Layer *clipBase = nullptr;
	};
	QVector<Open> bases(1);
	for (const Layer &l : layers) {
		if (l.section == 3) {
			stack.push_back({});
			bases.push_back({});
			continue;
		}
		if ((l.section == 1 || l.section == 2) && stack.size() > 1) {
			Element g;
			g.kind = Element::Group;
			g.name = uniqueName(l.name);
			g.visible = !l.hidden;
			g.opacity = l.opacity / 255.0;
			g.children = stack.takeLast();
			bases.removeLast();
			if (g.children.isEmpty())
				continue;
			g.rect = boundsOf(g.children).adjusted(-8, -8, 8, 8);
			stack.last().push_back(g);
			bases.last().clipBase = nullptr;
			continue;
		}
		const Effects fx = l.fx.isEmpty() ? Effects{} : effectsFrom(l.fx, globalAngle);
		if (!l.clipping)
			bases.last().clipBase = &l;
		Element e;
		if (l.hasText && (l.image.isNull() || !textAsPicture(l, &missingFonts))) {
			e = textElement(l, fx, &missingFonts);
			e.name = uniqueName(l.name);
		} else if (!l.image.isNull()) {
			QImage image = l.image;
			// A clipping layer shows only where the layer under it has pixels.
			const Layer *base = bases.last().clipBase;
			if (l.clipping && base && base != &l && !base->image.isNull()) {
				for (int y = 0; y < image.height(); y++) {
					QRgb *line = reinterpret_cast<QRgb *>(image.scanLine(y));
					for (int x = 0; x < image.width(); x++) {
						const QPoint pt = l.rect.topLeft() + QPoint(x, y) - base->rect.topLeft();
						const int a = base->image.rect().contains(pt) ? qAlpha(base->image.pixel(pt)) : 0;
						line[x] = qRgba(qRed(line[x]), qGreen(line[x]), qBlue(line[x]), qAlpha(line[x]) * a / 255);
					}
				}
			}
			QPoint origin = l.rect.topLeft();
			if (fx.any() || l.fillOpacity < 255)
				image = bake(image, &origin, fx, l.fillOpacity / 255.0);
			e = addPicture(image, origin, l.name);
		} else {
			continue; // adjustment layers and empty ones: nothing to draw
		}
		e.visible = !l.hidden;
		e.opacity = l.opacity / 255.0;
		stack.last().push_back(e);
	}
	while (stack.size() > 1) { // a group left open: its layers stay
		const QVector<Element> rest = stack.takeLast();
		stack.last() += rest;
	}
	doc->elements = stack.first();

	if (doc->elements.isEmpty()) { // no layers: the flattened picture
		const QImage flat = r.ok ? composite(r, width, height, channels, depth, mode) : QImage();
		if (flat.isNull()) {
			*error = QStringLiteral("could not read the layers of this Photoshop file");
			return false;
		}
		doc->elements.push_back(addPicture(flat, QPoint(0, 0), QStringLiteral("Background")));
	}
	if (!missingFonts.isEmpty())
		blog(LOG_WARNING, "[obsMix title] %s: fonts not installed (those texts come in as pictures): %s", qUtf8Printable(path),
		     qUtf8Printable(missingFonts.join(QStringLiteral(", "))));
	blog(LOG_INFO, "[obsMix title] opened %s: %dx%d, %d layers, %d pictures", qUtf8Printable(QFileInfo(path).fileName()),
	     width, height, int(layers.size()), pictures);
	return true;
}

} // namespace Title
