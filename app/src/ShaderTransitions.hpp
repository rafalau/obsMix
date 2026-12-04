#pragma once

// obsMix's own transitions, drawn by a shader on the GPU (docs/36): Zoom, Cross Zoom, Fly, Fly Rotate,
// Merge, Cube and Cube Zoom - the ones OBS does not have. Each is a libobs transition source
// (obsmix_*_transition), so it runs, takes the T-Bar and crossfades the audio like OBS's own.

namespace ShaderTransitions {

void registerSources();
int compiledCount(); // transitions whose shader compiled (--selftest)
int failedCount();   // ...and those whose shader did not

} // namespace ShaderTransitions
