#pragma once

struct obs_source;
typedef struct obs_source obs_source_t;

// "obsmix_output": the Output input (docs/39) - the Program (Output 1, with its overlays) as an input, to use
// elsewhere: a layer (picture in picture), Output 2-4, the return of a Video Call, the MultiView.
// The Program is copied once a frame on the video thread, after it is drawn, and the input shows that copy (so
// it is never read while being drawn). Drawn into the Program itself (on air: the Output, an overlay, a layer of
// one, a transition) it would show itself again and again: it holds its last picture instead, found on its own in
// the same frame.
namespace OutputInput {

constexpr const char *SourceId = "obsmix_output";

void registerSource();

} // namespace OutputInput
