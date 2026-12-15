#pragma once

#include <cstdint>

struct obs_source;
typedef struct obs_source obs_source_t;

// "obsmix_clean_feed": the Program with only some of its overlays (Settings > Outputs > gear > Overlays,
// docs/21). Draws what is on the main channels now - the picture on air with its transition, the chosen
// overlays, a stinger, Fade To Black - so it is always in step with the Program.
namespace CleanFeed {

constexpr const char *SourceId = "obsmix_clean_feed";
constexpr uint8_t AllOverlays = 0xFF;

void registerSource();
obs_source_t *create(); // a private source; release it with obs_source_release
// Bit 0 = overlay 1 ... bit 7 = overlay 8. Any thread; the next frame follows.
void setOverlays(obs_source_t *feed, uint8_t overlays);

} // namespace CleanFeed
