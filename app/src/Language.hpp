#pragma once

// The app's language (docs/46): English is the base (the texts in the code); Portuguese (Brazil) comes from
// resources/i18n/pt-BR.json, English text -> translation, read by a translator of our own (no Qt tools needed),
// so every tr() is translated. The choice is kept in the settings and shows from the next start; the
// obsMix Controller follows it. Cut, Fade, Wipe and the other switcher terms stay in English.

#include <QString>
#include <QVector>

class QCoreApplication;

namespace Language {

struct Option {
	QString code, name; // "pt-BR", "Português (Brasil)"
};
QVector<Option> available();
QString chosen();                  // "en" when nothing was chosen
void choose(const QString &code);  // shows from the next start
void install(QCoreApplication *app); // the chosen language's texts, before any window

} // namespace Language
