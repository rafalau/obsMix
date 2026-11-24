#pragma once

#include <Processing.NDI.Lib.h>

#include <functional>

struct obs_source;
typedef struct obs_source obs_source_t;

// The NDI runtime's functions, for the NDI parts outside Ndi.cpp (NdiOutput). Loads it once;
// nullptr when it is not installed.
namespace Ndi {
const NDIlib_v6 *runtime();

// Runs `command` soon on an NDI input's receive thread, with its receiver (PTZ over NDI). Dropped
// while the input is not connected.
using ReceiverCommand = std::function<void(const NDIlib_v6 *ndi, NDIlib_recv_instance_t recv)>;
void runOnReceiver(obs_source_t *source, ReceiverCommand command);
bool ptzSupported(obs_source_t *source); // the sender offers PTZ control (known a moment after connecting)
}
