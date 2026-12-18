#pragma once

// Cattle auction plugin (docs/48): registering the auctions and lots, and which title fields get the values.

#include "GadoData.hpp"

class QWidget;
namespace obsmix {
class Host;
}

namespace GadoDialogs {
bool editAuctions(obsmix::Host *host, Gado::Data *data, QWidget *parent); // true = OK with changes kept
bool editOutput(obsmix::Host *host, Gado::Output *output, QWidget *parent);
} // namespace GadoDialogs
