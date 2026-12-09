#include "ObsDisplay.hpp"

#include "Placeholder.hpp"
#include "SafeAreas.hpp"
#include "Scopes.hpp"

#include <util/platform.h>

#include <QMetaMethod>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <vector>

#if !defined(_WIN32) && !defined(__APPLE__)
#include <obs-nix-platform.h>
#endif

static bool toGsWindow(QWindow *window, gs_window &out)
{
#if defined(_WIN32)
	out.hwnd = reinterpret_cast<void *>(window->winId());
	return true;
#elif defined(__APPLE__)
	out.view = (id)window->winId();
	return true;
#else
	if (obs_get_nix_platform() != OBS_NIX_PLATFORM_X11_EGL)
		return false;
	out.id = uint32_t(window->winId());
	out.display = obs_get_nix_platform_display();
	return true;
#endif
}

ObsDisplay::ObsDisplay(Mode mode_, QWidget *parent) : QWidget(parent), mode(mode_)
{
	setAttribute(Qt::WA_PaintOnScreen);
	setAttribute(Qt::WA_StaticContents);
	setAttribute(Qt::WA_NoSystemBackground);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setAttribute(Qt::WA_DontCreateNativeAncestors);
	setAttribute(Qt::WA_NativeWindow);

	// Another monitor (its colours, HDR or not): the picture follows it.
	connect(windowHandle(), &QWindow::screenChanged, this, [this] {
		if (display)
			obs_display_update_color_space(display);
	});
	connect(windowHandle(), &QWindow::visibleChanged, this, [this](bool visible) {
		if (!visible)
			return;
		if (!display) {
			createDisplay();
		} else {
			resizeDisplay();
		}
	});
}

namespace {
// The thumbnails drawn at a lower rate (setThumbnail), read on the video thread each frame.
std::mutex thumbnailMutex;
std::vector<ObsDisplay *> thumbnails;
uint32_t thumbnailDivisor = 0; // 0 = not worked out yet, 1 = every frame

uint32_t workOutDivisor()
{
	const QByteArray fps = qgetenv("OBSMIX_THUMBNAIL_FPS");
	double wanted = 30; // at least 29.97: a 60p project draws them on every other frame, a 30p one on each
	if (!fps.isEmpty())
		wanted = fps.toDouble();
	else if (qgetenv("__NV_PRIME_RENDER_OFFLOAD") != "1")
		return 1; // one GPU: every frame (a Wayland session runs obsMix on XWayland: the same copy, 2026-12-05)
	obs_video_info ovi = {};
	if (wanted <= 0 || !obs_get_video_info(&ovi) || !ovi.fps_den)
		return 1;
	const double rate = double(ovi.fps_num) / ovi.fps_den;
	return uint32_t(std::max(1.0, std::round(rate / wanted)));
}
} // namespace

// libobs' video thread, before the frame is drawn: each thumbnail draws on one frame in `divisor`, the
// thumbnails spread over the frames (only a few swaps per frame). A skipped one keeps its last picture.
void ObsDisplay::paceThumbnails(void *, float)
{
	static uint64_t frame = 0;
	frame++;
	std::lock_guard<std::mutex> lock(thumbnailMutex);
	for (size_t i = 0; i < thumbnails.size(); i++) {
		ObsDisplay *d = thumbnails[i];
		if (!d->display)
			continue;
		bool everyFrame = false;
		if (d->pacedSource) {
			OBSSourceAutoRelease s = obs_weak_source_get_source(d->pacedSource);
			everyFrame = s && obs_source_get_deinterlace_mode(s) != OBS_DEINTERLACE_MODE_DISABLE;
		}
		obs_display_set_enabled(d->display, d->drawing && (everyFrame || (frame + i) % thumbnailDivisor == 0));
	}
}

void ObsDisplay::setThumbnail(bool on)
{
	std::lock_guard<std::mutex> lock(thumbnailMutex);
	if (!thumbnailDivisor) {
		thumbnailDivisor = workOutDivisor();
		if (thumbnailDivisor > 1) {
			obs_add_tick_callback(paceThumbnails, nullptr);
			blog(LOG_INFO, "[obsMix] thumbnails drawn on 1 frame in %u (PRIME offload)", thumbnailDivisor);
		}
	}
	if (thumbnailDivisor <= 1 || on == thumbnail)
		return;
	thumbnail = on;
	if (on)
		thumbnails.push_back(this);
	else
		thumbnails.erase(std::remove(thumbnails.begin(), thumbnails.end(), this), thumbnails.end());
}

void ObsDisplay::setPacedSource(obs_source_t *source)
{
	std::lock_guard<std::mutex> lock(thumbnailMutex);
	pacedSource = OBSGetWeakRef(source);
}

ObsDisplay::~ObsDisplay()
{
	setThumbnail(false); // before the display goes: the video thread reads it
	// Destroying the display waits for any in-flight draw callback, so the source can go after it.
	display = nullptr;
}

void ObsDisplay::setDrawing(bool on)
{
	drawing = on;
	if (display)
		obs_display_set_enabled(display, on);
}

void ObsDisplay::setScope(int mode)
{
	if (mode && !scopeOwner) {
		scopeOwner = std::make_unique<ScopeRenderer>();
		scope = scopeOwner.get();
	}
	if (scopeOwner)
		scopeOwner->setMode(mode);
}

void ObsDisplay::setSource(obs_source_t *newSource)
{
	std::lock_guard<std::mutex> lock(sourceMutex);
	source = newSource;
}

void ObsDisplay::setBaseSize(uint32_t width, uint32_t height)
{
	baseWidth = width;
	baseHeight = height;
}

QSize ObsDisplay::pixelSize() const
{
	return size() * devicePixelRatioF();
}

QSize ObsDisplay::renderSize() const
{
	const QSize window = pixelSize();
#if defined(__linux__)
	// Only when libobs-opengl scales on the copy (its present thread; OBS_X11_PRESENT_THREAD=0 turns it off).
	static const bool scaled = qEnvironmentVariable("OBS_X11_PRESENT_THREAD") != QLatin1String("0");
	obs_video_info ovi = {};
	if (scaled && window.width() > 0 && window.height() > 0 && obs_get_video_info(&ovi) && ovi.base_width && ovi.base_height) {
		const double f = std::max(double(ovi.base_width) / window.width(), double(ovi.base_height) / window.height());
		if (f < 1.0)
			return QSize(std::max(1, int(window.width() * f + 0.5)), std::max(1, int(window.height() * f + 0.5)));
	}
#endif
	return window;
}

void ObsDisplay::resizeDisplay()
{
	if (!display)
		return;
	// The same size (a tile shown again on another tab): nothing to do. Each call here waits for the graphics
	// thread, so 40 tiles shown at once each asking held the interface for a moment (docs/38).
	const QSize size = renderSize();
	if (size == lastRenderSize)
		return;
	obs_display_resize(display, size.width(), size.height());
	lastRenderSize = size;
}

void ObsDisplay::createDisplay()
{
	// Made as soon as the widget is shown, also when it is scrolled out of sight (not exposed): making
	// a display holds the graphics thread for a moment, so the input tiles further down make theirs
	// while the app opens (frames lost then are not counted), not at the first scroll on air.
	if (display || !windowHandle() || !isVisible())
		return;

	QSize size = renderSize();
	lastRenderSize = size;
	gs_init_data info = {};
	info.cx = uint32_t(size.width());
	info.cy = uint32_t(size.height());
	info.format = GS_BGRA;
	info.zsformat = GS_ZS_NONE;
	if (!toGsWindow(windowHandle(), info.window))
		return;

	OBSDisplay created = obs_display_create(&info, 0xFF000000);
	{
		std::lock_guard<std::mutex> lock(thumbnailMutex); // paceThumbnails reads it
		display = std::move(created);
	}
	if (display) {
		obs_display_add_draw_callback(display, draw, this);
		if (!drawing)
			obs_display_set_enabled(display, false);
	}
}

void ObsDisplay::paintEvent(QPaintEvent *event)
{
	createDisplay();
	QWidget::paintEvent(event);
}

void ObsDisplay::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	createDisplay();
	if (display && isVisible())
		resizeDisplay();
}

void ObsDisplay::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton) {
		emit clicked();
		if (width() > 0 && height() > 0)
			emit clickedAt(QPointF(event->position().x() / width(), event->position().y() / height()));
	}
	else if (event->button() == Qt::RightButton)
		emit contextMenuRequested(event->globalPosition().toPoint());
}

void ObsDisplay::mouseMoveEvent(QMouseEvent *event)
{
	if ((event->buttons() & Qt::LeftButton) && width() > 0 && height() > 0)
		emit draggedTo(QPointF(event->position().x() / width(), event->position().y() / height()));
}

void ObsDisplay::mouseReleaseEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton)
		emit released();
}

void ObsDisplay::wheelEvent(QWheelEvent *event)
{
	// Only a display that uses the wheel (Position page: zoom) keeps it; the others (input tiles,
	// monitors) let it through, so the input area scrolls with the mouse over a thumbnail.
	if (!isSignalConnected(QMetaMethod::fromSignal(&ObsDisplay::wheelTurned))) {
		event->ignore();
		return;
	}
	const double notches = event->angleDelta().y() / 120.0;
	if (notches != 0.0) {
		emit wheelTurned(notches, event->modifiers() & Qt::ControlModifier);
		event->accept();
	}
}

void ObsDisplay::mouseDoubleClickEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton)
		emit doubleClicked();
}

namespace {
// Made on the graphics thread the first time a display needs one; shared by all displays.
std::mutex placeholderMutex;
// By Placeholder::Kind; the last one is the Loading spinner.
gs_texture_t *placeholderTextures[Placeholder::KindCount + 1] = {};
constexpr int SpinnerTexture = Placeholder::KindCount;

gs_texture_t *placeholderTexture(int kind)
{
	if (kind <= 0 || kind > SpinnerTexture)
		return nullptr;
	std::lock_guard<std::mutex> lock(placeholderMutex);
	if (!placeholderTextures[kind]) {
		const QImage &image = kind == SpinnerTexture ? Placeholder::spinner() : Placeholder::image(Placeholder::Kind(kind));
		const uint8_t *bits = image.constBits();
		placeholderTextures[kind] = gs_texture_create(uint32_t(image.width()), uint32_t(image.height()), GS_RGBA, 1, &bits, 0);
	}
	return placeholderTextures[kind];
}
} // namespace

void ObsDisplay::releaseShared()
{
	std::lock_guard<std::mutex> lock(placeholderMutex);
	obs_enter_graphics();
	for (gs_texture_t *&tex : placeholderTextures) {
		gs_texture_destroy(tex);
		tex = nullptr;
	}
	obs_leave_graphics();
}

namespace {
// The Loading ring turning (one turn a second) over its place on the placeholder picture.
void drawSpinner(gs_texture_t *ring, gs_effect_t *effect, uint32_t bw, uint32_t bh)
{
	const float size = float(bw * Placeholder::SpinnerSize);
	const float turn = float(os_gettime_ns() % 1000000000ULL) / 1e9f;
	gs_blend_state_push();
	gs_enable_blending(true);
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA); // the picture is premultiplied
	gs_matrix_push();
	gs_matrix_translate3f(float(bw * Placeholder::SpinnerX), float(bh * Placeholder::SpinnerY), 0.0f);
	gs_matrix_rotaa4f(0.0f, 0.0f, 1.0f, turn * 6.2831853f);
	gs_matrix_translate3f(-size / 2.0f, -size / 2.0f, 0.0f);
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), ring);
	while (gs_effect_loop(effect, "Draw"))
		gs_draw_sprite(ring, 0, uint32_t(size), uint32_t(size));
	gs_matrix_pop();
	gs_blend_state_pop();
}
} // namespace

void ObsDisplay::draw(void *param, uint32_t cx, uint32_t cy)
{
	auto *self = static_cast<ObsDisplay *>(param);
	uint32_t bw = self->baseWidth;
	uint32_t bh = self->baseHeight;
	OBSSource fitted;
	if (self->fitSource && self->mode == Mode::Source) {
		{
			std::lock_guard<std::mutex> lock(self->sourceMutex);
			fitted = self->source;
		}
		// An async source (video) only gets its size once a frame was rendered: until then draw it
		// at the output size, which also makes it upload its first frame.
		if (fitted && obs_source_get_width(fitted) && obs_source_get_height(fitted)) {
			bw = obs_source_get_width(fitted);
			bh = obs_source_get_height(fitted);
		}
	}
	if (!bw || !bh) {
		obs_video_info ovi = {};
		if (!obs_get_video_info(&ovi))
			return;
		bw = ovi.base_width;
		bh = ovi.base_height;
	}
	if (!bw || !bh || !cx || !cy)
		return;

	OBSSource current;
	{
		std::lock_guard<std::mutex> lock(self->sourceMutex);
		current = self->source;
	}
	// Program: the Output, unless a source was given (the Fullscreen showing Preview, MultiView...).
	// A device that is not connected shows OFFLINE, not its last frame frozen; slides still loading, the spinner.
	const bool offline = self->placeholder >= int(Placeholder::Kind::OfflineVideo);
	const bool loading = self->placeholder == int(Placeholder::Kind::Loading);
	const bool mainTexture = self->mode == Mode::Program && !current;

	// Waveform / vectorscope: the scope alone, or the picture on the left and the scope on the right.
	ScopeRenderer *scope = self->scope;
	const int scopeMode = scope ? scope->mode() : 0;
	if (scopeMode)
		scope->capture(offline ? nullptr : current.Get(), mainTexture, bw, bh);
	const bool picture = !scopeMode || Scopes::withPicture(Scopes::Mode(scopeMode));
	const int areaW = scopeMode && picture ? int(cx) / 2 : int(cx);

	if (picture) {
		// Letterbox the canvas inside its area, keeping its aspect ratio.
		const double scale = std::min(double(areaW) / bw, double(cy) / bh);
		const int w = int(bw * scale);
		const int h = int(bh * scale);
		const int x = (areaW - w) / 2;
		const int y = (int(cy) - h) / 2;

		gs_viewport_push();
		gs_projection_push();
		gs_ortho(0.0f, float(bw), 0.0f, float(bh), -100.0f, 100.0f);
		gs_set_viewport(x, y, w, h);
		// Sound-only inputs (tiles, Preview): their picture behind them, never on air.
		if (const int kind = self->placeholder; kind && current) {
			if (gs_texture_t *tex = placeholderTexture(kind)) {
				gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
				gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), tex);
				while (gs_effect_loop(effect, "Draw"))
					gs_draw_sprite(tex, 0, bw, bh);
				if (gs_texture_t *ring = loading ? placeholderTexture(SpinnerTexture) : nullptr)
					drawSpinner(ring, effect, bw, bh);
			}
		}
		if (mainTexture)
			obs_render_main_texture();
		else if (current && !offline)
			obs_source_video_render(current);
		// Safe areas over the picture, in the monitor's own pixels (sharp at any size).
		if (const uint32_t g = self->guides)
			SafeAreas::draw(g, w, h);
		gs_projection_pop();
		gs_viewport_pop();
	}
	if (scopeMode)
		scope->draw(picture ? areaW : 0, 0, int(cx) - (picture ? areaW : 0), int(cy));
}
