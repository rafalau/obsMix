#pragma once

#include <QString>
#include <QStringList>

struct obs_source;
typedef struct obs_source obs_source_t;

// "obsmix_raffle": the screen of a Raffle input (docs/32), the size of the output. Settings:
// "raffle" (RaffleSettings as JSON): what it shows when not drawing (the result, the numbers drawn).
// Text pictures are drawn on the source's own worker thread; the video thread only draws the
// finished textures (the shuffle's pulse and the confetti are moved on the GPU).
namespace RaffleSource {

constexpr const char *SourceId = "obsmix_raffle";
constexpr int DrawMs = 5000; // the shuffle, then the winner and the confetti

void registerSource();
// Waits (up to a few seconds) for the worker threads to finish; call before obs_shutdown().
void waitForWorkers();

// Starts the shuffle through `shuffle`, landing on `winner` after DrawMs. Settings updated while it
// runs (the new history) show when it lands. Call before updating the settings with the draw.
void draw(obs_source_t *source, const QStringList &shuffle, const QString &winner);
bool drawing(obs_source_t *source);
// The shuffle and the confetti stop at once (Reset).
void stop(obs_source_t *source);

} // namespace RaffleSource
