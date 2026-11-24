#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <vector>

// One mix taken out of the audio mixer for someone else to read (a Video Call guest's return:
// Master / Headphones / a bus, minus the guest's own voice - AudioEngine::addTap, docs/25).
// Single writer (the audio thread, inside AudioEngine::render) and single reader (the call's own
// thread): a ring made in advance, no locks and no allocation on the audio thread. When the reader
// falls behind, the oldest audio is dropped.
class AudioTap {
public:
	// Which mix: Master, Headphones or bus A..G (Bus + index).
	enum Mix : int { Master = 0, Headphones = -1, BusA = 1 };

	AudioTap(uint32_t sampleRate_, size_t seconds = 2) : sampleRate(sampleRate_), ring(size_t(sampleRate_) * seconds * 2)
	{
	}

	const uint32_t sampleRate;

	// Audio thread: stereo, planar in.
	void write(const float *left, const float *right, size_t frames)
	{
		const size_t cap = ring.size() / 2;
		size_t w = writePos.load(std::memory_order_relaxed);
		for (size_t i = 0; i < frames; i++) {
			const size_t at = (w % cap) * 2;
			ring[at] = left[i];
			ring[at + 1] = right[i];
			w++;
		}
		writePos.store(w, std::memory_order_release);
	}

	// Reader: up to `frames` stereo frames, interleaved. Returns how many were read.
	size_t read(float *interleaved, size_t frames)
	{
		const size_t cap = ring.size() / 2;
		const size_t w = writePos.load(std::memory_order_acquire);
		size_t r = readPos;
		if (w - r > cap)
			r = w - cap; // the reader fell behind: skip what was overwritten
		const size_t n = std::min(frames, w - r);
		for (size_t i = 0; i < n; i++) {
			const size_t at = ((r + i) % cap) * 2;
			interleaved[i * 2] = ring[at];
			interleaved[i * 2 + 1] = ring[at + 1];
		}
		readPos = r + n;
		return n;
	}
	size_t available() const { return writePos.load(std::memory_order_acquire) - readPos; }
	void skipAll() { readPos = writePos.load(std::memory_order_acquire); }

	// Set by AudioEngine (under its mutex): what this tap carries.
	int mix = Master;
	void *exclude = nullptr; // obs_source_t* whose own audio is taken out (mix-minus)

private:
	std::vector<float> ring;
	std::atomic<size_t> writePos{0};
	size_t readPos = 0; // reader only
};
