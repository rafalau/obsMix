#include "ExamplePage.hpp"

#include <QJsonObject>
#include <QObject>

namespace ExamplePage {

namespace {

QJsonObject place(const QString &type, const QString &name, int x, int y, int w, int h)
{
	return {{"type", type}, {"name", name}, {"x", x}, {"y", y}, {"w", w}, {"h", h}};
}

QJsonObject action(const QString &function, const QString &input = QString())
{
	QJsonObject a{{"function", function}};
	if (!input.isEmpty())
		a["input"] = QJsonObject{{"key", input}, {"title", QString()}};
	return a;
}

QJsonObject button(const QString &name, int x, int y, int w, int h, const QJsonArray &actions)
{
	QJsonObject o = place("button", name, x, y, w, h);
	o["actions"] = actions;
	return o;
}

QJsonObject screen(const QString &name, const QString &ndiSource, int x, int y)
{
	QJsonObject o = place("return", name, x, y, 600, 400); // the picture 16:9 between its bars
	o["kind"] = 0; // NDI
	o["ndi"] = ndiSource;
	return o;
}

QJsonObject caption(const QString &text, int x, int y)
{
	QJsonObject o = place("label", text, x, y, 110, 60);
	o["header"] = false;
	o["text"] = text;
	o["size"] = 11;
	return o;
}

} // namespace

QJsonArray switcher(const QString &ndiComputer)
{
	// On the page's grid (10 px steps: positions and sizes snap to it; a widget is at least 80 x 60). The buttons
	// keep their box (a border, like a panel's keys); the knobs and the T-Bar have none.
	QJsonArray page;
	const auto add = [&page](QJsonObject o) {
		const QString type = o.value("type").toString();
		if (type == QLatin1String("volume") || type == QLatin1String("tbar"))
			o["boxless"] = true;
		page.append(o);
	};
	const auto ndi = [&ndiComputer](int output) { return QStringLiteral("%1 (obsMix - Output %2)").arg(ndiComputer).arg(output); };
	add(screen(QObject::tr("PREVIEW"), ndi(2), 20, 20));
	add(screen(QObject::tr("PROGRAM"), ndi(1), 640, 20));

	// Volume knobs: the Master and inputs 1-3 (by number).
	for (int n = 0; n <= 3; n++) {
		QJsonObject v = place("volume", n ? QObject::tr("Input %1").arg(n) : QObject::tr("Master"), 20 + n * 100, 430, 90, 150);
		if (n)
			v["input"] = QJsonObject{{"key", QStringLiteral("#%1").arg(n)}, {"title", QString()}};
		v["style"] = "knob";
		add(v);
	}

	// Program row (straight to the Output, lit only on air) and Preview row (lit only in Preview).
	add(caption(QObject::tr("PROGRAM"), 20, 600));
	add(caption(QObject::tr("PREVIEW"), 20, 670));
	for (int n = 1; n <= 8; n++) {
		const QString number = QStringLiteral("#%1").arg(n);
		const QJsonObject lit{{"key", number}, {"title", QString()}};
		QJsonObject pgm = button(QString::number(n), 140 + (n - 1) * 80, 600, 70, 60, {action("CutDirect", number)});
		pgm["tally"] = lit;
		pgm["lightWhen"] = "onAir";
		add(pgm);
		QJsonObject pvw = button(QString::number(n), 140 + (n - 1) * 80, 670, 70, 60, {action("PreviewInput", number)});
		pvw["tally"] = lit;
		pvw["lightWhen"] = "preview";
		add(pvw);
	}

	// Record, Stream, Fade to black, Full screen (red while on), F1-F4 for the operator; T-Bar, Cut and Fade.
	const struct {
		const char *name, *function, *state;
	} top[] = {{"REC", "StartStopRecording", "recording"},
		   {"STR", "StartStopStreaming", "streaming"},
		   {"FTB", "FadeToBlack", "fadeToBlack"},
		   {"FULL", "Fullscreen", "fullscreen"}};
	for (int i = 0; i < 4; i++) {
		QJsonObject b = button(QString::fromLatin1(top[i].name), 890 + i * 90, 430, 80, 60, {action(QString::fromLatin1(top[i].function))});
		b["lightState"] = QString::fromLatin1(top[i].state);
		add(b);
		add(button(QStringLiteral("F%1").arg(i + 1), 890 + i * 90, 500, 80, 60, {}));
	}
	add(place("tbar", QObject::tr("T-Bar"), 790, 430, 80, 300));
	add(button(QObject::tr("CUT"), 890, 600, 170, 130, {action("Cut")}));
	add(button(QObject::tr("FADE"), 1070, 600, 170, 130, {action("Fade")}));
	return page;
}

} // namespace ExamplePage
