#pragma once

// The transition effects a transition button can use (docs/36), each with the name saved in the project
// and used by the API (Fade, CubeZoom, Iris...): OBS's own (fade, cut, the luma wipes with their patterns,
// slide / swipe in four directions, fade to black, stinger) and obsMix's (ShaderTransitions.cpp).

#include <obs.hpp>

#include <QString>
#include <QHash>
#include <QJsonObject>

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
	QHash<QString, QString> values;       // a title's pictures changed for this stinger (field -> file)
	QHash<QString, QJsonObject> bindings; // a title's picture tied to a data source (field -> TitleBinding)
	QJsonObject toJson() const;
	static StingerSettings fromJson(const QJsonObject &json);
};

namespace TransitionEffects {

const std::vector<TransitionEffect> &list();
// By name (case and spaces ignored), or by the libobs id older projects saved; nullptr if unknown.
const TransitionEffect *find(const QString &name);
bool isStinger(const TransitionEffect &effect);
int stingerIndex(const QString &name); // Stinger 1-4: 0-3 ("Stinger" is 1); -1: not a stinger
OBSSourceAutoRelease create(const TransitionEffect &effect, const QString &sourceName,
			    const StingerSettings &stinger = {});

} // namespace TransitionEffects
