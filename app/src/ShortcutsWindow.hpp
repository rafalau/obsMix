#pragma once

// The Shortcuts page of Settings (docs/27): the list (When I use / obsMix does / On / Note) and the editor of one
// shortcut, laid out as a sentence in two steps: 1 the key, MIDI button or Stream Deck key (and whether it
// runs on press or on release), 2 a line for each action (function, input, value); for a Stream Deck key, what the key shows.

#include <QByteArray>
#include <QJsonArray>

class Engine;
class QWidget;
class Shortcuts;

// Changes take effect at once (not on the Settings' OK), as they did in their own window.
QWidget *createShortcutsPanel(Engine *engine, Shortcuts *shortcuts, QWidget *parent);

// Export... / Import... (an .obsshortcuts file): the shortcuts as the preset keeps them, with the name and number of
// each input they use, since an input's key is only good in its own project; on import each input is found by its
// key, else its name, else its number. Empty when the file holds no shortcuts.
QByteArray exportShortcuts(Engine *engine, Shortcuts *shortcuts);
QJsonArray importShortcuts(Engine *engine, const QByteArray &data);
