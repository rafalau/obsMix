#pragma once

// Cattle auction plugin (docs/48): registering the auctions, their phones and lots.

#include "GadoData.hpp"

class QWidget;
namespace obsmix {
class Host;
}

namespace GadoDialogs {
bool editAuctions(obsmix::Host *host, Gado::Data *data, QWidget *parent); // true = OK with changes kept
} // namespace GadoDialogs
