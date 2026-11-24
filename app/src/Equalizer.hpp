#pragma once

#include <array>

// 10-band graphic equaliser registered as the libobs audio filter "obsmix_eq10".
namespace Equalizer {

constexpr const char *FilterId = "obsmix_eq10";
constexpr int BandCount = 10;
constexpr float MaxGainDb = 12.0f;

inline const std::array<float, BandCount> &frequencies()
{
	static const std::array<float, BandCount> f = {31.0f,   63.0f,   125.0f,  250.0f,  500.0f,
						       1000.0f, 2000.0f, 4000.0f, 8000.0f, 16000.0f};
	return f;
}

// Settings keys: "band0" .. "band9", gain in dB.
inline const char *bandKey(int band)
{
	static const char *keys[BandCount] = {"band0", "band1", "band2", "band3", "band4",
					      "band5", "band6", "band7", "band8", "band9"};
	return keys[band];
}

void registerFilter();

} // namespace Equalizer
