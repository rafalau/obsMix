#pragma once

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>

class Engine;
class QJsonObject;

// The control API (docs/15): the functions and the state XML, compatible with the common switcher
// API so apps written for it (the user's GC app) drive obsMix unchanged. Everything here runs on
// the UI thread (ApiServer hands each request over and waits); nothing blocks video or audio.
namespace ApiFunctions {

struct Result {
	bool ok = true;
	QString text = QStringLiteral("Function completed successfully.");
};

// Function=<name> with its query parameters (Input, Value, Duration, SelectedName, SelectedIndex...).
Result run(Engine *engine, const QString &function, const QMap<QString, QString> &params);
// Would it work? The function, its input, a title's field, a script's name. Nothing is done (a script's Test, docs/40).
Result check(Engine *engine, const QString &function, const QMap<QString, QString> &params);
// The state as XML (GET /api without a Function, TCP "XML"). Its root is <obsmix>, or the reference program's
// root when "Compatible with other controllers" is on (Settings > Web Controller / API, docs/15).
// withHidden: the Hidden Inputs too (number="H1".., hidden="True"), only for who asks (/api?Hidden=1).
QString stateXml(Engine *engine, bool withHidden = false);
bool compatibleXml();
void setCompatibleXml(bool on); // saved, and used from the next XML on
// For scripts (docs/40). An input (number, name, key, 0 = Preview, -1 = Output): key, number, title, type, state,
// position, duration; empty when there is none. A title's text now (field empty: the first one); false: no such title / field.
QJsonObject inputInfo(Engine *engine, const QString &input);
bool titleText(Engine *engine, const QString &input, const QString &field, QString *text);
// One digit per input: 0 off, 1 Program, 2 Preview (TCP "TALLY").
QString tally(Engine *engine);
// An activator's value for an input ("Input", "InputPreview", "InputPlaying", "AutoPlayNext"...);
// returns false when unknown (TCP "ACTS <name> <input>").
bool activator(Engine *engine, const QString &name, const QString &input, QString *value);
// The functions by group, in the API's spelling, for choosing one (Shortcuts, docs/27).
QList<QPair<QString, QStringList>> functionGroups();

// What a function needs, for the editors (Shortcuts, Triggers): whether it acts on an input, what
// goes in Value (empty: nothing) and one line saying what it does.
struct Usage {
	enum class InputUse { None, Optional, Required };
	InputUse input = InputUse::Required;
	QString value; // "Bus: M, A..G", "0-100"...; empty = no Value
	QString text;  // "Sends a bus to the Master"
	bool script = false; // the Value is the name of a script: chosen from the list
	bool anyInput = false; // no Input = whatever is there (a trigger does not fill in its own input)
};
Usage usage(const QString &function);
// GET /api/functions: [{"group": "...", "functions": [{"name", "input": "none|optional|required", "value", "text"}]}]
// (the obsMix Controller builds its menus from it).
QByteArray functionsJson();

} // namespace ApiFunctions
