#pragma once

#include <QImage>

#include <functional>

struct obs_source;
typedef struct obs_source obs_source_t;

// "obsmix_ptz_view" (docs/26): takes the small picture of a PTZ camera kept with each saved position
// (PtzManager owns one, never shown). Older projects had positions as inputs of this kind; they are
// turned into the camera's list when opened (the type stays registered so they still load).
//
// Settings of those old inputs: "ptz_camera" (the camera input's key), "ptz_position"
// (Ptz::Position), "ptz_snapshot" (JPEG in base64).
namespace PtzView {

constexpr const char *SourceId = "obsmix_ptz_view";

void registerSource();
void setCamera(obs_source_t *view, obs_source_t *camera); // nullptr: the camera input is gone
void setLive(obs_source_t *view, bool live);
// Takes a picture of the camera on the next frame (graphics thread); `done` gets it there, or an
// empty image when there is no camera picture. The view shows it from then on.
void capture(obs_source_t *view, std::function<void(const QImage &)> done);

} // namespace PtzView
