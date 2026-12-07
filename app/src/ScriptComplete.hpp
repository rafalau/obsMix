#pragma once

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

// What can be typed at a place in a script (docs/40): obsMix's functions, the project's inputs and the fields of
// their titles inside the quotes of the calls that take them; members after a dot; else JavaScript and the script's
// own words. Text only, no widgets.
namespace ScriptComplete {

struct Words { // of the project
	QStringList functions, inputs;
	QHash<QString, QStringList> fields; // an input's name -> its title's text fields
};

struct Item {
	QString insert; // put in place of the prefix
	QString label;  // shown
};

struct Suggestions {
	QString prefix;     // what is already typed
	bool text = false;  // inside quotes: `quote` closes it
	QChar quote;
	QVector<Item> items; // those that start with the prefix first, then those that have it
};

Suggestions at(const QString &code, qsizetype cursor, const Words &words);

} // namespace ScriptComplete
