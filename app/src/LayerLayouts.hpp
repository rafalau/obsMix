// Ready-made layouts of Input Settings > Layers (docs/16): where layers 1..n go.
#pragma once

#include "Engine.hpp"

#include <QRectF>

#include <vector>

struct LayerLayout {
	const char *name; // English, for tr()
	std::vector<Placement> layers;
};

const std::vector<LayerLayout> &layerLayouts();

// The part of the output a placement covers (0..1 on both axes, top left is 0,0); no rotation.
QRectF placementBox(const Placement &p);
