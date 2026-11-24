#pragma once

#include <QImage>
#include <QStringList>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

struct gs_texture;
struct gs_texture_render;
struct gs_stage_surface;
struct obs_source;
typedef struct obs_source obs_source_t;

// Waveform and vectorscope monitor over the Preview / Program monitors (docs/30), the usual modes
// (User Guide p. 233-235). Never in the output.
namespace Scopes {

enum Mode {
	None,
	WaveformRgbPreview,
	WaveformRgb,
	WaveformYPreview,
	WaveformY,
	ParadeRgbPreview,
	ParadeRgb,
	VectorscopePreview,
	Vectorscope,
	VectorscopeWaveformY,
	VectorscopeWaveformYPreview,
	ModeCount
};

QString name(Mode mode);
bool withPicture(Mode mode); // "+ Preview": the picture beside the scope

// The scope of a small RGBA picture (computed on a worker thread; the graticule included).
QImage render(Mode mode, const uint8_t *rgba, int width, int height, int stride);

} // namespace Scopes

// One monitor's scope. The graphics thread renders what the monitor shows into a small texture every
// few frames and reads it back a frame later (never waiting for the GPU); a worker thread turns it into
// the scope picture; the graphics thread draws the latest one.
class ScopeRenderer {
public:
	ScopeRenderer();
	~ScopeRenderer(); // after the display is gone (no draw running)

	void setMode(int mode) { modeNow = mode; }
	int mode() const { return modeNow; }

	// Graphics thread, inside the display's draw: the source shown (or the main texture: Program),
	// at its base size.
	void capture(obs_source_t *source, bool mainTexture, uint32_t baseWidth, uint32_t baseHeight);
	// Graphics thread: the latest scope, as large as fits the area (widget pixels), centred.
	void draw(int x, int y, int w, int h);

private:
	void work();

	static constexpr int CaptureWidth = 512, CaptureHeight = 288;
	std::atomic<int> modeNow{0};
	unsigned frames = 0;
	gs_texture_render *texrender = nullptr;
	gs_stage_surface *stage = nullptr;
	bool staged = false;
	gs_texture *texture = nullptr;
	int textureW = 0, textureH = 0;

	std::mutex mutex; // the hand-over between the threads only
	std::condition_variable wake;
	std::vector<uint8_t> frame; // waiting for the worker (empty: none)
	int frameMode = 0;
	QImage result; // waiting for the graphics thread (null: none)
	bool quit = false;
	std::thread worker;
};
