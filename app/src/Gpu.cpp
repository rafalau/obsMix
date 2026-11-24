#include "Gpu.hpp"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <dxgi.h>

// Ask the NVIDIA Optimus and AMD PowerXpress drivers to run this process on the dedicated GPU.
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}

GpuChoice pickBestGpu()
{
	GpuChoice best;
	IDXGIFactory1 *factory = nullptr;
	if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory1), reinterpret_cast<void **>(&factory))))
		return best;

	// Same enumeration libobs-d3d11 uses (EnumAdapters1), so the index matches its "adapter" setting.
	IDXGIAdapter1 *adapter = nullptr;
	bool found = false;
	for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; i++) {
		DXGI_ADAPTER_DESC1 desc = {};
		adapter->GetDesc1(&desc);
		adapter->Release();

		if (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)
			continue;
		// Microsoft Basic Render Driver
		if (desc.VendorId == 0x1414 && desc.DeviceId == 0x8c)
			continue;

		const uint64_t memory = desc.DedicatedVideoMemory;
		if (!found || memory > best.dedicatedMemory) {
			best.adapter = i;
			best.name = QString::fromWCharArray(desc.Description);
			best.dedicatedMemory = memory;
			found = true;
		}
	}
	factory->Release();
	return best;
}

#else

// macOS (Metal/OpenGL) and Linux pick the GPU through the system; adapter 0 is the only index libobs uses there.
GpuChoice pickBestGpu()
{
	return {};
}

#endif
