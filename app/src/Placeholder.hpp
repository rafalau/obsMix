#pragma once

#include <QImage>

struct Input;

// The picture shown behind inputs that have sound but no picture (an audio input, a music file, a
// List of music only), or whose device is not connected (OFFLINE: a camera / capture card or a
// sound input, EngineDevices.cpp), in the tiles and the Preview only - never on air. docs/23.
namespace Placeholder {

enum class Kind { None, Microphone, Music, OfflineVideo, OfflineAudio };

Kind kindOf(const Input *input);
// The picture for that kind (drawn once, 960x540; flat white icon on a dark gradient).
const QImage &image(Kind kind);

} // namespace Placeholder
