#pragma once

#include <obs.hpp>

// The Fade between two items of a List (docs/07). The List has one media player, so the old item's last picture
// is kept (capture) and dissolves into the new one, which is already playing. The List's proxy shows this source
// only while a fade runs; layers showing the List follow it, as they follow its items.
namespace ListFader {

void registerSource();
obs_source_t *create(); // a new reference
void setTarget(obs_source_t *fader, obs_source_t *picture);
void capture(obs_source_t *fader); // keeps what shows now, and shows it until start()
bool captured(obs_source_t *fader);
void start(obs_source_t *fader, uint64_t atNs, int ms); // os_gettime_ns clock
void reset(obs_source_t *fader);                        // over: the kept picture goes

} // namespace ListFader
