#pragma once

#include "PageDialog.hpp"

class AudioEngine;
class Engine;
struct Input;

// Per-input "Audio Settings" : General, Equaliser, Compressor, Noise Gate,
// Bus Mixer, in the settings-window style. Changes apply immediately. docs/13.
class InputAudioDialog : public PageDialog {
	Q_OBJECT

public:
	InputAudioDialog(Engine *engine, Input *input, QWidget *parent = nullptr);
};


// The "i" button on the output strips.
void showAudioStats(Engine *engine, QWidget *parent);
