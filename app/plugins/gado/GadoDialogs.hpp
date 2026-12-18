#pragma once

// Cattle auction plugin (docs/48): registering the auctions, their phones and lots.

#include "GadoData.hpp"

class QWidget;
namespace obsmix {
class Host;
}

namespace GadoDialogs {
bool editAuctions(obsmix::Host *host, Gado::Data *data, QWidget *parent); // true = OK with changes kept
// The plugin's settings: recording folder, GC input, and the recording's output and quality.
bool editSettings(obsmix::Host *host, Gado::Recording *recording, QWidget *parent);
} // namespace GadoDialogs
