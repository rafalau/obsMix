#pragma once

#include <obs.hpp>

#include <QWidget>

#include <atomic>
#include <atomic>
#include <memory>
#include <mutex>

class ScopeRenderer;

// Native child window that libobs renders into. Shows either one source (Preview, input
// thumbnails) or the composited program output (Output monitor).
class ObsDisplay : public QWidget {
	Q_OBJECT

public:
	enum class Mode { Source, Program };

	explicit ObsDisplay(Mode mode, QWidget *parent = nullptr);
	~ObsDisplay() override;

	void setSource(obs_source_t *source);
	// Off: the display stays (its window is kept, hidden) but draws nothing. Creating a window's display
	// costs 30-85 ms in the driver on Linux/NVIDIA (frames lost), so the Fullscreen is hidden, not closed.
	void setDrawing(bool on);
	// An input's thumbnail. On a hybrid laptop (screens on the integrated GPU, obsMix on NVIDIA; X11 or a
	// Wayland session, where obsMix runs on XWayland) every swap of a GL window is copied between the GPUs
	// while the video thread waits, and the thumbnails at 60 fps were what still lost frames (measured
	// 2026-12-03 on X11: 0 lost with them off, 0 at 30 fps; 2026-12-05 on Wayland, idle: 19 and 2 in 120 s
	// at 60 fps, 0 and 0 at 30 fps).
	// There a thumbnail is drawn at ~30 fps (never less than 29.97), half of them on each frame of a 60p
	// project; elsewhere this changes nothing.
	// OBSMIX_THUMBNAIL_FPS sets the rate (0 = every frame).
	void setThumbnail(bool on);
	// The input's own source behind a thumbnail. While it deinterlaces, its thumbnail is drawn on every
	// frame even when paced: libobs drops a deinterlaced picture that is not drawn in its tick, so a 29.97
	// interlaced input in a 59.94 project whose pictures fell on the frames not drawn stayed frozen in its tile.
	void setPacedSource(obs_source_t *source);
	void setBaseSize(uint32_t width, uint32_t height);
	// Source mode: fit the source by its own size (any size), instead of the output canvas.
	void setFitSource(bool on) { fitSource = on; }
	// A picture drawn behind the source (Placeholder::Kind; 0 = none): inputs with sound only.
	void setPlaceholder(int kind) { placeholder = kind; }
	// Safe areas / guides drawn over the picture (SafeAreas::Flag bits; 0 = none). Never in the output.
	void setGuides(uint32_t flags) { guides = flags; }
	// Waveform / vectorscope (Scopes::Mode; 0 = none), the colour-bars icon on the monitor's header.
	void setScope(int mode);
	// The shared placeholder textures: free them before libobs shuts down.
	static void releaseShared();

	QPaintEngine *paintEngine() const override { return nullptr; }

signals:
	void clicked();
	void clickedAt(const QPointF &fraction); // 0..1 across / down the widget
	// Dragging with the left button (the fraction of the widget the mouse is at now) and the wheel
	// (in notches: + away from the user; fine = Ctrl held, for small steps). Used to place a
	// picture with the mouse.
	void draggedTo(const QPointF &fraction);
	void released();
	void wheelTurned(double notches, bool fine);
	void doubleClicked();
	void contextMenuRequested(const QPoint &globalPos);

protected:
	void paintEvent(QPaintEvent *event) override;
	void resizeEvent(QResizeEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseDoubleClickEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void mouseReleaseEvent(QMouseEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;

private:
	void createDisplay();
	QSize pixelSize() const;
	// What the picture is drawn at: the window's size, but on Linux never more than the project's
	// size (a 4K Fullscreen of a 1080p project drew 4x the pixels each frame for nothing; the copy to
	// the window scales it up, libobs-opengl patch 0020).
	QSize renderSize() const;
	QSize lastRenderSize;
	void resizeDisplay();
	static void draw(void *param, uint32_t cx, uint32_t cy);

	Mode mode;
	OBSDisplay display;
	std::atomic<bool> drawing = true;
	bool thumbnail = false;
	static void paceThumbnails(void *, float);
	OBSWeakSource pacedSource; // guarded by thumbnailMutex
	std::mutex sourceMutex;
	OBSSource source;
	// 0 = follow the output size (Settings > Display); set for a source shown at its own size.
	std::atomic<uint32_t> baseWidth{0};
	std::atomic<uint32_t> baseHeight{0};
	std::atomic<bool> fitSource{false};
	std::atomic<int> placeholder{0};
	std::atomic<uint32_t> guides{0};
	std::unique_ptr<ScopeRenderer> scopeOwner;      // made the first time a scope is chosen
	std::atomic<ScopeRenderer *> scope{nullptr};    // what the draw callback uses
};
