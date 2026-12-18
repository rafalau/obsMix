// Engine: clip recordings (docs/47), for plugins such as the cattle auction's lot videos (docs/48). One at a
// time, beside the main recording and independent of it: its own encoders, output (1-4), size and bitrates.
#include "Engine.hpp"

#include "NetOutputs.hpp"
#include "VideoEncoders.hpp"

#include <QDir>
#include <QFileInfo>
#include <QTimer>

#include <obs.h>

#include <algorithm>
#include <memory>

bool Engine::startClip(const QString &path, const ClipSettings &settings, QString *error)
{
	if (clipRecording()) {
		*error = tr("A clip is already recording.");
		return false;
	}
	if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
		*error = tr("Could not create the recording folder:\n%1").arg(QFileInfo(path).absolutePath());
		return false;
	}
	dropClipRuntime(); // what the last one left
	const int output = std::clamp(settings.output, 1, NetOutputSettings::Count);
	video_t *video = obs_get_video();
	if (output > 1) { // the view of Output 2-4, kept rendering while it records
		clipUsedOutput = output;
		applyNetOutputs();
		video = net ? net->outputs[size_t(output - 1)].video : nullptr;
		if (!video) {
			dropClipRuntime();
			applyNetOutputs();
			*error = tr("Output %1 is not running.").arg(output);
			return false;
		}
	}
	clipVideo = createVideoEncoder("Clip Video", settings.videoKbps);
	OBSDataAutoRelease audioSettings = obs_data_create();
	obs_data_set_int(audioSettings, "bitrate", settings.audioKbps);
	clipAudio = obs_audio_encoder_create("ffmpeg_aac", "Clip Audio", audioSettings, 0, nullptr);
	if (!clipVideo || !clipAudio) {
		dropClipRuntime();
		*error = tr("Could not create the recording encoders.");
		return false;
	}
	obs_encoder_set_video(clipVideo, video);
	obs_encoder_set_audio(clipAudio, obs_get_audio());
	const video_output_info *voi = video_output_get_info(video);
	if (settings.width > 0 && settings.height > 0 && voi &&
	    (uint32_t(settings.width) != voi->width || uint32_t(settings.height) != voi->height)) {
		obs_encoder_set_scaled_size(clipVideo, uint32_t(settings.width) & ~1u, uint32_t(settings.height) & ~1u);
		if (VideoEncoders::isHardware(clipVideo))
			obs_encoder_set_gpu_scale_type(clipVideo, OBS_SCALE_BICUBIC); // scaled on the GPU too
	}
	OBSDataAutoRelease outputSettings = obs_data_create();
	obs_data_set_string(outputSettings, "path", path.toUtf8().constData());
	clipOutput = obs_output_create("ffmpeg_muxer", "Clip", outputSettings, nullptr);
	obs_output_set_video_encoder(clipOutput, clipVideo);
	obs_output_set_audio_encoder(clipOutput, clipAudio, 0);
	if (!obs_output_start(clipOutput)) {
		const char *last = obs_output_get_last_error(clipOutput);
		*error = last ? QString::fromUtf8(last) : tr("The recording did not start.");
		const int used = clipUsedOutput;
		dropClipRuntime();
		if (used > 1)
			applyNetOutputs();
		return false;
	}
	clipCount++;
	clipPath = path;
	blog(LOG_INFO, "[obsMix] clip recording %s", outputLabel(output).toUtf8().constData());
	return true;
}

bool Engine::clipRecording() const
{
	return clipOutput && obs_output_active(clipOutput);
}

void Engine::stopClip(std::function<void(const QString &path)> done)
{
	if (!clipOutput) {
		if (done)
			done(QString());
		return;
	}
	obs_output_stop(clipOutput); // the file is finished in its own time: looked at every 100 ms
	const int count = clipCount;
	const QString path = clipPath;
	auto wait = std::make_shared<std::function<void()>>();
	// The pending timer holds it; the function itself only a weak reference (no cycle).
	*wait = [this, count, path, done, weak = std::weak_ptr<std::function<void()>>(wait)] {
		if (count != clipCount) // another clip began meanwhile: this file is closed already
			return done ? done(path) : void();
		if (clipRecording()) {
			if (auto again = weak.lock())
				QTimer::singleShot(100, this, [again] { (*again)(); });
			return;
		}
		const int used = clipUsedOutput;
		dropClipRuntime();
		if (used > 1 && started)
			applyNetOutputs(); // that output's view may stop rendering now
		blog(LOG_INFO, "[obsMix] clip recording stopped");
		if (done)
			done(path);
	};
	QTimer::singleShot(100, this, [wait] { (*wait)(); });
}

void Engine::dropClipRuntime()
{
	if (clipOutput && obs_output_active(clipOutput))
		obs_output_force_stop(clipOutput);
	clipOutput = nullptr;
	clipVideo = nullptr; // the encoders go before the view they are bound to
	clipAudio = nullptr;
	clipUsedOutput = 0;
}
