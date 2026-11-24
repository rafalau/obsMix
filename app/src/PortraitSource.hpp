#pragma once

struct obs_source;
typedef struct obs_source obs_source_t;

// "obsmix_portrait": an output turned to stand up (a vertical stream, Instagram-like, docs/21):
// the picture fills the height, centred, its sides cut off - never squeezed. Shows the Program
// (the main picture, with overlays) or a source (what Output 2-4 shows).
namespace PortraitSource {

constexpr const char *SourceId = "obsmix_portrait";

void registerSource();
// A new portrait of width x height (a private source; release it with obs_source_release).
obs_source_t *create(unsigned width, unsigned height);
// What it shows: `content`, or the Program when null. Any thread.
void setContent(obs_source_t *portrait, obs_source_t *content);

} // namespace PortraitSource
