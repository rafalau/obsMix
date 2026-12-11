#pragma once

#include <cstddef> // NULL: the NDI headers use it without including it (MSVC brings it in, GCC does not)
#include <Processing.NDI.Lib.h>

#include <QString>

// Loads the NDI runtime (installed by NDI Tools / NDI Runtime) at run time: obsMix's NDI (Ndi.cpp) and the
// obsMix Controller's returns use the same code. Windows: receives over TCP (see NdiLoad.cpp).
namespace NdiLoad {
// nullptr and `error` when it is not installed or does not start. Call once.
const NDIlib_v6 *load(QString *error);
}
