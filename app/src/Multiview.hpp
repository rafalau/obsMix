#pragma once

#include <obs.hpp>

#include <QString>

#include <vector>

// "obsmix_multiview" (docs/21): Preview and Program side by side on top and the inputs in a grid
// below, each with its name and a red (on air) / green (in Preview) frame.
// It is drawn on the graphics thread straight from the sources (Program is the frame already made
// for the Output: nothing is rendered twice); the names are painted into a picture on a worker
// thread whenever they change, and that picture is laid on top.
namespace Multiview {

constexpr const char *SourceId = "obsmix_multiview";

enum class Layout { Inputs8, Inputs18, PreviewProgram, ProgramOnly };
int tileCount(Layout layout); // inputs shown below Preview / Program

struct Tile {
	OBSWeakSource source; // nullptr = empty tile
	QString label;
	int tally = 0; // 0 none, 1 Preview, 2 on air
};

struct Frame {
	Layout layout = Layout::Inputs8;
	OBSWeakSource preview;
	QString previewLabel, programLabel;
	std::vector<Tile> tiles;
};

void registerSource();
void waitForWorkers(); // before obs_shutdown()
// UI thread. Cheap when nothing changed; new names are painted on a worker thread.
void setFrame(obs_source_t *multiview, const Frame &frame);

} // namespace Multiview
