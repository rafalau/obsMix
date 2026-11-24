#pragma once

// Closing must give back the cameras, capture cards and microphones (2026-11-21: obsMix once stayed
// stuck while closing, right after releasing a microphone, holding the devices it had not let go
// yet, with no window). A driver that never returns can't be fixed from here, so once closing has
// started a watchdog ends the process if it is not over in `seconds`: Windows then frees every
// device the process held. The project was saved before (autosave + the save on close).
namespace ShutdownWatchdog {
void arm(int seconds);
void disarm(); // closed in time
} // namespace ShutdownWatchdog
