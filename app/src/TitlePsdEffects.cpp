#include "TitlePsd.hpp"

#include <QPainter>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

// Layer effects drawn into the layer's picture, and the text engine data (docs/14, PSD).
namespace TitlePsd {

namespace {

double number(const QVariant &v, double fallback = 0.0)
{
	bool ok = false;
	const double d = v.toDouble(&ok);
	return ok ? d : fallback;
}

QColor colorOf(const QVariant &v)
{
	const QVariantMap c = v.toMap();
	auto part = [&](const char *a, const char *b) {
		if (c.contains(QLatin1String(a)))
			return number(c.value(QLatin1String(a)));
		return number(c.value(QLatin1String(b))) * 255.0; // newer files: redFloat... 0..1
	};
	return QColor::fromRgbF(std::clamp(part("Rd  ", "redFloat") / 255.0, 0.0, 1.0),
				std::clamp(part("Grn ", "greenFloat") / 255.0, 0.0, 1.0),
				std::clamp(part("Bl  ", "blueFloat") / 255.0, 0.0, 1.0));
}

// One effect: the old single key ("DrSh") or the first enabled one of the newer list ("dropShadowMulti").
QVariantMap effect(const QVariantMap &fx, const char *single, const char *multi)
{
	const QVariantList list = fx.value(QLatin1String(multi)).toList();
	for (const QVariant &v : list)
		if (v.toMap().value(QStringLiteral("enab")).toBool())
			return v.toMap();
	return fx.value(QLatin1String(single)).toMap();
}

// Exact distance (Felzenszwalb) from every pixel to the nearest pixel where `inside` is true.
std::vector<float> distanceTo(const std::vector<uint8_t> &inside, int w, int h)
{
	const float far = 1e12f;
	std::vector<float> d(size_t(w) * h);
	for (size_t i = 0; i < d.size(); i++)
		d[i] = inside[i] ? 0.0f : far;
	auto pass = [](float *f, int n, int stride, std::vector<float> &out, std::vector<int> &v, std::vector<float> &z) {
		int k = 0;
		v[0] = 0;
		z[0] = -std::numeric_limits<float>::infinity();
		z[1] = std::numeric_limits<float>::infinity();
		for (int q = 1; q < n; q++) {
			float s;
			for (;;) {
				const int p = v[k];
				s = ((f[q * stride] + float(q) * q) - (f[p * stride] + float(p) * p)) / (2.0f * (q - p));
				if (s > z[k] || k == 0)
					break;
				k--;
			}
			if (s <= z[k] && k == 0) {
				v[0] = q;
				z[0] = -std::numeric_limits<float>::infinity();
				z[1] = std::numeric_limits<float>::infinity();
				continue;
			}
			k++;
			v[k] = q;
			z[k] = s;
			z[k + 1] = std::numeric_limits<float>::infinity();
		}
		k = 0;
		for (int q = 0; q < n; q++) {
			while (z[k + 1] < q)
				k++;
			const int p = v[k];
			out[q] = float(q - p) * (q - p) + f[p * stride];
		}
		for (int q = 0; q < n; q++)
			f[q * stride] = out[q];
	};
	const int n = std::max(w, h);
	std::vector<float> out(n);
	std::vector<int> v(n);
	std::vector<float> z(n + 1);
	for (int x = 0; x < w; x++)
		pass(d.data() + x, h, w, out, v, z);
	for (int y = 0; y < h; y++)
		pass(d.data() + size_t(y) * w, w, 1, out, v, z);
	for (float &x : d)
		x = std::sqrt(x);
	return d;
}

// Box blur of a single 8-bit plane, 3 passes (close to a gaussian of the given radius).
void blurPlane(std::vector<uint8_t> &a, int w, int h, int radius)
{
	if (radius < 1)
		return;
	std::vector<uint8_t> tmp(a.size());
	auto run = [&](const uint8_t *src, uint8_t *dst, int n, int stride) {
		int sum = 0;
		const int span = radius * 2 + 1;
		for (int i = -radius; i <= radius; i++)
			sum += src[std::clamp(i, 0, n - 1) * stride];
		for (int i = 0; i < n; i++) {
			dst[i * stride] = uint8_t(sum / span);
			sum += src[std::clamp(i + radius + 1, 0, n - 1) * stride] - src[std::clamp(i - radius, 0, n - 1) * stride];
		}
	};
	for (int pass = 0; pass < 3; pass++) {
		for (int y = 0; y < h; y++)
			run(a.data() + size_t(y) * w, tmp.data() + size_t(y) * w, w, 1);
		for (int x = 0; x < w; x++)
			run(tmp.data() + x, a.data() + x, h, w);
	}
}

// A plane of alpha as a coloured, premultiplied picture.
QImage tinted(const std::vector<uint8_t> &a, int w, int h, const QColor &color, double opacity)
{
	QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
	const int r = color.red(), g = color.green(), b = color.blue();
	for (int y = 0; y < h; y++) {
		QRgb *line = reinterpret_cast<QRgb *>(out.scanLine(y));
		for (int x = 0; x < w; x++) {
			const int alpha = int(std::lround(a[size_t(y) * w + x] * opacity));
			line[x] = qRgba(r * alpha / 255, g * alpha / 255, b * alpha / 255, alpha);
		}
	}
	return out;
}

// Photoshop's gradient ("Grad"): colour stops and transparency stops apart, each with a midpoint
// between it and the one before. Sampled into one list of stops.
Gradient gradientFrom(const QVariantMap &m)
{
	Gradient g;
	const QVariantMap grad = m.value(QStringLiteral("Grad")).toMap();
	struct Stop {
		double at, mid;
		QColor color;
		double alpha;
	};
	auto stopsOf = [](const QVariantList &list, bool colour) {
		std::vector<Stop> out;
		for (const QVariant &v : list) {
			const QVariantMap s = v.toMap();
			Stop st;
			st.at = number(s.value(QStringLiteral("Lctn"))) / 4096.0;
			st.mid = number(s.value(QStringLiteral("Mdpn")), 50.0) / 100.0;
			st.color = colour ? colorOf(s.value(QStringLiteral("Clr "))) : QColor();
			st.alpha = colour ? 1.0 : number(s.value(QStringLiteral("Opct")), 100.0) / 100.0;
			out.push_back(st);
		}
		std::stable_sort(out.begin(), out.end(), [](const Stop &a, const Stop &b) { return a.at < b.at; });
		return out;
	};
	const std::vector<Stop> colours = stopsOf(grad.value(QStringLiteral("Clrs")).toList(), true);
	std::vector<Stop> alphas = stopsOf(grad.value(QStringLiteral("Trns")).toList(), false);
	if (colours.empty())
		return g;
	if (alphas.empty())
		alphas.push_back({0.0, 0.5, {}, 1.0});
	// Where p falls between two stops: 0..1 from the first to the second, bent by the midpoint.
	auto between = [](const std::vector<Stop> &s, double p, size_t *i, double *f) {
		if (p <= s.front().at) {
			*i = 0;
			*f = 0;
			return;
		}
		for (size_t k = 1; k < s.size(); k++)
			if (p <= s[k].at) {
				const double t = (p - s[k - 1].at) / std::max(1e-9, s[k].at - s[k - 1].at);
				const double mid = std::clamp(s[k].mid, 0.01, 0.99);
				*i = k - 1;
				*f = t < mid ? 0.5 * t / mid : 0.5 + 0.5 * (t - mid) / (1.0 - mid);
				return;
			}
		*i = s.size() - 1;
		*f = 0;
	};
	for (int k = 0; k <= 32; k++) {
		const double p = k / 32.0;
		size_t ci, i;
		double fc, fa;
		between(colours, p, &ci, &fc);
		between(alphas, p, &i, &fa);
		const QColor a = colours[ci].color, b = colours[std::min(ci + 1, colours.size() - 1)].color;
		const double alpha = alphas[i].alpha + (alphas[std::min(i + 1, alphas.size() - 1)].alpha - alphas[i].alpha) * fa;
		QColor c = QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * fc, a.greenF() + (b.greenF() - a.greenF()) * fc,
					    a.blueF() + (b.blueF() - a.blueF()) * fc, std::clamp(alpha, 0.0, 1.0));
		g.stops.push_back({p, c});
	}
	if (m.value(QStringLiteral("Rvrs")).toBool()) {
		QGradientStops reversed;
		for (auto it = g.stops.rbegin(); it != g.stops.rend(); ++it)
			reversed.push_back({1.0 - it->first, it->second});
		g.stops = reversed;
	}
	const QString type = m.value(QStringLiteral("Type")).toString();
	g.type = type.startsWith(QLatin1String("Rdl")) ? Gradient::Radial
		 : type.startsWith(QLatin1String("Angl")) ? Gradient::Angle
		 : type.startsWith(QLatin1String("Rflc")) ? Gradient::Reflected
		 : type.startsWith(QLatin1String("Dmnd")) ? Gradient::Diamond
							   : Gradient::Linear;
	g.angle = number(m.value(QStringLiteral("Angl")), 90.0);
	g.scale = number(m.value(QStringLiteral("Scl ")), 100.0) / 100.0;
	const QVariantMap offset = m.value(QStringLiteral("Ofst")).toMap();
	g.offset = QPointF(number(offset.value(QStringLiteral("Hrzn"))) / 100.0, number(offset.value(QStringLiteral("Vrtc"))) / 100.0);
	g.opacity = number(m.value(QStringLiteral("Opct")), 100.0) / 100.0;
	g.on = true;
	return g;
}

} // namespace

QGradient Gradient::over(const QRectF &box) const
{
	const QPointF centre = box.center() + QPointF(offset.x() * box.width(), offset.y() * box.height());
	const double a = qDegreesToRadians(angle);
	const QPointF dir(std::cos(a), -std::sin(a));
	// Photoshop stretches a linear gradient over the box along its angle.
	const double half = (std::abs(box.width() * dir.x()) + std::abs(box.height() * dir.y())) / 2.0 * scale;
	if (type == Radial) {
		QRadialGradient g(centre, std::max(1.0, std::hypot(box.width(), box.height()) / 2.0 * scale));
		g.setStops(stops);
		return g;
	}
	if (type == Angle) {
		QConicalGradient g(centre, angle); // counter-clockwise from the angle, as Photoshop's
		g.setStops(stops);
		return g;
	}
	if (type == Reflected) {
		QLinearGradient g(centre, centre + dir * half);
		g.setStops(stops);
		g.setSpread(QGradient::ReflectSpread);
		return g;
	}
	QLinearGradient g(centre - dir * half, centre + dir * half);
	g.setStops(stops);
	return g;
}

void Gradient::linear(const QRectF &box, const QRectF &element, QPointF *start, QPointF *end, QGradientStops *out) const
{
	const QPointF centre = box.center() + QPointF(offset.x() * box.width(), offset.y() * box.height());
	const double a = qDegreesToRadians(angle);
	const QPointF dir(std::cos(a), -std::sin(a));
	const double half = (std::abs(box.width() * dir.x()) + std::abs(box.height() * dir.y())) / 2.0 * scale;
	auto fraction = [&](QPointF p) {
		return QPointF((p.x() - element.left()) / std::max(1.0, element.width()), (p.y() - element.top()) / std::max(1.0, element.height()));
	};
	*start = fraction(centre - dir * half);
	*end = fraction(centre + dir * half);
	out->clear();
	if (type == Reflected) { // from the centre out to both ends: mirrored over the whole line
		for (auto it = stops.rbegin(); it != stops.rend(); ++it)
			out->push_back({0.5 - it->first / 2.0, it->second});
		for (const auto &s : stops)
			if (s.first > 0.0)
				out->push_back({0.5 + s.first / 2.0, s.second});
	} else {
		*out = stops;
	}
}

Effects effectsFrom(const QVariantMap &fx, double globalAngle)
{
	Effects e;
	if (fx.contains(QStringLiteral("masterFXSwitch")) && !fx.value(QStringLiteral("masterFXSwitch")).toBool())
		return e;
	auto angle = [&](const QVariantMap &m) {
		return m.value(QStringLiteral("uglg")).toBool() ? globalAngle : number(m.value(QStringLiteral("lagl")), globalAngle);
	};
	const QVariantMap shadow = effect(fx, "DrSh", "dropShadowMulti");
	if (shadow.value(QStringLiteral("enab")).toBool()) {
		e.shadow.on = true;
		e.shadow.color = colorOf(shadow.value(QStringLiteral("Clr ")));
		e.shadow.opacity = number(shadow.value(QStringLiteral("Opct")), 75.0) / 100.0;
		const double a = qDegreesToRadians(angle(shadow));
		const double distance = number(shadow.value(QStringLiteral("Dstn")));
		// The light comes from `a`: the shadow falls the other way (120° = up-left light, shadow down-right).
		e.shadow.offset = QPointF(-std::cos(a) * distance, std::sin(a) * distance);
		e.shadow.size = number(shadow.value(QStringLiteral("blur")));
		e.shadow.spread = number(shadow.value(QStringLiteral("Ckmt"))) / 100.0;
	}
	const QVariantMap glow = effect(fx, "OrGl", "outerGlowMulti");
	if (glow.value(QStringLiteral("enab")).toBool()) {
		e.glow.on = true;
		e.glow.color = colorOf(glow.value(QStringLiteral("Clr ")));
		e.glow.opacity = number(glow.value(QStringLiteral("Opct")), 75.0) / 100.0;
		e.glow.size = number(glow.value(QStringLiteral("blur")));
		e.glow.spread = number(glow.value(QStringLiteral("Ckmt"))) / 100.0;
	}
	const QVariantMap stroke = effect(fx, "FrFX", "frameFXMulti");
	if (stroke.value(QStringLiteral("enab")).toBool()) {
		e.stroke.on = true;
		e.stroke.color = colorOf(stroke.value(QStringLiteral("Clr ")));
		e.stroke.opacity = number(stroke.value(QStringLiteral("Opct")), 100.0) / 100.0;
		e.stroke.size = number(stroke.value(QStringLiteral("Sz  ")), 3.0);
		const QString style = stroke.value(QStringLiteral("Styl")).toString();
		e.stroke.position = style.startsWith(QLatin1String("InsF")) ? 1 : style.startsWith(QLatin1String("CtrF")) ? 2 : 0;
		if (stroke.value(QStringLiteral("PntT")).toString().startsWith(QLatin1String("GrFl"))) {
			e.stroke.gradient = gradientFrom(stroke);
			e.stroke.gradient.opacity = 1.0; // the stroke's own opacity applies
		}
	}
	const QVariantMap gradient = effect(fx, "GrFl", "gradientFillMulti");
	if (gradient.value(QStringLiteral("enab")).toBool())
		e.gradientOverlay = gradientFrom(gradient);
	const QVariantMap overlay = effect(fx, "SoFi", "solidFillMulti");
	if (overlay.value(QStringLiteral("enab")).toBool()) {
		e.overlay.on = true;
		e.overlay.color = colorOf(overlay.value(QStringLiteral("Clr ")));
		e.overlay.opacity = number(overlay.value(QStringLiteral("Opct")), 100.0) / 100.0;
	}
	return e;
}

QImage bake(const QImage &pixels, QPoint *origin, const Effects &fx, double fillOpacity)
{
	// Room around the layer for what the effects draw outside it.
	double room = 0.0;
	if (fx.shadow.on)
		room = std::max(room, fx.shadow.size * 1.5 + std::max(std::abs(fx.shadow.offset.x()), std::abs(fx.shadow.offset.y())));
	if (fx.glow.on)
		room = std::max(room, fx.glow.size * 1.5);
	if (fx.stroke.on)
		room = std::max(room, fx.stroke.size + 1.0);
	const int pad = int(std::ceil(room)) + 2;
	const int w = pixels.width() + pad * 2, h = pixels.height() + pad * 2;

	// The layer's own pixels, padded, premultiplied; their alpha apart (shape of the effects).
	QImage body(w, h, QImage::Format_ARGB32_Premultiplied);
	body.fill(Qt::transparent);
	{
		QPainter p(&body);
		p.drawImage(pad, pad, pixels);
	}
	std::vector<uint8_t> alpha(size_t(w) * h);
	for (int y = 0; y < h; y++) {
		const QRgb *line = reinterpret_cast<const QRgb *>(body.constScanLine(y));
		for (int x = 0; x < w; x++)
			alpha[size_t(y) * w + x] = uint8_t(qAlpha(line[x]));
	}
	const QRectF box(pad, pad, pixels.width(), pixels.height()); // the layer, in this picture
	if (fx.gradientOverlay.on) {
		QPainter p(&body);
		p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
		p.setOpacity(fx.gradientOverlay.opacity);
		p.fillRect(body.rect(), QBrush(fx.gradientOverlay.over(box)));
	}
	if (fx.overlay.on) {
		QPainter p(&body);
		p.setCompositionMode(QPainter::CompositionMode_SourceAtop);
		p.setOpacity(fx.overlay.opacity);
		p.fillRect(body.rect(), fx.overlay.color);
	}

	QImage out(w, h, QImage::Format_ARGB32_Premultiplied);
	out.fill(Qt::transparent);
	QPainter p(&out);
	auto under = [&](const Effects::Shadow &s, QPointF offset) {
		std::vector<uint8_t> a = alpha;
		if (s.spread > 0.0) // Spread: the shape grows into solid before the blur
			for (uint8_t &v : a)
				v = uint8_t(std::min(255.0, v / std::max(0.01, 1.0 - s.spread)));
		blurPlane(a, w, h, int(std::lround(s.size / 3.0)));
		p.drawImage(offset, tinted(a, w, h, s.color, s.opacity));
	};
	if (fx.glow.on)
		under(fx.glow, {});
	if (fx.shadow.on)
		under(fx.shadow, fx.shadow.offset);

	p.setOpacity(std::clamp(fillOpacity, 0.0, 1.0));
	p.drawImage(0, 0, body);
	p.setOpacity(1.0);

	if (fx.stroke.on && fx.stroke.size > 0.0) {
		std::vector<uint8_t> solid(alpha.size()), empty(alpha.size());
		for (size_t i = 0; i < alpha.size(); i++) {
			solid[i] = alpha[i] >= 128;
			empty[i] = !solid[i];
		}
		const std::vector<float> outside = distanceTo(solid, w, h); // how far outside the shape
		const std::vector<float> inside = distanceTo(empty, w, h);  // how far inside it
		const double size = fx.stroke.size;
		const double outer = fx.stroke.position == 0 ? size : fx.stroke.position == 2 ? size / 2.0 : 0.0;
		const double inner = fx.stroke.position == 1 ? size : fx.stroke.position == 2 ? size / 2.0 : 0.0;
		std::vector<uint8_t> ring(alpha.size());
		for (size_t i = 0; i < ring.size(); i++) {
			double cover;
			if (solid[i])
				cover = std::clamp(inner - inside[i] + 1.0, 0.0, 1.0);
			else
				cover = std::clamp(outer - outside[i] + 0.5, 0.0, 1.0);
			ring[i] = uint8_t(std::lround(cover * 255.0));
		}
		if (fx.stroke.gradient.on) {
			// The gradient over the stroke's own extent, kept only where the ring is.
			QImage paint(w, h, QImage::Format_ARGB32_Premultiplied);
			paint.fill(Qt::transparent);
			QPainter gp(&paint);
			gp.fillRect(paint.rect(), QBrush(fx.stroke.gradient.over(box.adjusted(-outer, -outer, outer, outer))));
			gp.setCompositionMode(QPainter::CompositionMode_DestinationIn);
			gp.drawImage(0, 0, tinted(ring, w, h, Qt::white, 1.0));
			gp.end();
			p.setOpacity(fx.stroke.opacity);
			p.drawImage(0, 0, paint);
			p.setOpacity(1.0);
		} else {
			p.drawImage(0, 0, tinted(ring, w, h, fx.stroke.color, fx.stroke.opacity));
		}
	}
	p.end();
	*origin -= QPoint(pad, pad);
	return out.convertToFormat(QImage::Format_ARGB32);
}

// ---------------------------------------------------------------------------
// Engine data: << /Key value ... >>, [ ... ], (string), /Name, numbers, true / false.

namespace {

struct EngineParser {
	const QByteArray &d;
	int i = 0;

	void space()
	{
		while (i < d.size() && (std::isspace(uchar(d[i])) || d[i] == 0))
			i++;
	}
	QVariant value(int depth = 0)
	{
		space();
		if (i >= d.size() || depth > 64)
			return {};
		const char c = d[i];
		if (c == '<' && i + 1 < d.size() && d[i + 1] == '<') {
			i += 2;
			QVariantMap map;
			for (;;) {
				space();
				if (i >= d.size())
					break;
				if (d[i] == '>' && i + 1 < d.size() && d[i + 1] == '>') {
					i += 2;
					break;
				}
				if (d[i] != '/') { // not a key: skip it
					i++;
					continue;
				}
				const QString key = name();
				map.insert(key, value(depth + 1));
			}
			return map;
		}
		if (c == '[') {
			i++;
			QVariantList list;
			for (;;) {
				space();
				if (i >= d.size())
					break;
				if (d[i] == ']') {
					i++;
					break;
				}
				const int before = i;
				list.push_back(value(depth + 1));
				if (i == before)
					i++;
			}
			return list;
		}
		if (c == '(')
			return string();
		if (c == '/')
			return name();
		int start = i;
		while (i < d.size() && !std::isspace(uchar(d[i])) && d[i] != ']' && d[i] != '>' && d[i] != '/' && d[i] != '[' &&
		       d[i] != '<' && d[i] != '(')
			i++;
		const QByteArray word = d.mid(start, i - start);
		if (word == "true")
			return true;
		if (word == "false")
			return false;
		bool ok = false;
		const double n = word.toDouble(&ok);
		return ok ? QVariant(n) : QVariant(QString::fromLatin1(word));
	}
	QString name()
	{
		i++; // '/'
		const int start = i;
		while (i < d.size() && !std::isspace(uchar(d[i])) && d[i] != '/' && d[i] != '[' && d[i] != '(' && d[i] != '<' &&
		       d[i] != ']' && d[i] != '>')
			i++;
		return QString::fromLatin1(d.mid(start, i - start));
	}
	QString string()
	{
		i++; // '('
		QByteArray raw;
		while (i < d.size() && d[i] != ')') {
			if (d[i] == '\\' && i + 1 < d.size()) {
				i++;
				const char e = d[i];
				raw.append(e == 'n' ? '\n' : e == 'r' ? '\r' : e == 't' ? '\t' : e);
			} else {
				raw.append(d[i]);
			}
			i++;
		}
		i++; // ')'
		if (raw.size() >= 2 && uchar(raw[0]) == 0xFE && uchar(raw[1]) == 0xFF) {
			QString s;
			for (int k = 2; k + 1 < raw.size(); k += 2)
				s.append(QChar(ushort((uchar(raw[k]) << 8) | uchar(raw[k + 1]))));
			return s;
		}
		return QString::fromLatin1(raw);
	}
};

} // namespace

QVariant parseEngineData(const QByteArray &data)
{
	EngineParser parser{data};
	return parser.value();
}

} // namespace TitlePsd
