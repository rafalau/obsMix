#pragma once

// The transition effects a transition button can use (docs/36), each with the name saved in the project
// and used by the API (Fade, CubeZoom, Iris...): OBS's own (fade, cut, the luma wipes with their patterns,
// slide / swipe in four directions, fade to black, stinger) and obsMix's (ShaderTransitions.cpp).

#include <obs.hpp>

#include <QString>

#include <vector>

struct TransitionEffect {
	const char *name;  // saved in the project, API function name
	const char *label; // shown on the button and in the menu
	const char *group; // menu: "" (top), "3D", "Wipe", "Slide", "Swipe"
	const char *id;    // libobs transition
	const char *luma = nullptr;      // wipe: its pattern
	bool invert = false;             // wipe: the other way round
	const char *direction = nullptr; // slide / swipe
};

// A stinger's video and the moment (ms into it) the picture underneath switches.
struct StingerSettings {
	QString path;
	int pointMs = 500;
};

namespace TransitionEffects {

const std::vector<TransitionEffect> &list();
// By name (case and spaces ignored), or by the libobs id older projects saved; nullptr if unknown.
const TransitionEffect *find(const QString &name);
bool isStinger(const TransitionEffect &effect);
OBSSourceAutoRelease create(const TransitionEffect &effect, const QString &sourceName,
			    const StingerSettings &stinger = {});

} // namespace TransitionEffects
