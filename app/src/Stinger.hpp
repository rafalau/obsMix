#pragma once

#include <obs.hpp>

#include <QString>
#include <QHash>

// Stingers (docs/36): the video played while the picture underneath switches. It is drawn on a channel of its
// own, above the picture on air with all its layers and above the 8 overlays (only Fade To Black covers it):
// the transition buttons' one ("obsmix_stinger_transition") and the Lists' (docs/07).
namespace Stinger {

constexpr const char *TransitionId = "obsmix_stinger_transition"; // settings: "path", "transition_point" (ms)

void registerSources();
bool isTitle(const QString &path); // a .gtzip / .obstitle (played TransitionIn, then TransitionOut)
obs_source_t *createTop(); // for the channel; a new reference
// A video for play(): opened paused on its first picture, read from the disk as it plays (a List's one). A title:
// `values` are its pictures changed for this stinger.
obs_source_t *createMedia(const QString &path, const char *name, const QHash<QString, QString> &values = {});
// A title stinger's pictures (a transition or createMedia's): changed without starting it again while it runs.
bool setTitleValues(obs_source_t *mediaOrTransition, const QHash<QString, QString> &values);

// Drawn on top from now on / no more. Any thread. (The caller starts the video itself.)
void play(obs_source_t *media);
void stop(obs_source_t *media);

} // namespace Stinger
