#pragma once

// A sound input muted in the system itself (2026-12-01: the interface came up muted right before a
// show, with no sound reaching obsMix): the system keeps that mute across restarts and obsMix only
// heard silence. The device check (EngineDevices.cpp) asks here, on its worker thread, and takes the
// mute off the devices the inputs use. Linux (PulseAudio / PipeWire); elsewhere it does nothing.

#include <QStringList>

namespace SystemMute {

// Blocking (a worker thread only). `devices` are the inputs' device ids ("default" = the system's
// default input). Returns the description of each device that was muted and is not any more.
QStringList unmute(const QStringList &devices);

} // namespace SystemMute
