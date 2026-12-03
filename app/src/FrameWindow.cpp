#include "FrameWindow.hpp"

#include <QGuiApplication>
#include <QMouseEvent>
#include <QTimer>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <cstring>

#if defined(__linux__)
#include <sys/ipc.h>
#include <sys/shm.h>
#include <xcb/shm.h>
#include <xcb/xcb.h>
#endif

namespace {

constexpr const char *OutputId = "obsmix_frame_window";

void *outCreate(obs_data_t *settings, obs_output_t *)
{
	return reinterpret_cast<void *>(obs_data_get_int(settings, "self"));
}

void outDestroy(void *) {}

bool outStart(void *data)
{
	auto *self = static_cast<FrameWindow *>(data);
	if (!obs_output_can_begin_data_capture(self->output, 0))
		return false;
	return obs_output_begin_data_capture(self->output, 0);
}

void outStop(void *data, uint64_t)
{
	obs_output_end_data_capture(static_cast<FrameWindow *>(data)->output);
}

void outVideo(void *data, video_data *frame)
{
	FrameWindow::onFrame(data, frame);
}

const char *outName(void *)
{
	return "obsMix Fullscreen (X11)";
}

} // namespace

bool FrameWindow::wanted()
{
#if defined(__linux__)
	const QByteArray forced = qgetenv("OBSMIX_FULLSCREEN_X");
	if (!forced.isEmpty())
		return forced != "0";
	return qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") && qgetenv("__NV_PRIME_RENDER_OFFLOAD") == "1";
#else
	return false;
#endif
}

void FrameWindow::registerType()
{
	obs_output_info info = {};
	info.id = OutputId;
	info.flags = OBS_OUTPUT_VIDEO;
	info.get_name = outName;
	info.create = outCreate;
	info.destroy = outDestroy;
	info.start = outStart;
	info.stop = outStop;
	info.raw_video = outVideo;
	obs_register_output(&info);
}

FrameWindow::FrameWindow() : QWidget(nullptr)
{
	setAttribute(Qt::WA_PaintOnScreen);
	setAttribute(Qt::WA_NoSystemBackground);
	setAttribute(Qt::WA_OpaquePaintEvent);
	setAttribute(Qt::WA_NativeWindow);
	setCursor(Qt::BlankCursor);
}

FrameWindow::~FrameWindow()
{
	stop();
}

void FrameWindow::setSource(obs_source_t *newSource)
{
	if (newSource == source.Get())
		return;
	source = newSource;
	scheduleRestart();
}

void FrameWindow::setDrawing(bool on)
{
	if (on == drawing)
		return;
	drawing = on;
	if (on)
		scheduleRestart();
	else
		stop();
}

void FrameWindow::resizeEvent(QResizeEvent *event)
{
	QWidget::resizeEvent(event);
	scheduleRestart();
}

void FrameWindow::showEvent(QShowEvent *event)
{
	QWidget::showEvent(event);
	scheduleRestart();
}

void FrameWindow::hideEvent(QHideEvent *event)
{
	QWidget::hideEvent(event);
	stop();
}

void FrameWindow::mousePressEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton)
		emit clicked();
}

void FrameWindow::mouseDoubleClickEvent(QMouseEvent *event)
{
	if (event->button() == Qt::LeftButton)
		emit doubleClicked();
}

// Resizes come in bursts while the window goes full screen: rebuilt once, after them.
void FrameWindow::scheduleRestart()
{
	if (restartQueued)
		return;
	restartQueued = true;
	QTimer::singleShot(0, this, [this] {
		restartQueued = false;
		restart();
	});
}

void FrameWindow::restart()
{
	stop();
	obs_video_info ovi = {};
	if (!drawing || !isVisible() || !obs_get_video_info(&ovi) || !ovi.base_width || !ovi.base_height)
		return;
	const qreal dpr = devicePixelRatioF();
	const int ww = int(std::lround(width() * dpr)), wh = int(std::lround(height() * dpr));
	if (ww < 2 || wh < 2)
		return;
	// The picture fitted in the window, centred; the window's own background (black) around it.
	const double scale = std::min(double(ww) / ovi.base_width, double(wh) / ovi.base_height);
	frameWidth = std::max(2u, uint32_t(std::lround(ovi.base_width * scale)) & ~1u);
	frameHeight = std::max(2u, uint32_t(std::lround(ovi.base_height * scale)) & ~1u);
	const int x = (ww - int(frameWidth)) / 2, y = (wh - int(frameHeight)) / 2;

	video_t *video = nullptr;
	if (source) {
		view = obs_view_create();
		obs_view_set_source(view, 0, source);
		video = obs_view_add2(view, &ovi);
	} else {
		video = obs_get_video();
	}
	if (!video) {
		blog(LOG_WARNING, "[obsMix] Fullscreen (X11): no video to show");
		stop();
		return;
	}

	pending.assign(size_t(frameWidth) * frameHeight * 4, 0);
	ready = false;
	quit = false;
	thread = std::thread(&FrameWindow::present, this, uint32_t(winId()), x, y, frameWidth, frameHeight);

	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "self", reinterpret_cast<long long>(this));
	output = obs_output_create(OutputId, "obsMix Fullscreen", settings, nullptr);
	if (!output) {
		stop();
		return;
	}
	obs_output_set_media(output, video, obs_get_audio());
	video_scale_info conversion = {};
	conversion.format = VIDEO_FORMAT_BGRA;
	conversion.width = frameWidth;
	conversion.height = frameHeight;
	conversion.range = VIDEO_RANGE_FULL;
	conversion.colorspace = ovi.colorspace;
	obs_output_set_video_conversion(output, &conversion);
	if (!obs_output_start(output))
		blog(LOG_WARNING, "[obsMix] Fullscreen (X11): the output did not start");
	blog(LOG_INFO, "[obsMix] Fullscreen (X11, no GL): %ux%u at %d,%d in %dx%d", frameWidth, frameHeight, x, y, ww, wh);
}

void FrameWindow::stop()
{
	if (output) {
		obs_output_stop(output);
		obs_output_release(output); // a running frame callback is waited for
		output = nullptr;
	}
	if (view) {
		obs_view_remove(view);
		obs_view_destroy(view);
		view = nullptr;
	}
	{
		std::lock_guard<std::mutex> lock(mutex);
		quit = true;
	}
	wake.notify_all();
	if (thread.joinable())
		thread.join();
}

void FrameWindow::onFrame(void *param, video_data *frame)
{
	auto *self = static_cast<FrameWindow *>(param);
	const size_t row = size_t(self->frameWidth) * 4;
	{
		std::lock_guard<std::mutex> lock(self->mutex);
		if (self->pending.size() < row * self->frameHeight)
			return;
		const uint8_t *src = frame->data[0];
		for (uint32_t y = 0; y < self->frameHeight; y++)
			memcpy(self->pending.data() + row * y, src + size_t(frame->linesize[0]) * y, row);
		self->ready = true;
	}
	self->wake.notify_one();
}

// Its own X connection: puts each new frame in the window from shared memory, then waits for the X
// server to have read it (a round trip) before the next one. Only this thread waits for the screen.
void FrameWindow::present(uint32_t window, int x, int y, uint32_t width, uint32_t height)
{
#if defined(__linux__)
	xcb_connection_t *c = xcb_connect(nullptr, nullptr);
	if (xcb_connection_has_error(c)) {
		xcb_disconnect(c);
		blog(LOG_WARNING, "[obsMix] Fullscreen (X11): no X connection");
		return;
	}
	uint8_t depth = 24;
	if (xcb_get_geometry_reply_t *g = xcb_get_geometry_reply(c, xcb_get_geometry(c, window), nullptr)) {
		depth = g->depth;
		free(g);
	}
	const uint32_t black = 0;
	xcb_change_window_attributes(c, window, XCB_CW_BACK_PIXEL, &black);
	xcb_clear_area(c, 0, window, 0, 0, 0, 0);
	const xcb_gcontext_t gc = xcb_generate_id(c);
	xcb_create_gc(c, gc, window, 0, nullptr);

	const size_t bytes = size_t(width) * height * 4;
	const int shmId = shmget(IPC_PRIVATE, bytes, IPC_CREAT | 0600);
	auto *shm = shmId >= 0 ? static_cast<uint8_t *>(shmat(shmId, nullptr, 0)) : nullptr;
	if (shm == reinterpret_cast<uint8_t *>(-1))
		shm = nullptr;
	const xcb_shm_seg_t seg = xcb_generate_id(c);
	bool attached = false;
	if (shm) {
		xcb_generic_error_t *err = xcb_request_check(c, xcb_shm_attach_checked(c, seg, uint32_t(shmId), 0));
		attached = !err;
		free(err);
	}
	if (shmId >= 0)
		shmctl(shmId, IPC_RMID, nullptr); // freed when both sides detach
	if (!attached)
		blog(LOG_WARNING, "[obsMix] Fullscreen (X11): no shared memory with the X server, nothing shown");

	for (;;) {
		{
			std::unique_lock<std::mutex> lock(mutex);
			wake.wait(lock, [this] { return ready || quit; });
			if (quit)
				break;
			if (attached)
				memcpy(shm, pending.data(), bytes);
			ready = false;
		}
		if (!attached)
			continue;
		xcb_shm_put_image(c, window, gc, uint16_t(width), uint16_t(height), 0, 0, uint16_t(width), uint16_t(height),
				  int16_t(x), int16_t(y), depth, XCB_IMAGE_FORMAT_Z_PIXMAP, 0, seg, 0);
		free(xcb_get_input_focus_reply(c, xcb_get_input_focus(c), nullptr)); // the server has read it
	}

	if (attached)
		xcb_shm_detach(c, seg);
	if (shm)
		shmdt(shm);
	xcb_free_gc(c, gc);
	xcb_flush(c);
	xcb_disconnect(c);
#else
	(void)window;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
#endif
}
