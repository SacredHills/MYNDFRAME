#pragma once
#include <QString>
#include "Scene/Document.h"

namespace mynd::svg {

struct Options {
    int frame = -1;                   // -1 = the document's current frame
    bool includeBackground = true;    // a <rect> in the composition's background colour
};
// What could not be carried into the SVG (the vector layers themselves are always exported).
struct Report {
    int shapes = 0, layers = 0;
    int skippedRaster = 0, skippedText = 0, skippedSymbols = 0, skipped3D = 0;
    int ignoredEffects = 0;           // layers whose effects / masks / mattes / blend modes were dropped
    QString summary() const;          // "" when nothing was left out
};

// Renders the vector artwork of one frame as SVG 1.1 (layer transforms, opacity, solid and linear-gradient fills, strokes, groups).
// Raster, text, symbol and 3D layers are not vector artwork here and are skipped; effects, masks, mattes and blend modes are ignored.
QByteArray toSvg(const Document& doc, const Options& opt, Report* report = nullptr);
bool writeSvg(const Document& doc, const QString& path, const Options& opt, Report* report = nullptr, QString* error = nullptr);

}  // namespace mynd::svg
