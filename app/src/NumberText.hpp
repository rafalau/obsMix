#pragma once

#include <QString>

// A number inside a title's text, changed without losing how it is written (SetText with += / -=, docs/40):
// "R$ 1.500,00" += 500 -> "R$ 2.000,00", "$1,250" -= 50 -> "$1,200", "Lot 9" += 1 -> "Lot 10".
namespace NumberText {

// "+=10" / "-=2,50": a change, not a text.
bool isChange(const QString &value);
// `text` with its first number changed; an empty text counts as 0. False + why when it can't.
bool apply(const QString &text, const QString &change, QString *result, QString *error);

} // namespace NumberText
