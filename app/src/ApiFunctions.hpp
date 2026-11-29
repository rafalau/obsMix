#pragma once

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>

class Engine;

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
// The state as XML (GET /api without a Function, TCP "XML").
QString stateXml(Engine *engine);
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
};
Usage usage(const QString &function);

} // namespace ApiFunctions
