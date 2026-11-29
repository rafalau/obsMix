#include "SrtOutput.hpp"

#include "SrtSender.hpp"

#include <QJsonDocument>

#include <obs.hpp>
#include <util/platform.h>

#include <QCoreApplication>

#include <chrono>
#include <cstring>

namespace {

constexpr int RetryMs = 2000; // between two attempts (connect, or listen again)

bool encoderAvailable(const char *id)
{
	const char *type = nullptr;
	for (size_t i = 0; obs_enum_encoder_types(i, &type); i++)
		if (std::strcmp(type, id) == 0)
			return true;
	return false;
}

QString tr(const char *text)
{
	return QCoreApplication::translate("SrtOutput", text);
}

} // namespace

SrtOutput::SrtOutput()
{
	thread = std::thread(&SrtOutput::run, this);
}

SrtOutput::~SrtOutput()
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		quit = true;
	}
	wake.notify_all();
	if (thread.joinable())
		thread.join();
}

void SrtOutput::configure(bool on, const SrtSettings &settings, video_t *video)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		enabled = on;
		wanted = settings;
		wantedVideo = video ? video : obs_get_video();
		suspended = false;
		generation++;
	}
	wake.notify_all();
}

void SrtOutput::suspend()
{
	std::unique_lock<std::mutex> lock(mutex);
	suspended = true;
	const uint64_t target = ++generation;
	wake.notify_all();
	// The thread drops everything it had for the older generation, then reports it.
	appliedChanged.wait(lock, [this, target] { return applied >= target || quit; });
}

QString SrtOutput::statusText() const
{
	std::lock_guard<std::mutex> lock(mutex);
	return status;
}

void SrtOutput::onStop(void *data, calldata_t *params)
{
	auto *self = static_cast<SrtOutput *>(data);
	self->lastCode = int(calldata_int(params, "code"));
	self->stopped = true;
}

void SrtOutput::run()
{
	OBSOutputAutoRelease output;
	OBSEncoderAutoRelease video, audio;
	SrtSettings current;
	video_t *currentVideo = nullptr;
	bool on = false;
	uint64_t running = 0;
	uint64_t nextTry = 0;
	bool everConnected = false;

	auto setStatus = [this](Engine::SrtState s, const QString &text) {
		stateValue = int(s);
		std::lock_guard<std::mutex> lock(mutex);
		status = text;
	};
	auto drop = [&] {
		if (output) {
			// Our SRT output stops at once, even a listener waiting for a caller.
			if (!stopped)
				obs_output_force_stop(output);
			signal_handler_disconnect(obs_output_get_signal_handler(output), "stop", onStop, this);
		}
		output = nullptr;
		video = nullptr;
		audio = nullptr;
		stopped = true;
		everConnected = false;
	};

	for (;;) {
		bool suspendedNow = false;
		{
			std::unique_lock<std::mutex> lock(mutex);
			wake.wait_for(lock, std::chrono::milliseconds(250), [&] { return quit || generation != running; });
			if (quit)
				break;
			if (generation != running) {
				lock.unlock();
				drop();
				lock.lock();
				current = wanted;
				currentVideo = wantedVideo;
				on = enabled && !suspended;
				suspendedNow = suspended;
				running = generation;
				applied = running;
				nextTry = 0;
				appliedChanged.notify_all();
			}
		}
		(void)suspendedNow;
		if (!on) {
			setStatus(Engine::SrtState::Off, tr("SRT output off"));
			continue;
		}

		if (!output) {
			// H.264 + AAC, a keyframe every second (a receiver joining sees a picture quickly),
			// headers repeated for receivers joining mid-stream.
			OBSDataAutoRelease vs = obs_data_create();
			obs_data_set_string(vs, "rate_control", "CBR");
			obs_data_set_int(vs, "bitrate", current.videoKbps);
			obs_data_set_int(vs, "keyint_sec", 1);
			obs_data_set_bool(vs, "repeat_headers", true);
			if (current.hardwareEncoder && encoderAvailable("obs_nvenc_h264_tex")) {
				// Low latency: NVENC's defaults (lookahead, B-frames) hold ~14 frames back.
				obs_data_set_int(vs, "bf", 0);
				obs_data_set_bool(vs, "lookahead", false);
				obs_data_set_string(vs, "tune", "ll");
				video = obs_video_encoder_create("obs_nvenc_h264_tex", "SRT Video", vs, nullptr);
			}
			if (!video) {
				obs_data_set_string(vs, "preset", "veryfast");
				obs_data_set_string(vs, "tune", "zerolatency");
				video = obs_video_encoder_create("obs_x264", "SRT Video", vs, nullptr);
			}
			OBSDataAutoRelease as = obs_data_create();
			obs_data_set_int(as, "bitrate", current.audioKbps);
			audio = obs_audio_encoder_create("ffmpeg_aac", "SRT Audio", as, 0, nullptr);
			OBSDataAutoRelease os = obs_data_create();
			obs_data_set_string(os, "url", current.url().toUtf8().constData());
			OBSDataAutoRelease srtJson = obs_data_create_from_json(
				QJsonDocument(current.toJson()).toJson(QJsonDocument::Compact).constData());
			obs_data_set_obj(os, "obsmix_srt", srtJson); // SrtSender's own connection (Linux)
			output = obs_output_create(SrtSender::OutputId, "SRT Output", os, nullptr);
			if (!video || !audio || !output) {
				drop();
				setStatus(Engine::SrtState::Off, tr("SRT output could not be created"));
				std::unique_lock<std::mutex> lock(mutex);
				wake.wait_for(lock, std::chrono::milliseconds(RetryMs), [&] { return quit || generation != running; });
				continue;
			}
			obs_encoder_set_video(video, currentVideo);
			obs_encoder_set_audio(audio, obs_get_audio());
			obs_output_set_video_encoder(output, video);
			obs_output_set_audio_encoder(output, audio, 0);
			obs_output_set_reconnect_settings(output, 0, 0); // we reconnect (also after a failed start)
			signal_handler_connect(obs_output_get_signal_handler(output), "stop", onStop, this);
			stopped = true;
		}

		if (obs_output_active(output)) {
			everConnected = true;
			dropped = obs_output_get_frames_dropped(output);
			const QString text = current.mode == SrtSettings::Mode::Listener
						     ? tr("SRT: sending (a receiver is connected to port %1)").arg(current.port)
						     : tr("SRT: sending to %1:%2").arg(current.host).arg(current.port);
			setStatus(Engine::SrtState::Connected, text);
			continue;
		}
		if (!stopped)
			continue; // starting: connecting, or listening for a caller
		const uint64_t now = os_gettime_ns() / 1000000;
		if (now < nextTry)
			continue;
		if (everConnected)
			blog(LOG_INFO, "[obsMix SRT] connection ended (code %d), %s again", lastCode.load(),
			     current.mode == SrtSettings::Mode::Listener ? "listening" : "connecting");
		everConnected = false;
		stopped = false;
		nextTry = now + RetryMs;
		if (!obs_output_start(output))
			stopped = true;
		const QString text = current.mode == SrtSettings::Mode::Listener
					     ? tr("SRT: waiting for a receiver on port %1").arg(current.port)
					     : tr("SRT: connecting to %1:%2").arg(current.host).arg(current.port);
		setStatus(Engine::SrtState::Waiting, text);
	}
	drop();
	std::lock_guard<std::mutex> lock(mutex);
	applied = ~uint64_t(0);
	appliedChanged.notify_all();
}
