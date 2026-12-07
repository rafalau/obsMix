#pragma once

#include <QImage>

struct Input;

// The picture shown behind inputs that have sound but no picture (an audio input, a music file, a
// List of music only), or whose device is not connected (OFFLINE: a camera / capture card or a
// sound input, EngineDevices.cpp), in the tiles and the Preview only - never on air. docs/23.
namespace Placeholder {

// Call: a Video Call with no guest connected (the picture behind it while it sends none).
// Loading: a presentation being turned into slides (a spinner turns over it, ObsDisplay).
// Everything from OfflineVideo on hides the input's own picture (ObsDisplay).
enum class Kind { None, Microphone, Music, Call, OfflineVideo, OfflineAudio, Loading };
constexpr int KindCount = 7;

Kind kindOf(const Input *input);
// The picture for that kind (drawn once, 960x540; flat white icon on a dark gradient).
const QImage &image(Kind kind);
// The turning part of Loading: a ring with a bright arc, 200x200 (premultiplied RGBA), and where its centre
// sits on image() (fractions of the width / height).
const QImage &spinner();
constexpr double SpinnerX = 0.5, SpinnerY = 0.46, SpinnerSize = 200.0 / 960.0;

} // namespace Placeholder
