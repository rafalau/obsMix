// --selftest: a camera / capture card opens in the size and frame rate chosen in Add Input (Linux: V4L2,
// CameraModes.cpp). Two modes of the first device: its biggest size at its fastest rate (on a USB 2 webcam
// that is MJPEG) and 640x480 (raw). Skipped with no camera connected.

#include "SelfTest.hpp"

#include "CameraModes.hpp"
#include "Engine.hpp"

#include <obs.h>

#include <memory>

void SelfTest::addCameraModeChecks()
{
#ifdef __linux__
	struct Run {
		QString device, name;
		QStringList sizes;
		Input *input = nullptr;
	};
	auto run = std::make_shared<Run>();
	auto tryMode = [this, run](const QString &size) {
		// After the one before is gone: the device stays busy until its capture thread stops (~0.2 s).
		add(1500, [this, run, size] {
			if (run->device.isEmpty() || !run->sizes.contains(size))
				return;
			const auto rates = CameraModes::frameRates(run->device, size);
			const qint64 rate = rates.isEmpty() ? 0 : rates.first().second;
			run->input = engine->addCameraInput(QStringLiteral("selftest camera %1").arg(size), run->device, size, rate,
							   QString::fromLatin1(Engine::CameraNoAudio));
			if (run->input)
				engine->setPreview(run->input);
		});
		add(4000, [this, run, size] {
			if (run->device.isEmpty() || !run->sizes.contains(size))
				return;
			const uint32_t w = run->input ? obs_source_get_width(run->input->source) : 0;
			const uint32_t h = run->input ? obs_source_get_height(run->input->source) : 0;
			const auto rates = CameraModes::frameRates(run->device, size);
			check(QStringLiteral("Camera: abre na resolucao escolhida (%1 a %2 fps)")
				      .arg(size, rates.isEmpty() ? QStringLiteral("?") : rates.first().first),
			      QStringLiteral("%1x%2").arg(w).arg(h) == size, QStringLiteral("%1: %2x%3").arg(run->name).arg(w).arg(h));
			if (run->input)
				engine->removeInput(run->input);
			run->input = nullptr;
		});
	};
	add(0, [this, run] {
		QStringList ids;
		const QStringList names = engine->cameraDevices(&ids);
		for (int i = 0; i < ids.size(); i++)
			if (!CameraModes::resolutions(ids[i]).isEmpty()) {
				run->device = ids[i];
				run->name = names.value(i);
				run->sizes = CameraModes::resolutions(ids[i]);
				break;
			}
		if (run->device.isEmpty())
			report << QStringLiteral("SKIP  Camera: resolucao e frame rate  (no camera connected)");
	});
	// The biggest size (fastest rate), then 640x480 when offered.
	add(0, [this, run] {
		if (run->device.isEmpty())
			return;
		const QString size = run->sizes.first();
		const auto rates = CameraModes::frameRates(run->device, size);
		run->input = engine->addCameraInput(QStringLiteral("selftest camera big"), run->device, size,
						   rates.isEmpty() ? 0 : rates.first().second, QString::fromLatin1(Engine::CameraNoAudio));
		if (run->input)
			engine->setPreview(run->input);
	});
	add(5000, [this, run] {
		if (run->device.isEmpty())
			return;
		const QString size = run->sizes.first();
		const uint32_t w = run->input ? obs_source_get_width(run->input->source) : 0;
		const uint32_t h = run->input ? obs_source_get_height(run->input->source) : 0;
		check(QStringLiteral("Camera: abre na resolucao escolhida (a maior, %1)").arg(size),
		      QStringLiteral("%1x%2").arg(w).arg(h) == size, QStringLiteral("%1: %2x%3").arg(run->name).arg(w).arg(h));
		if (run->input)
			engine->removeInput(run->input);
		run->input = nullptr;
	});
	tryMode(QStringLiteral("1920x1080")); // a USB 2 device: MJPEG (raw stops at 5 fps there)
	tryMode(QStringLiteral("640x480"));
#endif
}
