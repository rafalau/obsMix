#pragma once

// The PowerPoint input's phone page (docs/37): http://<this computer>:8088/slides on any phone or
// tablet on the same network - the slide on screen and the next one, big Previous / Next buttons
// (and swipe / arrow keys). Served by the API's HTTP server (ApiServer); the buttons call the API
// (NextSlide / PreviousSlide), the page asks /api/slides for the state every half second.

#include <QByteArray>
#include <QString>

class Engine;

namespace SlidesWeb {

QByteArray page(); // the HTML (any thread)
// The page's address on this computer's network, opening on the input `key` (empty: the page's own choice).
QString phoneLink(const QString &key);
// UI thread: {"decks":[{"key","number","name","index","count","onAir","preview","converting","version"}]}
QByteArray stateJson(Engine *engine);
// UI thread: the picture file of slide `index` (1-based) of the input `key` (empty if none).
QString pictureFile(Engine *engine, const QString &key, int index);
// Network thread: that picture made small for a phone (JPEG, 960 wide); empty if it cannot be read.
QByteArray phonePicture(const QString &file);

} // namespace SlidesWeb
