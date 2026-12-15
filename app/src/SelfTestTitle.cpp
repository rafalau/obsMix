// --selftest: title animations (docs/14): obsMix's own animations (on each element: in, out, loop,
// change), GT's storyboards turned into them with the numbers measured, and a title
// really animating on Overlay 1.

#include "SelfTest.hpp"
#include <QCoreApplication>
#include <QJsonObject>
#include <QJsonArray>

#include "Engine.hpp"
#include "Title.hpp"
#include "TitleAnim.hpp"
#include "TitleEditor.hpp"
#include "TitleSource.hpp"

#include <QDir>
#include <QElapsedTimer>
#include <QTimer>
#include <QFile>
#include <QFontDatabase>
#include <QImage>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QJsonDocument>
#include <QStandardPaths>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {

// A bar with a headline, in the old format (version 1, GT's storyboards): the bar fades in (0.6 s)
// and out (0.4 s); its fill runs (FillOffset); the headline fades out and in when its text changes.
constexpr const char *AnimatedTitle = R"({"format":"obsmix-title","version":1,"width":1920,"height":1080,"elements":[
  {"type":"rectangle","name":"Bar","x":160,"y":880,"w":1600,"h":120,
   "fill":{"linear":[[0,"#ff3772a6"],[1,"#ff010a26"]],"from":[0,0],"to":[1,0]}},
  {"type":"text","name":"Headline","x":200,"y":890,"w":1300,"h":100,"text":"HEADLINE","font":"Arial","size":70,
   "fill":{"color":"#ffffffff"}},
  {"type":"rectangle","name":"Box","x":100,"y":100,"w":200,"h":100,"fill":{"color":"#ffff0000"}}],
 "storyboards":[
  {"type":"TransitionIn","animations":[{"type":"Fade","object":"Bar","duration":0.6},
                                       {"type":"Fly","object":"Box","duration":0.5},
                                       {"type":"Reveal","object":"Headline","direction":"Right"}]},
  {"type":"TransitionOut","animations":[{"type":"Fade","object":"Bar","duration":0.4}]},
  {"type":"Continuous","animations":[{"type":"FillOffset","object":"Bar"},
                                     {"type":"RotateContinuous","object":"Box","speed":0.25}]},
  {"type":"DataChangeOut","field":"Headline.Text","animations":[{"type":"Fade","object":"Headline","duration":0.3}]},
  {"type":"DataChangeIn","field":"Headline.Text","animations":[{"type":"Fade","object":"Headline","duration":0.3}]}]})";

// obsMix's own animations (version 2): a group whose name tag slides up 200 px, a logo that zooms
// in with "backOut" and pulses, a bar that grows to the left, a badge that turns 90 degrees in; the
// group fades out and in when the text inside it changes.
// Two tickers: "Pass" right to left at 300 px/s, and "Loop" continuous (gap 60) in a wide box.
constexpr const char *TickerTitle = R"({"format":"obsmix-title","version":2,"width":1920,"height":1080,"elements":[
  {"type":"text","name":"Pass","x":200,"y":300,"w":1500,"h":90,"text":"TICKER","size":60,"weight":700,
   "valign":"center","wrap":false,"shrink":false,"fill":{"color":"#ffffffff"},
   "ticker":{"direction":"left","speed":300,"mode":"pass","gap":0}},
  {"type":"text","name":"Loop","x":200,"y":600,"w":1500,"h":90,"text":"NEWS","size":60,"weight":700,
   "valign":"center","wrap":false,"shrink":false,"fill":{"color":"#ffffffff"},
   "ticker":{"direction":"left","speed":120,"mode":"continuous","gap":60}}]})";

constexpr const char *OwnTitle = R"({"format":"obsmix-title","version":2,"width":1920,"height":1080,"elements":[
  {"type":"group","name":"Tag","x":100,"y":800,"w":800,"h":200,
   "animations":{"changeOut":[{"effect":"fade","duration":0.2}],"changeIn":[{"effect":"fade","duration":0.2}]},
   "children":[
    {"type":"rectangle","name":"Plate","x":100,"y":800,"w":800,"h":200,"fill":{"color":"#ff112233"},
     "animations":{"in":[{"effect":"slide","direction":"down","amount":200,"duration":0.4,"easing":"cubicOut"},
                         {"effect":"fade","duration":0.4}],
                   "out":[{"effect":"wipe","direction":"left","duration":0.5}]}},
    {"type":"text","name":"Name","x":120,"y":820,"w":760,"h":160,"text":"NAME","fill":{"color":"#ffffffff"}}]},
  {"type":"rectangle","name":"Logo","x":1500,"y":100,"w":200,"h":200,"fill":{"color":"#ffff8800"},
   "animations":{"in":[{"effect":"zoom","duration":0.5,"easing":"backOut"}],"loop":[{"effect":"pulse","amount":0.1,"speed":1}]}},
  {"type":"rectangle","name":"Bar","x":0,"y":1000,"w":1920,"h":80,"fill":{"color":"#ff0000ff"},
   "animations":{"in":[{"effect":"grow","direction":"left","duration":1}]}},
  {"type":"rectangle","name":"Badge","x":50,"y":50,"w":100,"h":100,"fill":{"color":"#ff00ff00"},
   "animations":{"in":[{"effect":"rotate","amount":90,"duration":1}]}}]})";

// A price that changes on air: fades out (0.4 s) with its old value, then the new one fades in.
constexpr const char *PriceTitle = R"({"format":"obsmix-title","version":2,"width":1920,"height":1080,"elements":[
  {"type":"text","name":"Price","x":100,"y":400,"w":1720,"h":240,"text":"200","font":"Arial","size":150,
   "weight":700,"align":"left","valign":"center","wrap":false,"fill":{"color":"#ffffffff"},
   "animations":{"changeOut":[{"effect":"fade","duration":0.4}],"changeIn":[{"effect":"fade","duration":0.4}]}},
  {"type":"text","name":"Other","x":100,"y":820,"w":800,"h":120,"text":"AAA","font":"Arial","size":80,
   "align":"left","valign":"center","wrap":false,"fill":{"color":"#ffffffff"},
   "animations":{"changeOut":[{"effect":"fade","duration":0.4}],"changeIn":[{"effect":"fade","duration":0.4}]}}]})";

// Highest alpha in a part of the title (0-255).
int maxAlpha(const QImage &image, const QRect &area)
{
	int best = 0;
	for (int y = area.top(); y <= area.bottom(); y += 4)
		for (int x = area.left(); x <= area.right(); x += 4)
			best = std::max(best, qAlpha(image.pixel(x, y)));
	return best;
}

bool near(double a, double b, double tolerance = 0.01)
{
	return std::abs(a - b) <= tolerance;
}

// Alpha of the bar (the title alone, as it shows on Output).
int barAlpha(obs_source_t *source)
{
	const QImage image = SelfTest::render(source, 1920, 1080);
	return image.isNull() ? -1 : qAlpha(image.pixel(1720, 980)); // right end of the bar, no text there
}

} // namespace

void SelfTest::addTitleAnimationChecks()
{
	// Photoshop files (docs/14): a small .psd written here (a group holding two picture layers, one
	// half transparent, one hidden layer) opens as a group with two pictures in their places.
	add(0, [this] {
		QByteArray psd;
		auto u8 = [&](int v) { psd.append(char(v)); };
		auto u16 = [&](int v) { u8(v >> 8); u8(v); };
		auto u32 = [&](qint64 v) { u16(int(v >> 16)); u16(int(v & 0xFFFF)); };
		auto text = [&](const char *t) { psd.append(t); };
		struct L {
			QRect rect;
			QColor color;
			int section; // 0 picture, 1 group, 3 end of group
			QByteArray name;
			bool hidden;
			QByteArray fx;   // "lfx2" block
			QByteArray text; // "TySh" block
		};
		// Layer effects (an action descriptor): a red-to-blue Gradient Overlay and a 4 px outside
		// stroke filled with a green-to-yellow gradient, both left to right.
		QByteArray d;
		auto du32 = [&](quint32 v) {
			for (int s = 24; s >= 0; s -= 8)
				d.append(char(v >> s));
		};
		auto dkey = [&](const QByteArray &k) {
			du32(k.size() == 4 ? 0 : k.size());
			d.append(k);
		};
		auto ddouble = [&](double v) {
			quint64 bits;
			memcpy(&bits, &v, 8);
			for (int s = 56; s >= 0; s -= 8)
				d.append(char(bits >> s));
		};
		auto dobj = [&](int count) { // descriptor header: no class name, class "null"
			du32(0);
			dkey("null");
			du32(count);
		};
		auto unit = [&](const QByteArray &k, double v) {
			dkey(k);
			d.append("UntF#Prc");
			ddouble(v);
		};
		auto en = [&](const QByteArray &k, const QByteArray &v) {
			dkey(k);
			d.append("enum");
			dkey("type");
			dkey(v);
		};
		auto flag = [&](const QByteArray &k, bool v) {
			dkey(k);
			d.append("bool");
			d.append(char(v));
		};
		auto gradient = [&](QColor a, QColor b) {
			dkey("Grad");
			d.append("Objc");
			dobj(2);
			dkey("Clrs");
			d.append("VlLs");
			du32(2);
			for (const auto &[c, at] : {std::pair{a, 0}, std::pair{b, 4096}}) {
				d.append("Objc");
				dobj(3);
				dkey("Clr ");
				d.append("Objc");
				dobj(3);
				for (const auto &[k, v] : {std::pair{"Rd  ", c.red()}, std::pair{"Grn ", c.green()}, std::pair{"Bl  ", c.blue()}}) {
					dkey(k);
					d.append("doub");
					ddouble(v);
				}
				dkey("Lctn");
				d.append("long");
				du32(at);
				dkey("Mdpn");
				d.append("long");
				du32(50);
			}
			dkey("Trns");
			d.append("VlLs");
			du32(0);
			dkey("Angl");
			d.append("UntF#Ang");
			ddouble(0.0);
			en("Type", "Lnr ");
		};
		du32(0);  // effects version
		du32(16); // descriptor version
		dobj(3);
		flag("masterFXSwitch", true);
		dkey("GrFl");
		d.append("Objc");
		dobj(5);
		flag("enab", true);
		unit("Opct", 100);
		gradient(QColor(255, 0, 0), QColor(0, 0, 255));
		dkey("FrFX");
		d.append("Objc");
		dobj(8);
		flag("enab", true);
		en("Styl", "OutF");
		en("PntT", "GrFl");
		unit("Opct", 100);
		dkey("Sz  ");
		d.append("UntF#Pxl");
		ddouble(4.0);
		gradient(QColor(0, 255, 0), QColor(255, 255, 0));
		while (d.size() % 4)
			d.append(char(0));
		const QByteArray effects = d;
		// A text layer "WW" (Arial Bold 40 px, its baseline at 20,170) with the same effects.
		d.clear();
		d.append(char(0)).append(char(1)); // version
		for (double t : {1.0, 0.0, 0.0, 1.0, 20.0, 170.0})
			ddouble(t);
		d.append(char(0)).append(char(50)); // text version
		du32(16);
		dobj(3);
		dkey("Txt ");
		d.append("TEXT");
		du32(2);
		d.append(char(0)).append('W').append(char(0)).append('W');
		dkey("EngineData");
		d.append("tdta");
		const QByteArray engine = "<< /EngineDict << /StyleRun << /RunArray [ << /StyleSheet << /StyleSheetData << /Font 0 "
					  "/FontSize 40.0 /FillColor << /Type 1 /Values [ 1.0 1.0 1.0 1.0 ] >> >> >> >> ] >> >> "
					  "/ResourceDict << /FontSet [ << /Name (Arial-BoldMT) >> ] >> >>";
		du32(engine.size());
		d.append(engine);
		dkey("bounds");
		d.append("Objc");
		dobj(4);
		for (const auto &[k, v] : {std::pair{"Left", 0.0}, std::pair{"Top ", -36.0}, std::pair{"Rght", 75.0}, std::pair{"Btom", 9.0}}) {
			dkey(k);
			d.append("UntF#Pxl");
			ddouble(v);
		}
		while (d.size() % 4)
			d.append(char(0));
		const QByteArray textLayer = d;
		d = effects;
		const QVector<L> layers = {{{}, {}, 3, "</Group>", false, {}, {}},
					   {QRect(10, 20, 30, 40), QColor(255, 0, 0, 255), 0, "Red", false, {}, {}},
					   {QRect(50, 10, 20, 20), QColor(0, 0, 255, 128), 0, "Blue", false, {}, {}},
					   {QRect(80, 60, 10, 10), QColor(0, 255, 0, 255), 0, "Hidden", true, {}, {}},
					   {{}, {}, 1, "Group", false, {}, {}},
					   {QRect(100, 60, 40, 20), QColor(255, 255, 255, 255), 0, "Gradient", false, effects, {}},
					   {QRect(), QColor(), 0, "Lot", false, effects, textLayer}};
		text("8BPS");
		u16(1);
		psd.append(QByteArray(6, 0));
		u16(3);
		u32(200);
		u32(160);
		u16(8);
		u16(3);
		u32(0); // colour mode data
		u32(0); // image resources
		QByteArray info;
		{
			QByteArray keep;
			keep.swap(psd);
			u16(layers.size());
			for (const L &l : layers) {
				u32(l.rect.top());
				u32(l.rect.left());
				u32(l.rect.top() + l.rect.height());
				u32(l.rect.left() + l.rect.width());
				u16(4);
				for (int id : {-1, 0, 1, 2}) {
					u16(id & 0xFFFF);
					u32(2 + l.rect.width() * l.rect.height());
				}
				text("8BIMnorm");
				u8(255);
				u8(0);
				u8(l.hidden ? 2 : 0);
				u8(0);
				QByteArray name = QByteArray(1, char(l.name.size())) + l.name;
				while (name.size() % 4)
					name.append(char(0));
				const int extra = 8 + name.size() + (l.section ? 16 : 0) + (l.fx.isEmpty() ? 0 : 12 + int(l.fx.size())) +
						  (l.text.isEmpty() ? 0 : 12 + int(l.text.size()));
				u32(extra);
				u32(0);
				u32(0);
				psd.append(name);
				if (l.section) {
					text("8BIMlsct");
					u32(4);
					u32(l.section);
				}
				if (!l.fx.isEmpty()) {
					text("8BIMlfx2");
					u32(l.fx.size());
					psd.append(l.fx);
				}
				if (!l.text.isEmpty()) {
					text("8BIMTySh");
					u32(l.text.size());
					psd.append(l.text);
				}
			}
			for (const L &l : layers)
				for (int v : {l.color.alpha(), l.color.red(), l.color.green(), l.color.blue()}) {
					u16(0); // raw
					psd.append(QByteArray(l.rect.width() * l.rect.height(), char(v)));
				}
			info.swap(psd);
			psd.swap(keep);
		}
		u32(info.size() + 8);
		u32(info.size());
		psd.append(info);
		u32(0); // global layer mask
		u16(0); // the flattened picture (not read when there are layers)
		psd.append(QByteArray(160 * 200 * 3, char(0)));

		const QString file = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation)).filePath(QStringLiteral("obsmix-selftest.psd"));
		QFile out(file);
		const bool written = out.open(QIODevice::WriteOnly) && out.write(psd) == psd.size();
		out.close();
		Title::Document doc;
		QString error;
		const bool loaded = written && Title::load(file, &doc, &error);
		QFile::remove(file);
		const Title::Element *group = doc.elements.size() == 3 ? &doc.elements[0] : nullptr;
		const bool shape = group && group->kind == Title::Element::Group && group->name == QLatin1String("Group") &&
				   group->children.size() == 3 && group->children[0].rect == QRectF(10, 20, 30, 40) &&
				   group->children[1].rect == QRectF(50, 10, 20, 20) && !group->children[2].visible;
		const QImage img = loaded ? Title::render(doc, {}) : QImage();
		const QRgb red = img.isNull() ? 0 : img.pixel(25, 40), blue = img.isNull() ? 0 : img.pixel(60, 20),
			   hidden = img.isNull() ? 0 : img.pixel(85, 65);
		// The gradient layer: red at its left, blue at its right; its stroke green at the left, yellow at the right.
		const QRgb gLeft = img.isNull() ? 0 : img.pixel(102, 70), gRight = img.isNull() ? 0 : img.pixel(137, 70),
			   sLeft = img.isNull() ? 0 : img.pixel(97, 70), sRight = img.isNull() ? 0 : img.pixel(142, 70),
			   sTop = img.isNull() ? 0 : img.pixel(120, 58);
		const bool pixels = qRed(red) > 240 && qAlpha(red) == 255 && qBlue(blue) > 100 && qAlpha(blue) > 110 && qAlpha(blue) < 145 &&
				    qAlpha(hidden) == 0;
		const bool gradients = qRed(gLeft) > 200 && qBlue(gLeft) < 60 && qBlue(gRight) > 200 && qRed(gRight) < 60 &&
				       qGreen(sLeft) > 200 && qRed(sLeft) < 80 && qRed(sRight) > 200 && qGreen(sRight) > 200 && qAlpha(sTop) > 200;
		// The text: editable, filled red (left) to blue (right), its border green to yellow.
		const Title::Element *lot = doc.elements.size() == 3 ? &doc.elements[2] : nullptr;
		const bool textBrushes = lot && lot->kind == Title::Element::Text && lot->text == QLatin1String("WW") &&
					 lot->fill.kind == Title::Brush::Linear && lot->stroke.kind == Title::Brush::Linear &&
					 lot->fill.stops.size() > 2 && lot->fill.stops.front().color.red() > 200 &&
					 lot->fill.stops.back().color.blue() > 200 && lot->stroke.stops.front().color.green() > 200 &&
					 lot->stroke.stops.back().color.red() > 200 && lot->strokeWidth > 3.5;
		int fillLeft = -1, fillRight = -1;
		QRgb textLeft = 0, textRight = 0;
		for (int x = 0; x < 100 && !img.isNull(); x++)
			for (int y = 125; y < 180; y++) {
				const QRgb c = img.pixel(x, y);
				if (qAlpha(c) == 255 && qGreen(c) < 60 && (qRed(c) > 120 || qBlue(c) > 120)) { // the fill, not the border
					if (fillLeft < 0) {
						fillLeft = x;
						textLeft = c;
					}
					fillRight = x;
					textRight = c;
				}
			}
		const bool textPixels = fillLeft >= 0 && qRed(textLeft) > qBlue(textLeft) && qBlue(textRight) > qRed(textRight);
		check(QStringLiteral("titulo: PSD com degrade no preenchimento e na borda (Gradient Overlay, Stroke com degrade) em imagem e texto"),
		      loaded && gradients && textBrushes && textPixels,
		      QStringLiteral("text %6 (fill %7, stroke %8), letters x %9..%10 #%11 .. #%12; picture fill left #%1 right #%2; stroke left #%3 right #%4 top #%5")
			      .arg(gLeft, 8, 16, QLatin1Char('0'))
			      .arg(gRight, 8, 16, QLatin1Char('0'))
			      .arg(sLeft, 8, 16, QLatin1Char('0'))
			      .arg(sRight, 8, 16, QLatin1Char('0'))
			      .arg(sTop, 8, 16, QLatin1Char('0'))
			      .arg(textBrushes)
			      .arg(lot ? int(lot->fill.kind) : -1)
			      .arg(lot ? int(lot->stroke.kind) : -1)
			      .arg(fillLeft)
			      .arg(fillRight)
			      .arg(textLeft, 8, 16, QLatin1Char('0'))
			      .arg(textRight, 8, 16, QLatin1Char('0')));
		check(QStringLiteral("titulo: PSD abre com grupo, camadas no lugar, transparencia e camada escondida"), loaded && shape && pixels,
		      QStringLiteral("loaded %1 %2; %3 elements, group %4 with %5; red #%6 blue #%7 hidden #%8")
			      .arg(loaded)
			      .arg(error)
			      .arg(doc.elements.size())
			      .arg(group ? group->name : QString())
			      .arg(group ? group->children.size() : 0)
			      .arg(red, 8, 16, QLatin1Char('0'))
			      .arg(blue, 8, 16, QLatin1Char('0'))
			      .arg(hidden, 8, 16, QLatin1Char('0')));
	});
	// A border is outside the shape by default (Title Designer > Border > Outside); unchecked, it is
	// centred on the edge (half over the fill). A white box 200..400 with a 10 px red border.
	add(0, [this] {
		auto redAt = [](const QImage &img, int x) { return qRed(img.pixel(x, 150)) > 200 && qGreen(img.pixel(x, 150)) < 80; };
		auto drawn = [](bool outside) {
			QJsonObject box{{"type", "rectangle"}, {"name", "Box"}, {"x", 200}, {"y", 100}, {"w", 200}, {"h", 100},
					{"fill", QJsonObject{{"color", "#ffffffff"}}}, {"stroke", QJsonObject{{"color", "#ffff0000"}}},
					{"strokeWidth", 10}};
			if (!outside)
				box["strokeOutside"] = false;
			Title::Document doc;
			QString error;
			Title::fromJson(QJsonObject{{"format", "obsmix-title"}, {"version", 2}, {"width", 640}, {"height", 360},
						    {"elements", QJsonArray{box}}},
					&doc, &error);
			return Title::render(doc, {});
		};
		const QImage out = drawn(true), centred = drawn(false);
		// Outside: red from 190 to 200, white from 200 on. Centred: red from 195 to 205.
		const bool ok = !out.isNull() && redAt(out, 193) && !redAt(out, 203) && redAt(centred, 203) && !redAt(centred, 192);
		check(QStringLiteral("titulo: borda por fora (padrao) e centrada quando desmarcada"), ok,
		      QStringLiteral("outside: red at 193 %1, at 203 %2; centred: red at 203 %3, at 192 %4")
			      .arg(redAt(out, 193)).arg(redAt(out, 203)).arg(redAt(centred, 203)).arg(redAt(centred, 192)));
	});
	// Tickers (docs/14): the text runs across its box at its speed, and a continuous one repeats.
	struct TickerRun {
		Input *input = nullptr;
		QElapsedTimer clock;
		int firstEdge = -1;
		qint64 firstMs = 0;
	};
	auto tick = std::make_shared<TickerRun>();
	// The leftmost column with text in a band of the picture (-1: none).
	auto leftEdge = [](const QImage &image, int y0, int y1, int x0, int x1) {
		for (int x = x0; x < x1; x++)
			for (int y = y0; y < y1; y += 2)
				if (qAlpha(image.pixel(x, y)) > 128)
					return x;
		return -1;
	};
	add(0, [this, tick] {
		const QString file = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
					     .filePath(QStringLiteral("obsmix-selftest-ticker.obstitle"));
		QFile out(file);
		if (out.open(QIODevice::WriteOnly | QIODevice::Truncate))
			out.write(TickerTitle);
		out.close();
		tick->input = engine->addTitleInput(file);
		if (tick->input)
			engine->toggleOverlay(0, tick->input);
	});
	add(1500, [this, tick, leftEdge] {
		const QImage image = tick->input ? SelfTest::render(tick->input->source, 1920, 1080) : QImage();
		tick->clock.start();
		tick->firstEdge = image.isNull() ? -1 : leftEdge(image, 300, 390, 200, 1700);
	});
	add(1000, [this, tick, leftEdge] {
		const qint64 ms = tick->clock.elapsed();
		const QImage image = tick->input ? SelfTest::render(tick->input->source, 1920, 1080) : QImage();
		const int edge = image.isNull() ? -1 : leftEdge(image, 300, 390, 200, 1700);
		const double moved = tick->firstEdge >= 0 && edge >= 0 ? double(tick->firstEdge - edge) : 0.0;
		const double expected = 300.0 * double(ms) / 1000.0;
		// Continuous: text near both ends of its box at once (it repeats), nothing outside it.
		const bool nearStart = !image.isNull() && maxAlpha(image, QRect(200, 600, 260, 90)) > 200;
		const bool nearEnd = !image.isNull() && maxAlpha(image, QRect(1440, 600, 260, 90)) > 200;
		const bool outside = !image.isNull() && (maxAlpha(image, QRect(0, 600, 190, 90)) > 10 ||
							 maxAlpha(image, QRect(1710, 600, 210, 90)) > 10);
		check(QStringLiteral("título: ticker corre na velocidade e direção certas (pass) e repete (contínuo), só dentro da caixa"),
		      std::abs(moved - expected) < 40.0 && nearStart && nearEnd && !outside,
		      QStringLiteral("pass: left edge %1 -> %2 in %3 ms (moved %4 px, expected %5); continuous near start %6, near end %7, "
				     "outside the box %8")
			      .arg(tick->firstEdge)
			      .arg(edge)
			      .arg(ms)
			      .arg(moved, 0, 'f', 0)
			      .arg(expected, 0, 'f', 0)
			      .arg(nearStart)
			      .arg(nearEnd)
			      .arg(outside));
		if (tick->input) {
			engine->toggleOverlay(0, tick->input);
			engine->removeInput(tick->input);
		}
		tick->input = nullptr;
	});
	// The math, against measured references (docs/14).
	add(0, [this] {
		Title::Document doc;
		QString error;
		const bool loaded = Title::fromJson(QJsonDocument::fromJson(AnimatedTitle).object(), &doc, &error);
		const TitleAnim::Plan plan(doc);
		const QRectF box(100, 100, 200, 100);
		const TitleAnim::Pose fade = plan.pose(QStringLiteral("Bar"), QRectF(160, 880, 1600, 120), TitleAnim::Phase::In, 0.3, 0.0);
		const TitleAnim::Pose flyStart = plan.pose(QStringLiteral("Box"), box, TitleAnim::Phase::In, 0.0, 0.0);
		const TitleAnim::Pose flyHalf = plan.pose(QStringLiteral("Box"), box, TitleAnim::Phase::In, 0.25, 0.0);
		const TitleAnim::Pose reveal = plan.pose(QStringLiteral("Headline"), box, TitleAnim::Phase::In, 0.25, 0.0);
		const TitleAnim::Pose spin = plan.pose(QStringLiteral("Box"), box, TitleAnim::Phase::Still, 0.0, 1.0);
		const TitleAnim::Pose fill = plan.pose(QStringLiteral("Bar"), box, TitleAnim::Phase::Still, 0.0, 2.0);
		const TitleAnim::Pose out = plan.pose(QStringLiteral("Bar"), box, TitleAnim::Phase::Out, 0.1, 0.0);
		const TitleAnim::Pose outKept = plan.pose(QStringLiteral("Box"), box, TitleAnim::Phase::Out, 0.3, 0.0);
		bool old = false;
		const TitleAnim::Pose changeOut =
			plan.changePose(QStringLiteral("Headline"), box, QStringLiteral("Headline.Text"), 0.15, 0.0, &old);
		const bool oldFirst = old;
		const TitleAnim::Pose changeIn =
			plan.changePose(QStringLiteral("Headline"), box, QStringLiteral("Headline.Text"), 0.45, 0.0, &old);
		const bool ok = loaded && near(fade.opacity, 0.5) && near(flyStart.dx, -300.0) && near(flyHalf.dx, -150.0) &&
				near(reveal.left, 0.75) && near(spin.sx, 0.0) && near(fill.fillShift, 2.0) &&
				near(out.opacity, 0.75) && near(outKept.opacity, 1.0) && near(plan.inLength(), 1.0) &&
				near(plan.outLength(), 0.4) && oldFirst && near(changeOut.opacity, 0.5) && !old &&
				near(changeIn.opacity, 0.5) && near(TitleAnim::ease(QStringLiteral("cubicIn"), 0.5), 0.125);
		check(QStringLiteral("título: animações (Fade, Fly, Reveal, giro, fundo correndo, troca de texto)"),
		      ok,
		      QStringLiteral("loaded %1, fade %2, fly %3/%4, reveal %5, spin %6, fill %7, out %8/%9, lengths %10/%11, "
				     "change %12/%13")
			      .arg(loaded)
			      .arg(fade.opacity)
			      .arg(flyStart.dx)
			      .arg(flyHalf.dx)
			      .arg(reveal.left)
			      .arg(spin.sx)
			      .arg(fill.fillShift)
			      .arg(out.opacity)
			      .arg(outKept.opacity)
			      .arg(plan.inLength())
			      .arg(plan.outLength())
			      .arg(changeOut.opacity)
			      .arg(changeIn.opacity));
	});
	// obsMix's own animations, and the same after saving and reading the file again.
	add(0, [this] {
		Title::Document doc, again;
		QString error;
		const bool loaded = Title::fromJson(QJsonDocument::fromJson(OwnTitle).object(), &doc, &error);
		const bool reloaded = loaded && Title::fromJson(Title::toJson(doc), &again, &error);
		QStringList results;
		bool ok = loaded && reloaded;
		for (const Title::Document *d : {&doc, &again}) {
			const TitleAnim::Plan plan(*d);
			const QRectF plate(100, 800, 800, 200), logo(1500, 100, 200, 200), bar(0, 1000, 1920, 80);
			const TitleAnim::Pose slide = plan.pose(QStringLiteral("Plate"), plate, TitleAnim::Phase::In, 0.0, 0.0);
			const TitleAnim::Pose slideHalf = plan.pose(QStringLiteral("Plate"), plate, TitleAnim::Phase::In, 0.2, 0.0);
			const TitleAnim::Pose wipe = plan.pose(QStringLiteral("Plate"), plate, TitleAnim::Phase::Out, 0.25, 0.0);
			const TitleAnim::Pose zoom = plan.pose(QStringLiteral("Logo"), logo, TitleAnim::Phase::In, 0.3, 0.0);
			const TitleAnim::Pose pulse = plan.pose(QStringLiteral("Logo"), logo, TitleAnim::Phase::Still, 0.0, 0.5);
			const TitleAnim::Pose grow = plan.pose(QStringLiteral("Bar"), bar, TitleAnim::Phase::In, 0.5, 0.0);
			const TitleAnim::Pose turn = plan.pose(QStringLiteral("Badge"), bar, TitleAnim::Phase::In, 0.5, 0.0);
			bool old = false;
			const TitleAnim::Pose change =
				plan.changePose(QStringLiteral("Tag"), plate, QStringLiteral("Name.Text"), 0.1, 0.0, &old);
			// slide: 200 px below at the start, cubicOut at half time = 1 - 0.5^3 of the way (25 px left)
			ok = ok && near(slide.dy, 200.0) && near(slide.opacity, 0.0) && near(slideHalf.dy, 25.0) &&
			     near(wipe.left, 0.5) && zoom.sx > 1.0 && near(pulse.sx, 1.1) && near(grow.sx, 0.5) &&
			     near(grow.ax, 1.0) && near(turn.rotate, 45.0) && old && near(change.opacity, 0.5) &&
			     plan.hasChange(QStringLiteral("Name.Text")) && near(plan.inLength(), 1.0) && near(plan.outLength(), 0.5);
			results << QStringLiteral("slide %1/%2, wipe %3, zoom %4 (backOut overshoots), pulse %5, grow %6, turn %7, change %8")
					   .arg(slide.dy)
					   .arg(slideHalf.dy)
					   .arg(wipe.left)
					   .arg(zoom.sx, 0, 'f', 3)
					   .arg(pulse.sx)
					   .arg(grow.sx)
					   .arg(turn.rotate)
					   .arg(change.opacity);
		}
		check(QStringLiteral("título: animações próprias (slide, zoom, grow, wipe, rotate, pulse, troca no grupo), salvas e lidas de novo"),
		      ok, QStringLiteral("loaded %1, reloaded %2; %3").arg(loaded).arg(reloaded).arg(results.join(QStringLiteral(" | "))));
	});
	// A value change on air: the old value fades out first, and the new one is not seen until it
	// comes in (it used to flash before the fade). Sampled every frame: "200" -> "1200000000", the
	// right part of the line only has the new value.
	struct PriceRun {
		Input *input = nullptr;
		QTimer *sampler = nullptr;
		QElapsedTimer clock;
		std::vector<std::pair<qint64, int>> oldPart, newPart; // ms after the change, max alpha
	};
	auto run = std::make_shared<PriceRun>();
	add(0, [this, run] {
		const QString file = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
					     .filePath(QStringLiteral("obsmix-selftest-price.obstitle"));
		QFile out(file);
		if (out.open(QIODevice::WriteOnly | QIODevice::Truncate))
			out.write(PriceTitle);
		out.close();
		run->input = engine->addTitleInput(file);
	});
	add(1500, [this, run] {
		if (run->input)
			engine->toggleOverlay(0, run->input);
	});
	add(1500, [this, run] {
		if (!run->input)
			return;
		run->clock.start();
		engine->setTitleValues(run->input, {{QStringLiteral("Price.Text"), QStringLiteral("1200000000")}});
		run->sampler = new QTimer(this);
		run->sampler->setInterval(16);
		connect(run->sampler, &QTimer::timeout, this, [run] {
			const QImage image = SelfTest::render(run->input->source, 1920, 1080);
			if (image.isNull())
				return;
			const qint64 ms = run->clock.elapsed();
			run->oldPart.push_back({ms, maxAlpha(image, QRect(110, 420, 240, 200))});  // where "200" is
			run->newPart.push_back({ms, maxAlpha(image, QRect(900, 420, 800, 200))}); // only "1200000000"
		});
		run->sampler->start();
	});
	add(1300, [this, run] {
		if (run->sampler) {
			run->sampler->stop();
			run->sampler->deleteLater();
		}
		// Until the old value has faded out (0.4 s, less a frame of slack), nothing of the new one.
		int earlyNew = 0, oldMid = -1, newEnd = 0;
		qint64 firstNew = -1;
		for (const auto &[ms, a] : run->newPart) {
			if (ms < 370 && a > 10)
				earlyNew = std::max(earlyNew, a);
			if (a > 10 && firstNew < 0)
				firstNew = ms;
			newEnd = a;
		}
		for (const auto &[ms, a] : run->oldPart)
			if (ms >= 150 && ms <= 250 && oldMid < 0)
				oldMid = a;
		check(QStringLiteral("título: troca de valor sai com o antigo e só depois entra o novo"),
		      run->input && earlyNew == 0 && oldMid > 20 && oldMid < 240 && newEnd > 240,
		      QStringLiteral("new value first seen at %1 ms (max alpha %2 before 370 ms); old value alpha %3 at ~0.2 s; "
				     "new at the end %4; %5 samples")
			      .arg(firstNew)
			      .arg(earlyNew)
			      .arg(oldMid)
			      .arg(newEnd)
			      .arg(run->newPart.size()));
		if (run->input) {
			engine->toggleOverlay(0, run->input);
			engine->removeInput(run->input);
		}
	});
	// Two values of the same title changing 150 ms apart (the bid and the phone numbers' Auto Next):
	// each one must fade its own old value out. The second change used to take the "old" picture
	// of the first, which already had the new price in it: the new price showed before its effect.
	auto both = std::make_shared<PriceRun>();
	add(0, [this, both] {
		const QString file = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
					     .filePath(QStringLiteral("obsmix-selftest-price.obstitle"));
		both->input = engine->addTitleInput(file);
	});
	add(1500, [this, both] {
		if (both->input)
			engine->toggleOverlay(0, both->input);
	});
	add(1500, [this, both] {
		if (!both->input)
			return;
		both->clock.start();
		engine->setTitleValues(both->input, {{QStringLiteral("Price.Text"), QStringLiteral("1200000000")}});
		QTimer::singleShot(150, this, [this, both] {
			engine->setTitleValues(both->input, {{QStringLiteral("Other.Text"), QStringLiteral("BBB")}});
		});
		both->sampler = new QTimer(this);
		both->sampler->setInterval(16);
		connect(both->sampler, &QTimer::timeout, this, [both] {
			const QImage image = SelfTest::render(both->input->source, 1920, 1080);
			if (image.isNull())
				return;
			const qint64 ms = both->clock.elapsed();
			both->oldPart.push_back({ms, maxAlpha(image, QRect(110, 420, 240, 200))});
			both->newPart.push_back({ms, maxAlpha(image, QRect(900, 420, 800, 200))});
		});
		both->sampler->start();
	});
	add(1300, [this, both] {
		if (both->sampler) {
			both->sampler->stop();
			both->sampler->deleteLater();
		}
		int earlyNew = 0, newEnd = 0;
		for (const auto &[ms, a] : both->newPart) {
			if (ms < 370)
				earlyNew = std::max(earlyNew, a);
			newEnd = a;
		}
		check(QStringLiteral("título: duas trocas quase juntas, cada valor sai antes do novo entrar"),
		      both->input && earlyNew <= 10 && newEnd > 240,
		      QStringLiteral("new price alpha before 370 ms: max %1; at the end %2").arg(earlyNew).arg(newEnd));
		if (both->input) {
			engine->toggleOverlay(0, both->input);
			engine->removeInput(both->input);
		}
	});
	// The same change typed in the Title Editor with Live on (a key every 120 ms): the title must
	// keep the old value, whole, while typing, then play out -> in once with the whole new value
	// (it used to take each key: "9", "99"... showing half-typed values before the effect).
	struct TypeRun {
		Input *input = nullptr;
		TitleEditor *editor = nullptr;
		QTimer *sampler = nullptr;
		QElapsedTimer clock;
		std::vector<std::pair<qint64, int>> oldPart, newPart;
		qint64 typedAt = 0;
	};
	auto typing = std::make_shared<TypeRun>();
	add(0, [this, typing] {
		const QString file = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
					     .filePath(QStringLiteral("obsmix-selftest-price.obstitle"));
		typing->input = engine->addTitleInput(file);
	});
	add(1500, [this, typing] {
		if (typing->input)
			engine->toggleOverlay(0, typing->input);
	});
	add(1500, [this, typing] {
		if (!typing->input)
			return;
		typing->editor = new TitleEditor(engine, typing->input);
		typing->editor->show();
		typing->clock.start();
		typing->sampler = new QTimer(this);
		typing->sampler->setInterval(16);
		connect(typing->sampler, &QTimer::timeout, this, [typing] {
			const QImage image = SelfTest::render(typing->input->source, 1920, 1080);
			if (image.isNull())
				return;
			const qint64 ms = typing->clock.elapsed();
			typing->oldPart.push_back({ms, maxAlpha(image, QRect(110, 420, 240, 200))});
			typing->newPart.push_back({ms, maxAlpha(image, QRect(900, 420, 800, 200))});
		});
		typing->sampler->start();
		// Select all and type "1200000000" a key at a time.
		auto *edit = typing->editor->findChild<QPlainTextEdit *>();
		if (!edit)
			return;
		// The Price field (the title has two).
		if (auto *list = typing->editor->findChild<QListWidget *>())
			for (int r = 0; r < list->count(); r++)
				if (list->item(r)->text().contains(QLatin1String("Price")))
					list->setCurrentRow(r);
		edit->selectAll();
		const QString keys = QStringLiteral("1200000000");
		for (int i = 0; i < keys.size(); i++)
			QTimer::singleShot(120 * i, edit, [edit, typing, key = keys.mid(i, 1), last = i == keys.size() - 1] {
				edit->insertPlainText(key);
				if (last)
					typing->typedAt = typing->clock.elapsed();
			});
	});
	add(3000, [this, typing] {
		if (typing->sampler) {
			typing->sampler->stop();
			typing->sampler->deleteLater();
		}
		// While typing and the pause after it: the old value whole; nothing of the new one.
		int oldLowest = 255, earlyNew = 0, newEnd = 0;
		for (size_t i = 0; i < typing->oldPart.size(); i++) {
			const qint64 ms = typing->oldPart[i].first;
			if (ms < typing->typedAt + 500) {
				oldLowest = std::min(oldLowest, typing->oldPart[i].second);
				earlyNew = std::max(earlyNew, typing->newPart[i].second);
			}
			newEnd = typing->newPart[i].second;
		}
		check(QStringLiteral("título: digitar no Title Editor (Live) não mostra o valor pela metade"),
		      typing->input && typing->typedAt > 0 && oldLowest > 240 && earlyNew == 0 && newEnd > 240,
		      QStringLiteral("typed in %1 ms; until 0.5 s after: old value alpha >= %2, new value alpha <= %3; at the end new %4")
			      .arg(typing->typedAt)
			      .arg(oldLowest)
			      .arg(earlyNew)
			      .arg(newEnd));
		// Presets: click one, type, Save Preset: that one changes, the other stays.
		if (typing->editor && typing->input) {
			auto *edit = typing->editor->findChild<QPlainTextEdit *>();
			auto *list = typing->editor->findChild<QListWidget *>(QStringLiteral("presets"));
			auto *plus = typing->editor->findChild<QPushButton *>(QStringLiteral("addPreset"));
			QPushButton *save = nullptr;
			for (QPushButton *b : typing->editor->findChildren<QPushButton *>())
				if (b->text() == QLatin1String("Save Preset"))
					save = b;
			bool ok = edit && list && plus && save;
			QString detail = QStringLiteral("widgets missing");
			if (ok) {
				edit->setPlainText(QStringLiteral("First"));
				plus->click();
				edit->setPlainText(QStringLiteral("BBB"));
				plus->click();
				list->setCurrentRow(0);
				emit list->itemClicked(list->item(0));
				const bool recalled = edit->toPlainText() == QLatin1String("First") && !save->isEnabled();
				edit->setPlainText(QStringLiteral("CCC"));
				QCoreApplication::processEvents(); // the button follows the typing
				const bool offered = save->isEnabled();
				save->click();
				const bool kept = list->currentRow() == 0 && !save->isEnabled();
				list->setCurrentRow(1); // reached without a click: nothing to save in it
				const bool guarded = !save->isEnabled();
				const auto presets = engine->titlePresets(typing->input);
				ok = recalled && offered && kept && guarded && presets.size() == 2 &&
				     presets[0].values().contains(QStringLiteral("CCC")) &&
				     !presets[0].values().contains(QStringLiteral("First")) &&
				     presets[1].values().contains(QStringLiteral("BBB"));
				detail = QStringLiteral("recalled %1, save offered %2, still selected %3, other line safe %4, presets: %5")
						 .arg(recalled).arg(offered).arg(kept).arg(guarded)
						 .arg(list->item(0)->text() + QStringLiteral(" | ") + list->item(1)->text());
			}
			check(QStringLiteral("título: editar um preset no Title Editor (Save Preset)"), ok, detail);
		}
		if (typing->editor)
			typing->editor->deleteLater();
		if (typing->input) {
			engine->toggleOverlay(0, typing->input);
			engine->removeInput(typing->input);
		}
	});
	// On Overlay 1: the bar fades in when the title goes on, fades out before the overlay takes
	// it away, then shows its design again (Preview); a text change on air animates; no frames lost.
	add(0, [this] {
		const QString file = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
					     .filePath(QStringLiteral("obsmix-selftest-animated.obstitle"));
		QFile out(file);
		if (out.open(QIODevice::WriteOnly | QIODevice::Truncate))
			out.write(AnimatedTitle);
		out.close();
		animTitle = engine->addTitleInput(file);
	});
	add(1500, [this] {
		animLag = engine->frameStats().renderLagged;
		if (animTitle)
			engine->toggleOverlay(0, animTitle);
	});
	add(120, [this] { animAlpha[0] = animTitle ? barAlpha(animTitle->source) : -1; });
	add(900, [this] {
		animAlpha[1] = animTitle ? barAlpha(animTitle->source) : -1;
		check(QStringLiteral("título: anima ao entrar no Overlay"), animAlpha[0] >= 0 && animAlpha[0] < 120 && animAlpha[1] > 240,
		      QStringLiteral("bar alpha %1 just after, %2 at the end").arg(animAlpha[0]).arg(animAlpha[1]));
		if (animTitle)
			engine->setTitleValues(animTitle, {{QStringLiteral("Headline.Text"), QStringLiteral("LOTE 2")}});
	});
	add(1000, [this] {
		if (animTitle)
			engine->toggleOverlay(0, animTitle); // Out: 0.4 s, then the overlay goes
	});
	add(200, [this] { animAlpha[2] = animTitle ? barAlpha(animTitle->source) : -1; });
	add(350, [this] { animAlpha[3] = animTitle ? barAlpha(animTitle->source) : -1; });
	add(1200, [this] {
		animAlpha[4] = animTitle ? barAlpha(animTitle->source) : -1;
		const uint32_t lagged = engine->frameStats().renderLagged - animLag;
		check(QStringLiteral("título: sai do Overlay animando, volta ao desenho; sem perder quadros"),
		      animAlpha[2] > 30 && animAlpha[2] < 220 && animAlpha[3] < 20 && animAlpha[4] > 240 && lagged == 0,
		      QStringLiteral("bar alpha %1 during the Out, %2 at its end, %3 off air; %4 frames lost")
			      .arg(animAlpha[2])
			      .arg(animAlpha[3])
			      .arg(animAlpha[4])
			      .arg(lagged));
		if (animTitle)
			engine->removeInput(animTitle);
		animTitle = nullptr;
	});
	// A font style chosen by name (a family with several styles of one weight, e.g. a variable font's
	// "Black" and "Condensed Black") is drawn as that style and kept in the file.
	add(0, [this] {
		QString family, first, second;
		for (const QString &f : QFontDatabase::families()) {
			const QStringList styles = QFontDatabase::styles(f);
			for (int i = 0; i < styles.size() && second.isEmpty(); i++)
				for (int j = i + 1; j < styles.size() && second.isEmpty(); j++)
					if (QFontDatabase::weight(f, styles[i]) == QFontDatabase::weight(f, styles[j]) &&
					    QFontDatabase::italic(f, styles[i]) == QFontDatabase::italic(f, styles[j]) &&
					    QFontDatabase::font(f, styles[i], 40).stretch() == QFontDatabase::font(f, styles[j], 40).stretch()) {
						family = f;
						first = styles[i];
						second = styles[j];
					}
			if (!second.isEmpty())
				break;
		}
		if (second.isEmpty()) {
			report << QStringLiteral("SKIP  título: estilo da fonte pelo nome  (no family with two styles of one weight)");
			return;
		}
		// Ink width of "HELLO WORLD" drawn in one style.
		auto inkWidth = [&](const QString &style, QString *kept) {
			Title::Document doc;
			doc.size = QSize(1600, 200);
			Title::Element e;
			e.kind = Title::Element::Text;
			e.name = QStringLiteral("T");
			e.rect = QRectF(0, 0, 1600, 200);
			e.text = QStringLiteral("HELLO WORLD");
			e.fontFamily = family;
			e.fontStyle = style;
			e.fontWeight = QFontDatabase::weight(family, style);
			e.italic = QFontDatabase::italic(family, style);
			e.fontSize = 100;
			e.wrap = false;
			e.shrink = false;
			e.fill.kind = Title::Brush::Solid;
			e.fill.color = Qt::white;
			doc.elements.push_back(e);
			Title::Document again;
			QString error;
			if (Title::fromJson(Title::toJson(doc), &again, &error) && !again.elements.isEmpty())
				*kept = again.elements.front().fontStyle;
			const QImage image = Title::render(doc, {}).convertToFormat(QImage::Format_ARGB32);
			int left = image.width(), right = -1;
			for (int y = 0; y < image.height(); y++)
				for (int x = 0; x < image.width(); x++)
					if (qAlpha(image.pixel(x, y)) > 128) {
						left = std::min(left, x);
						right = std::max(right, x);
					}
			return right - left;
		};
		QString keptFirst, keptSecond;
		const int a = inkWidth(first, &keptFirst), b = inkWidth(second, &keptSecond);
		check(QStringLiteral("título: estilo da fonte pelo nome (dois estilos do mesmo peso), salvo no arquivo"),
		      a > 0 && b > 0 && a != b && keptFirst == first && keptSecond == second,
		      QStringLiteral("%1: '%2' %3 px, '%4' %5 px wide; kept '%6' / '%7'")
			      .arg(family, first)
			      .arg(a)
			      .arg(second)
			      .arg(b)
			      .arg(keptFirst, keptSecond));
	});
}
