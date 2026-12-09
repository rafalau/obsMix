#pragma once

// One shortcut, as a sentence: 1 when I use (the key, MIDI button or Stream Deck key; on press or on release),
// 2 obsMix does (the function), 3 on (input, value), and more actions if wanted (ShortcutActions); for a Stream Deck key, what the key shows (docs/27).

class Engine;
class QWidget;
class Shortcuts;
struct Shortcut;

// Opens the editor (modal) on `shortcut`; true and `shortcut` changed when saved.
bool editShortcut(Engine *engine, Shortcuts *shortcuts, Shortcut &shortcut, bool adding, QWidget *parent);
