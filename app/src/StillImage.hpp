#pragma once

#include <QString>

struct obs_source;
typedef struct obs_source obs_source_t;

// "obsmix_still": a still-image source that never stalls the output. OBS's image_source decodes
// the whole file and uploads it to the GPU on the video thread (a 24 MP photo froze the output
// for up to seconds); this one decodes on a worker thread, scaled down to the canvas while
// decoding; the video thread then uploads it (one picture per frame) and swaps it in. Settings:
// "file", and "fit" (Fit) to make the picture exactly the canvas size. Animated GIFs show their
// first frame.
namespace StillImage {

constexpr const char *SourceId = "obsmix_still";

// "fit": None = the picture's own size (at most the canvas); the others give a canvas-sized
// picture: whole with black or transparent bars around it, or filling it with its edges cut off.
enum class Fit { None = 0, BlackBorders = 1, Transparent = 2, Fill = 3 };

void registerSource();
// Waits (up to a few seconds) for images still being decoded; call before obs_shutdown().
void waitForLoaders();

// File asked for with the "file" setting / file currently on screen (empty while loading).
QString requestedFile(obs_source_t *source);
QString shownFile(obs_source_t *source);

} // namespace StillImage
