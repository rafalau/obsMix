#pragma once

// The look shared by the Shortcuts windows (ShortcutsWindow.cpp, ShortcutEditor.cpp): style sheet, the
// trigger described as a key cap / kind / detail, drawn icons of keyboard, MIDI and Stream Deck, small builders.

#include "Shortcuts.hpp"

#include <QColor>
#include <QPixmap>
#include <QString>
#include <QVector>

class Engine;
class QLabel;
class QPushButton;
class QWidget;

namespace ShortcutsLook {

QString windowStyle();
QString inputLabel(Engine *engine, const QString &input); // "3 · Camera 2", Preview, Output

enum class Source { None, Keyboard, Midi, Deck };
// How a trigger reads: a key cap ("F9", "36", "2"), what it is ("Stream Deck · Key 2"), the detail, the kind.
struct Look {
	Source source = Source::None;
	QString cap, title, detail, kind;
};
Look lookOf(const ShortcutTrigger &s);

QPixmap sourcePixmap(const QVector<Source> &sources, const QColor &colour); // line icons side by side
QPixmap keyPixmap(bool picture); // a Stream Deck key: name + tally, or the live picture

QLabel *transparentLabel(const QString &text, const char *name, QWidget *parent); // inside a button
QWidget *stepHeading(int number, const QString &text, QWidget *parent); // "1  WHEN I USE" (0: no number)
QPushButton *optionCard(const QPixmap &picture, const QString &title, const QString &detail, QWidget *parent);
QLabel *fieldLabel(const QString &text, QWidget *parent); // "INPUT" over a field
QPushButton *button(const QString &text, const char *name, QWidget *parent); // styled by its name

} // namespace ShortcutsLook
