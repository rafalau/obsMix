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
