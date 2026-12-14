#pragma once

#include <QString>

class QSplitter;

// Remembers where the operator left a splitter (Preview/PGM over the inputs): the share of the
// first pane is saved (QSettings, under key) when the handle is dragged, and kept whenever the
// splitter changes size - at start, maximised or not, on another screen.
namespace SplitterMemory {
void keep(QSplitter *splitter, const QString &key);
}
