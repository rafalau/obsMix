// Snapshot of the Output (camera button, API "Snapshot"): the picture the main canvas rendered last
// (Output with overlays and FTB), saved as JPG.
//
// All on a worker thread: the GPU copy is queued, and read back a frame later, so neither the
// video thread nor the UI waits for the GPU; the JPG is encoded and written there too.
#include "Engine.hpp"

#include <obs.h>
#include <util/platform.h>

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QPointer>
#include <QStandardPaths>

#include <atomic>
#include <thread>

namespace {
std::atomic<int> pendingSnapshots{0}; // shutdown waits for them (they use the graphics)
}

void Engine::waitForSnapshots()
{
	for (int i = 0; i < 100 && pendingSnapshots.load() > 0; i++)
		os_sleep_ms(10);
}

QString Engine::snapshotFolder()
{
	return QDir(QStandardPaths::writableLocation(QStandardPaths::PicturesLocation)).filePath(QStringLiteral("obsMix"));
}

void Engine::saveSnapshot(const QString &path, QObject *context, std::function<void(const QString &)> done)
{
	QString file = path;
	if (file.isEmpty())
		file = QDir(snapshotFolder())
			       .filePath(QStringLiteral("Snapshot %1.jpg").arg(QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HH-mm-ss-zzz"))));
	else if (QFileInfo(file).suffix().isEmpty())
		file += QStringLiteral(".jpg");
	const uint32_t w = baseWidth(), h = baseHeight();
	QPointer<QObject> guard(context);
	pendingSnapshots++;
	std::thread([file, w, h, guard, done] {
		QImage image;
		gs_stagesurf_t *stage = nullptr;
		bool queued = false;
		QImage::Format qformat = QImage::Format_RGBA8888;
		obs_enter_graphics();
		gs_texture_t *texture = obs_get_main_texture();
		// The canvas is BGRA (RGBA on some systems); the copy keeps its format.
		const gs_color_format format = texture ? gs_texture_get_color_format(texture) : GS_UNKNOWN;
		qformat = format == GS_RGBA ? QImage::Format_RGBA8888 : format == GS_BGRA ? QImage::Format_ARGB32 : QImage::Format_RGB32;
		if (texture && (format == GS_RGBA || format == GS_BGRA || format == GS_BGRX) && gs_texture_get_width(texture) == w &&
		    gs_texture_get_height(texture) == h) {
			stage = gs_stagesurface_create(w, h, format);
			if (stage) {
				gs_stage_texture(stage, texture);
				gs_flush();
				queued = true;
			}
		}
		obs_leave_graphics();
		if (queued) {
			os_sleep_ms(40); // the copy is done by then: mapping does not wait for the GPU
			obs_enter_graphics();
			uint8_t *data = nullptr;
			uint32_t linesize = 0;
			if (gs_stagesurface_map(stage, &data, &linesize)) {
				image = QImage(data, int(w), int(h), int(linesize), qformat).copy();
				gs_stagesurface_unmap(stage);
			}
			obs_leave_graphics();
		}
		if (stage) {
			obs_enter_graphics();
			gs_stagesurface_destroy(stage);
			obs_leave_graphics();
		}
		QString saved;
		if (!image.isNull()) {
			QDir().mkpath(QFileInfo(file).absolutePath());
			// No alpha in a JPG: the canvas is opaque anyway.
			if (image.convertToFormat(QImage::Format_RGB888).save(file, "JPG", 95))
				saved = file;
		}
		blog(saved.isEmpty() ? LOG_WARNING : LOG_INFO, "[obsMix] snapshot: %s",
		     saved.isEmpty() ? "failed" : saved.toUtf8().constData());
		pendingSnapshots--;
		if (guard)
			QMetaObject::invokeMethod(
				guard, [guard, done, saved] { if (guard && done) done(saved); }, Qt::QueuedConnection);
	}).detach();
}
