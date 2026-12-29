#pragma once

#include "Title.hpp"

#include <QHash>
#include <QString>
#include <QVector>

struct obs_source;
typedef struct obs_source obs_source_t;

// "obsmix_title": a Title input (docs/14). Settings: "file" (.gtzip) and "values" (JSON object
// "FIELD.Text" -> text / "FIELD.Source" -> image). Loading and drawing run on the source's own
// worker thread; the video thread only draws the finished textures (one per animated element,
// moved / faded / cut per frame on the GPU: TitleAnim), so typing in the Title Editor or a data
// source updating every 200 ms never stalls the output.
namespace TitleSource {

constexpr const char *SourceId = "obsmix_title";

void registerSource();
// Waits (up to a few seconds) for the worker threads to finish; call before obs_shutdown().
void waitForWorkers();

// Reads the title file again and redraws it (right-click > Reload), on the worker thread.
void reload(obs_source_t *source);
// The title goes on air (Output or an overlay): its TransitionIn plays. (Not the source's
// activate: the engine keeps every input active.)
void playIn(obs_source_t *source);
// A title used as a stinger (Stinger.cpp): its TransitionIn / Out at an exact moment, and how long they are
// (false until the title is loaded, which its own thread does). Any thread.
void seekAnimation(obs_source_t *source, bool out, double seconds);
bool animationLengths(obs_source_t *source, double *in, double *out);
// Off air again: back to the design, as Preview shows it.
void offAir(obs_source_t *source);
// Plays the title's TransitionOut (the overlay waits for it before taking the title away).
// Returns its length in ms (0: the title has none, nothing played).
int playOut(obs_source_t *source);
int outLengthMs(obs_source_t *source);
// Whether a change of `field` ("LANCE.Text") plays an animation (the element or a group holding it
// has changeOut / changeIn).
bool hasChangeAnimation(obs_source_t *source, const QString &field);

// The editable fields of the title on this source (empty until it has loaded). No disk I/O.
QVector<Title::Field> fields(obs_source_t *source);
// Why the title could not be loaded (empty when fine).
QString loadError(obs_source_t *source);

// "values" setting <-> map.
QHash<QString, QString> valuesFromJson(const char *json);
QByteArray valuesToJson(const QHash<QString, QString> &values);

} // namespace TitleSource
