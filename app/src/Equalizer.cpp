#include "Equalizer.hpp"

#include <obs-module.h>

#include <cmath>
#include <cstring>

namespace {

// Peaking biquad (RBJ Audio EQ Cookbook), one per band and channel.
struct Biquad {
	float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
	float z1 = 0, z2 = 0;

	void setPeaking(float sampleRate, float freq, float gainDb, float q)
	{
		const float a = std::pow(10.0f, gainDb / 40.0f);
		constexpr float Pi = 3.14159265358979f;
		const float w0 = 2.0f * Pi * freq / sampleRate;
		const float alpha = std::sin(w0) / (2.0f * q);
		const float cosw = std::cos(w0);
		const float a0 = 1.0f + alpha / a;
		b0 = (1.0f + alpha * a) / a0;
		b1 = (-2.0f * cosw) / a0;
		b2 = (1.0f - alpha * a) / a0;
		a1 = (-2.0f * cosw) / a0;
		a2 = (1.0f - alpha / a) / a0;
	}

	float process(float x)
	{
		// Transposed direct form II.
		const float y = b0 * x + z1;
		z1 = b1 * x - a1 * y + z2;
		z2 = b2 * x - a2 * y;
		return y;
	}
};

struct EqFilter {
	obs_source_t *context = nullptr;
	float sampleRate = 48000.0f;
	size_t channels = 2;
	float gains[Equalizer::BandCount] = {};
	bool flat = true;
	Biquad filters[MAX_AUDIO_CHANNELS][Equalizer::BandCount];
};

const char *eqName(void *)
{
	return "obsMix EQ";
}

void eqUpdate(void *data, obs_data_t *settings)
{
	auto *eq = static_cast<EqFilter *>(data);
	audio_t *audio = obs_get_audio();
	eq->sampleRate = float(audio_output_get_sample_rate(audio));
	eq->channels = audio_output_get_channels(audio);

	eq->flat = true;
	const auto &freqs = Equalizer::frequencies();
	for (int band = 0; band < Equalizer::BandCount; band++) {
		float gain = float(obs_data_get_double(settings, Equalizer::bandKey(band)));
		eq->gains[band] = gain;
		if (std::fabs(gain) > 0.01f)
			eq->flat = false;
		// Keep the top band safely below Nyquist.
		float freq = std::fmin(freqs[band], eq->sampleRate * 0.45f);
		for (size_t ch = 0; ch < MAX_AUDIO_CHANNELS; ch++)
			eq->filters[ch][band].setPeaking(eq->sampleRate, freq, gain, 1.41f);
	}
}

void *eqCreate(obs_data_t *settings, obs_source_t *filter)
{
	auto *eq = new EqFilter;
	eq->context = filter;
	eqUpdate(eq, settings);
	return eq;
}

void eqDestroy(void *data)
{
	delete static_cast<EqFilter *>(data);
}

obs_audio_data *eqFilterAudio(void *data, obs_audio_data *audio)
{
	auto *eq = static_cast<EqFilter *>(data);
	if (eq->flat)
		return audio;

	for (size_t ch = 0; ch < eq->channels && ch < MAX_AUDIO_CHANNELS; ch++) {
		auto *samples = reinterpret_cast<float *>(audio->data[ch]);
		if (!samples)
			continue;
		for (uint32_t i = 0; i < audio->frames; i++) {
			float s = samples[i];
			for (int band = 0; band < Equalizer::BandCount; band++)
				s = eq->filters[ch][band].process(s);
			samples[i] = s;
		}
	}
	return audio;
}

void eqDefaults(obs_data_t *settings)
{
	for (int band = 0; band < Equalizer::BandCount; band++)
		obs_data_set_default_double(settings, Equalizer::bandKey(band), 0.0);
}

} // namespace

void Equalizer::registerFilter()
{
	obs_source_info info = {};
	info.id = FilterId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_CAP_DISABLED;
	info.get_name = eqName;
	info.create = eqCreate;
	info.destroy = eqDestroy;
	info.update = eqUpdate;
	info.filter_audio = eqFilterAudio;
	info.get_defaults = eqDefaults;
	obs_register_source(&info);
}
