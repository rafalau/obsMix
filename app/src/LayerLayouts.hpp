// Ready-made layouts of Input Settings > Layers (docs/16): where layers 1..n go.
#pragma once

#include "Engine.hpp"

#include <QIcon>
#include <QRectF>
#include <QSize>

#include <vector>

struct LayerLayout {
	const char *name; // English, for tr()
	std::vector<Placement> layers;
};

const std::vector<LayerLayout> &layerLayouts();

// The part of the output a placement covers (0..1 on both axes, top left is 0,0); no rotation.
QRectF placementBox(const Placement &p);

// A layout drawn as boxes on the output (16:9), numbered like the layers.
inline constexpr QSize LayoutIconSize(80, 45);
QIcon layoutIcon(const LayerLayout &layout);
