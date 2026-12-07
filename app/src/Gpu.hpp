#pragma once

#include <QString>

#include <cstdint>

struct GpuChoice {
	uint32_t adapter = 0;
	QString name;
	uint64_t dedicatedMemory = 0;
};

// Picks the most powerful graphics adapter: on hybrid notebooks this is the dedicated GPU
// (NVIDIA/AMD) rather than the integrated one the desktop usually runs on.
GpuChoice pickBestGpu();

// After obs_reset_video: the name of the card libobs renders on, as the graphics driver gives it ("NVIDIA GeForce
// RTX 5070 Laptop GPU"). Empty if it cannot be read. Linux / macOS: pickBestGpu() has no name there.
QString renderingGpuName();
