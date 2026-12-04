#pragma once

// The Shortcuts windows (docs/27): the list (When I use / obsMix does / On / Note) and the editor of one
// shortcut, laid out as a sentence in three steps: 1 the key, MIDI button or Stream Deck key (and whether it
// runs on press or on release), 2 the function, 3 the input; for a Stream Deck key, what the key shows.

class Engine;
class QDialog;
class QWidget;
class Shortcuts;

QDialog *createShortcutsWindow(Engine *engine, Shortcuts *shortcuts, QWidget *parent);
