#pragma once

// The Shortcuts page of Settings (docs/27): the list (When I use / obsMix does / On / Note) and the editor of one
// shortcut, laid out as a sentence in two steps: 1 the key, MIDI button or Stream Deck key (and whether it
// runs on press or on release), 2 a line for each action (function, input, value); for a Stream Deck key, what the key shows.

class QWidget;
class Shortcuts;

// Changes take effect at once (not on the Settings' OK), as they did in their own window.
QWidget *createShortcutsPanel(Shortcuts *shortcuts, QWidget *parent);
