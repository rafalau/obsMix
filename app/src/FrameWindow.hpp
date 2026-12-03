#pragma once

// The Fullscreen without OpenGL, for an X11 session on a hybrid laptop (the screens on the integrated GPU,
// obsMix drawing on NVIDIA through PRIME offload). There every swap of a GL window is copied from one GPU
// to the other while the video thread waits: the Fullscreen alone lost ~60 frames in 10 s (1080p60,
// measured 2026-12-03). Here libobs hands over each frame already converted (BGRA, at the size it is
// shown), as it does for NDI, and a thread of our own puts it in the window through X shared memory: the
// video thread never waits for the screen. Elsewhere (Wayland, one GPU) the Fullscreen stays an ObsDisplay.

#include "ObsDisplay.hpp"

#include <QWidget>

#include <obs.hpp>

#include <condition_variable>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

class FrameWindow : public QWidget {
	Q_OBJECT

public:
	// X11 session + PRIME offload (OBSMIX_FULLSCREEN_X=1/0 forces it on/off).
	static bool wanted();
	static void registerType(); // its libobs output, once at start

	FrameWindow();
	~FrameWindow() override;

	void setSource(obs_source_t *source); // nullptr: the Output
	void setDrawing(bool on);

	static void onFrame(void *param, video_data *frame); // libobs' video thread
	obs_output_t *output = nullptr;

signals:
	void clicked();
	void doubleClicked();

protected:
	QPaintEngine *paintEngine() const override { return nullptr; } // the picture comes from the thread
	void paintEvent(QPaintEvent *) override {}
	void resizeEvent(QResizeEvent *event) override;
	void showEvent(QShowEvent *event) override;
	void hideEvent(QHideEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;

private:
	void scheduleRestart();
	void restart(); // for the current source, size and drawing
	void stop();
	void present(uint32_t window, int x, int y, uint32_t width, uint32_t height);

	OBSSource source;
	bool drawing = true;
	bool restartQueued = false;
	obs_view_t *view = nullptr;

	std::thread thread;
	std::mutex mutex; // pending, ready, quit
	std::condition_variable wake;
	std::vector<uint8_t> pending; // the newest frame, BGRA, width * height * 4
	uint32_t frameWidth = 0, frameHeight = 0;
	bool ready = false;
	bool quit = false;
};

// The Fullscreen is an ObsDisplay or a FrameWindow: calls `f` with the one `window` is.
template<typename F> void withFullscreenView(QWidget *window, F f)
{
	if (auto *d = qobject_cast<ObsDisplay *>(window))
		f(d);
	else if (auto *w = qobject_cast<FrameWindow *>(window))
		f(w);
}
