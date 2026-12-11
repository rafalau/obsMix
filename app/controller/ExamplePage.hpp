#pragma once

#include <QJsonArray>
#include <QString>

// Ready-made pages to start from (New > Example...).
namespace ExamplePage {

// A switcher panel: Preview and Program screens (NDI from obsMix's Outputs 2 and 1), a Program row and a
// Preview row of buttons 1-8 that follow the input numbers, T-bar, Cut and Fade, Record / Stream / Fade to
// black / Full screen, F1-F4 left for the operator, and four volume knobs (Master and inputs 1-3).
// ndiComputer: the name obsMix's NDI sources carry ("STUDIO" in "STUDIO (obsMix - Output 1)").
QJsonArray switcher(const QString &ndiComputer);

} // namespace ExamplePage
