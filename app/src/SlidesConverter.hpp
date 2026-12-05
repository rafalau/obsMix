#pragma once

// A presentation (.pptx, .ppt, .odp, .key... or a PDF) turned into one picture per slide for the
// PowerPoint input (docs/37): LibreOffice (headless) makes a PDF, poppler's pdftoppm draws each page.
// Slow (seconds): run it on a worker thread only. The pictures are kept in the cache, by the file's
// path, size and date, so a deck opened again (the project reopening) shows at once.

#include <QString>

namespace SlidesConverter {

// The file types the input takes (lower-case extensions, no dot).
bool isPresentation(const QString &file);
// The cache folder for this version of the file (it changes when the file is saved again).
QString cacheFolder(const QString &file);
// Fills `folder` with slide-01.png, slide-02.png... `width` wide. True if it is ready (made now or
// before); false with `error` said for the operator.
bool convert(const QString &file, const QString &folder, int width, QString *error);

} // namespace SlidesConverter
