// Engine: recording, streaming and frame statistics.

#include "Engine.hpp"
#include "VideoEncoders.hpp"

#include "Gpu.hpp"
#include "MediaProbe.hpp"
#include "StillImage.hpp"
#include "NetOutputs.hpp"
#include "PortraitSource.hpp"
#include "CleanFeed.hpp"

#include <util/platform.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QThread>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cstring>
#include <thread>

namespace {


} // namespace

OBSEncoderAutoRelease Engine::createVideoEncoder(const char *name, int bitrate)
{
	VideoEncoders::Options options;
	options.kbps = bitrate;
	options.keyintSec = 2;
	OBSEncoderAutoRelease encoder = VideoEncoders::create(name, options);
	if (encoder) {
		obs_encoder_set_video(encoder, obs_get_video());
		blog(LOG_INFO, "[obsMix] '%s' encodes with %s", name, VideoEncoders::label(encoder).toUtf8().constData());
	}
	return encoder;
}

static OBSEncoderAutoRelease createAudioEncoder(const char *name, int bitrate)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_int(settings, "bitrate", bitrate);
	OBSEncoderAutoRelease encoder = obs_audio_encoder_create("ffmpeg_aac", name, settings, 0, nullptr);
	if (encoder)
		obs_encoder_set_audio(encoder, obs_get_audio());
	return encoder;
}

bool Engine::startRecording(QString *error)
{
	if (recording())
		return true;

	QString dir = recordConfig.folder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)
						    : recordConfig.folder;
	if (!QDir().mkpath(dir)) {
		*error = tr("Could not create the recording folder:\n%1").arg(dir);
		return false;
	}
	const int output = recordConfig.output;
	lastRecordingPath = QDir(dir).filePath(QStringLiteral("obsMix %1%2.%3")
						       .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss"),
							    output > 1 ? QStringLiteral(" Output %1").arg(output) : QString(),
							    recordConfig.format));

	releaseRecording(); // what the last one left
	video_t *video = obs_get_video();
	if (output > 1) { // the view of Output 2-4, kept rendering while it records
		recordUsedOutput = output;
		applyNetOutputs();
		video = net ? net->outputs[size_t(output - 1)].video : nullptr;
		if (!video) {
			releaseRecording();
			*error = tr("Output %1 is not running.").arg(output);
			return false;
		}
	}
	recordVideo = createVideoEncoder("Record Video", recordConfig.videoKbps);
	recordAudio = createAudioEncoder("Record Audio", recordConfig.audioKbps);
	if (recordVideo)
		obs_encoder_set_video(recordVideo, video);
	if (!recordVideo || !recordAudio) {
		releaseRecording();
		*error = tr("Could not create the recording encoders.");
		return false;
	}

	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "path", lastRecordingPath.toUtf8().constData());
	recordOutput = obs_output_create("ffmpeg_muxer", "Record", settings, nullptr);
	obs_output_set_video_encoder(recordOutput, recordVideo);
	obs_output_set_audio_encoder(recordOutput, recordAudio, 0);

	if (!obs_output_start(recordOutput)) {
		const char *last = obs_output_get_last_error(recordOutput);
		*error = last ? QString::fromUtf8(last) : tr("The recording did not start.");
		releaseRecording();
		return false;
	}
	recordCount++;
	blog(LOG_INFO, "[obsMix] recording %s", outputLabel(output).toUtf8().constData());
	emit stateChanged();
	return true;
}

void Engine::stopRecording()
{
	if (recordOutput)
		obs_output_stop(recordOutput); // the file is finished in its own time
	releaseRecordingWhenStopped(recordCount);
	emit stateChanged();
}

void Engine::releaseRecordingWhenStopped(int count)
{
	QTimer::singleShot(500, this, [this, count] {
		if (count != recordCount || !recordOutput)
			return; // another recording began meanwhile
		if (recording())
			releaseRecordingWhenStopped(count);
		else
			releaseRecording();
	});
}

void Engine::dropRecordRuntime()
{
	if (recordOutput && obs_output_active(recordOutput))
		obs_output_force_stop(recordOutput);
	recordOutput = nullptr;
	recordVideo = nullptr; // the encoders go before the view they are bound to
	recordAudio = nullptr;
	recordUsedOutput = 0;
}

void Engine::releaseRecording()
{
	const int used = recordUsedOutput;
	dropRecordRuntime();
	if (used > 1 && started)
		applyNetOutputs(); // that output's view may stop rendering now
}

QString Engine::outputLabel(int output) const
{
	const OutputSettings &o = netConfig.outputs[size_t(std::clamp(output, 1, NetOutputSettings::Count) - 1)];
	QString shows = o.mainVideo() ? tr("Program") : o.overlays ? tr("Program, some overlays") : tr("Program, no overlays");
	if (output > 1 && o.source == OutputSettings::Source::Preview)
		shows = tr("Preview");
	else if (output > 1 && o.source == OutputSettings::Source::MultiView)
		shows = tr("MultiView");
	else if (output > 1 && o.source == OutputSettings::Source::Input)
		shows = o.inputNumber >= 1 && o.inputNumber <= int(inputList.size())
				? tr("Input %1 %2").arg(QString::number(o.inputNumber), inputList[size_t(o.inputNumber - 1)]->name)
				: tr("Input %1: none").arg(o.inputNumber);
	return tr("Output %1 (%2)").arg(QString::number(output), shows);
}

bool Engine::setVideoFormat(uint32_t w, uint32_t h, uint32_t num, uint32_t den, QString *error, bool remember)
{
	w &= ~1u; // NV12 needs even sizes
	h &= ~1u;
	if (w == width && h == height && num == fpsNum && den == fpsDen)
		return true;
	if (w < 64 || h < 64 || w > 7680 || h > 7680 || !num || !den) {
		*error = tr("Invalid video format.");
		return false;
	}
	if (recording() || streaming()) {
		*error = tr("Stop Recording and Streaming before changing the output size or frame rate.");
		return false;
	}

	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi)) {
		*error = tr("Video is not running.");
		return false;
	}
	dropRecordRuntime();
	// The NDI / SRT outputs hold the video too: they stop for the change and come back after it.
	stopNetOutputs();
	// Encoders are bound to the current video output, which the reset replaces: drop them so the
	// next stream creates new ones (the recording's went above).
	for (int c = 0; c < StreamSettings::Count; c++)
		releaseStream(c);

	const obs_video_info previous = ovi;
	ovi.base_width = ovi.output_width = w;
	ovi.base_height = ovi.output_height = h;
	ovi.fps_num = num;
	ovi.fps_den = den;
	const int result = obs_reset_video(&ovi);
	if (result != OBS_VIDEO_SUCCESS) {
		obs_video_info back = previous;
		obs_reset_video(&back);
		applyNetOutputs();
		*error = result == OBS_VIDEO_CURRENTLY_ACTIVE
				 ? tr("An output is still running; stop it and try again.")
				 : tr("Could not change the video format (code %1).").arg(result);
		return false;
	}
	blog(LOG_INFO, "[obsMix] video format: %ux%u @ %u/%u", w, h, num, den);
	applyNetOutputs();
	width = w;
	height = h;
	fpsNum = num;
	fpsDen = den;

	if (remember) {
		QSettings s;
		s.beginGroup("video");
		s.setValue("width", w);
		s.setValue("height", h);
		s.setValue("fpsNum", num);
		s.setValue("fpsDen", den);
	}

	// Every input is fitted to the output again; colours (and the FTB black) fill it. libobs keeps
	// item positions relative to the canvas aspect, so the origin must be set again too, or a
	// change of aspect (16:9 <-> vertical) moves the picture sideways or off screen.
	applyAllPlacements();
	photosFormatChanged();
	OBSDataAutoRelease size = obs_data_create();
	obs_data_set_int(size, "width", w);
	obs_data_set_int(size, "height", h);
	for (const auto &input : inputList) {
		if (input->type == InputType::Colour)
			obs_source_update(input->source, size);
	}
	if (blackSource)
		obs_source_update(blackSource, size);

	emit videoFormatChanged();
	emit stateChanged();
	return true;
}

bool Engine::recording() const
{
	return recordOutput && obs_output_active(recordOutput);
}

void Engine::setRecordingSettings(const RecordingSettings &settings)
{
	recordConfig = settings;
	// For the next recording (each one makes its own encoders); a running one goes on as it is.
	QSettings s;
	s.beginGroup("recording");
	s.setValue("folder", settings.folder);
	s.setValue("format", settings.format);
	s.setValue("videoKbps", settings.videoKbps);
	s.setValue("audioKbps", settings.audioKbps);
	s.setValue("output", settings.output);
}

static QString streamKey(int channel, const char *field)
{
	// Channel 1 keeps the keys it always had ("stream/server"...).
	return channel == 0 ? QStringLiteral("stream/%1").arg(QLatin1String(field))
			    : QStringLiteral("stream%1/%2").arg(channel + 1).arg(QLatin1String(field));
}

void Engine::loadStreamSettings()
{
	QSettings s;
	for (int c = 0; c < StreamSettings::Count; c++) {
		StreamSettings &st = streamConfigs[size_t(c)];
		st.enabled = s.value(streamKey(c, "enabled"), c == 0).toBool();
		st.name = s.value(streamKey(c, "name")).toString();
		st.server = s.value(streamKey(c, "server")).toString();
		st.key = s.value(streamKey(c, "key")).toString();
		st.videoKbps = s.value(streamKey(c, "videoKbps"), st.videoKbps).toInt();
		st.audioKbps = s.value(streamKey(c, "audioKbps"), st.audioKbps).toInt();
		st.output = std::clamp(s.value(streamKey(c, "output"), 1).toInt(), 1, NetOutputSettings::Count);
		st.width = s.value(streamKey(c, "width"), 0).toInt();
		st.height = s.value(streamKey(c, "height"), 0).toInt();
	}
}

void Engine::setStreamSettings(int channel, const StreamSettings &settings)
{
	if (channel < 0 || channel >= StreamSettings::Count)
		return;
	streamConfigs[size_t(channel)] = settings;
	// New settings need new encoders; a running stream keeps its own until it stops.
	if (!streaming(channel))
		releaseStream(channel);
	QSettings s;
	s.setValue(streamKey(channel, "enabled"), settings.enabled);
	s.setValue(streamKey(channel, "name"), settings.name);
	s.setValue(streamKey(channel, "server"), settings.server);
	s.setValue(streamKey(channel, "key"), settings.key);
	s.setValue(streamKey(channel, "videoKbps"), settings.videoKbps);
	s.setValue(streamKey(channel, "audioKbps"), settings.audioKbps);
	s.setValue(streamKey(channel, "output"), settings.output);
	s.setValue(streamKey(channel, "width"), settings.width);
	s.setValue(streamKey(channel, "height"), settings.height);
}

bool Engine::startStreaming(QString *error)
{
	QStringList problems;
	int started = 0;
	for (int c = 0; c < StreamSettings::Count; c++) {
		const StreamSettings &st = streamConfigs[size_t(c)];
		if (!st.enabled || !st.configured() || streaming(c))
			continue;
		QString why;
		if (startStream(c, &why))
			started++;
		else
			problems << QStringLiteral("%1: %2").arg(st.name.isEmpty() ? tr("Stream %1").arg(c + 1) : st.name, why);
	}
	if (!problems.isEmpty()) {
		*error = problems.join(QLatin1Char('\n'));
		return false;
	}
	if (!started && !streaming()) {
		*error = tr("No stream is enabled and configured (gear next to Stream).");
		return false;
	}
	return true;
}

bool Engine::startStream(int channel, QString *error)
{
	if (channel < 0 || channel >= StreamSettings::Count)
		return false;
	if (streaming(channel))
		return true;
	const StreamSettings &st = streamConfigs[size_t(channel)];
	if (!st.configured()) {
		*error = tr("Configure it first (gear next to Stream).");
		return false;
	}
	releaseStream(channel);
	StreamRuntime &rt = streams[size_t(channel)];

	// Standing up (Instagram-like): its own picture of that size, the output filling the height
	// with its sides cut off (PortraitSource) - never squeezed.
	const bool portrait = st.width > 0 && st.height > st.width;
	video_t *video = obs_get_video();
	if (portrait) {
		rt.portrait = PortraitSource::create(uint32_t(st.width), uint32_t(st.height));
		PortraitSource::setContent(rt.portrait, outputContent(st.output));
		rt.portraitOutput = st.output;
		rt.view = obs_view_create();
		obs_video_info ovi = {};
		obs_get_video_info(&ovi);
		ovi.base_width = ovi.output_width = uint32_t(st.width);
		ovi.base_height = ovi.output_height = uint32_t(st.height);
		obs_view_set_source(rt.view, 0, rt.portrait);
		video = rt.view ? obs_view_add2(rt.view, &ovi) : nullptr;
		if (!video) {
			releaseStream(channel);
			*error = tr("Could not prepare the vertical picture.");
			return false;
		}
	}
	// The output it sends: the Program, or the view of Output 2-4 (kept rendering while it streams).
	rt.usedOutput = portrait ? 0 : st.output;
	if (!portrait && st.output > 1) {
		applyNetOutputs();
		video = net ? net->outputs[size_t(st.output - 1)].video : nullptr;
		if (!video) {
			rt.usedOutput = 0;
			applyNetOutputs();
			*error = tr("Output %1 is not running.").arg(st.output);
			return false;
		}
	}

	OBSDataAutoRelease serviceSettings = obs_data_create();
	obs_data_set_string(serviceSettings, "server", st.server.trimmed().toUtf8().constData());
	obs_data_set_string(serviceSettings, "key", st.key.trimmed().toUtf8().constData());
	const QByteArray name = QStringLiteral("Stream %1").arg(channel + 1).toUtf8();
	rt.service = obs_service_create("rtmp_custom", name.constData(), serviceSettings, nullptr);
	// The graphics card's encoder when there is one, else x264 (VideoEncoders).
	rt.video = createVideoEncoder((name + " Video").constData(), st.videoKbps);
	rt.audio = createAudioEncoder((name + " Audio").constData(), st.audioKbps);
	if (!rt.service || !rt.video || !rt.audio) {
		releaseStream(channel);
		*error = tr("Could not prepare the stream.");
		return false;
	}
	obs_encoder_set_video(rt.video, video);
	const video_output_info *voi = video_output_get_info(video);
	if (!portrait && st.width > 0 && st.height > 0 && voi && (uint32_t(st.width) != voi->width || uint32_t(st.height) != voi->height)) {
		obs_encoder_set_scaled_size(rt.video, uint32_t(st.width), uint32_t(st.height));
		if (VideoEncoders::isHardware(rt.video))
			obs_encoder_set_gpu_scale_type(rt.video, OBS_SCALE_BICUBIC); // scaled on the GPU too
	}
	rt.output = obs_output_create("rtmp_output", name.constData(), nullptr, nullptr);
	obs_output_set_reconnect_settings(rt.output, 20, 2); // a dropped connection is tried again (libobs's default, said here)
	watchStream(channel);
	obs_output_set_service(rt.output, rt.service);
	obs_output_set_video_encoder(rt.output, rt.video);
	obs_output_set_audio_encoder(rt.output, rt.audio, 0);
	if (!obs_output_start(rt.output)) {
		const char *last = obs_output_get_last_error(rt.output);
		*error = last ? QString::fromUtf8(last) : tr("The stream did not start.");
		releaseStream(channel);
		streamStartFailed(channel, *error);
		return false;
	}
	blog(LOG_INFO, "[obsMix] stream %d started: output %d, size %dx%d (0 = the output's), %d kbps, encoder %s",
	     channel + 1, st.output, st.width, st.height, st.videoKbps, obs_encoder_get_id(rt.video));
	emit stateChanged();
	return true;
}

void Engine::stopStream(int channel)
{
	if (channel < 0 || channel >= StreamSettings::Count)
		return;
	StreamRuntime &rt = streams[size_t(channel)];
	if (rt.output)
		obs_output_stop(rt.output); // ends the connection cleanly
	// Its encoders (maybe bound to an output's view) go once it has really stopped.
	QTimer::singleShot(3000, this, [this, channel] {
		if (!streaming(channel))
			releaseStream(channel);
	});
	emit stateChanged();
}

void Engine::stopStreaming()
{
	for (int c = 0; c < StreamSettings::Count; c++)
		if (streaming(c))
			stopStream(c);
	emit stateChanged();
}

bool Engine::streaming(int channel) const
{
	const StreamRuntime &rt = streams[size_t(channel)];
	return rt.output && obs_output_active(rt.output);
}

bool Engine::streaming() const
{
	for (int c = 0; c < StreamSettings::Count; c++)
		if (streaming(c))
			return true;
	return false;
}

void Engine::dropStreamRuntime(StreamRuntime &rt)
{
	unwatchStream(rt);
	if (rt.output && obs_output_active(rt.output))
		obs_output_force_stop(rt.output);
	rt.output = nullptr;
	rt.service = nullptr;
	rt.video = nullptr; // the encoders go before the view they are bound to
	rt.audio = nullptr;
	if (rt.view) {
		obs_view_remove(rt.view);
		obs_view_set_source(rt.view, 0, nullptr);
		obs_view_destroy(rt.view);
		rt.view = nullptr;
	}
	rt.portrait = nullptr;
	rt.portraitOutput = 0;
}

obs_source_t *Engine::outputContent(int output)
{
	if (output <= 1 || output > NetOutputSettings::Count)
		return nullptr;
	const OutputSettings &o = netConfig.outputs[size_t(output - 1)];
	switch (o.source) {
	case OutputSettings::Source::Preview:
		return previewInput ? previewInput->sceneSource() : nullptr;
	case OutputSettings::Source::MultiView:
		return multiview;
	case OutputSettings::Source::Input:
		return o.inputNumber >= 1 && o.inputNumber <= int(inputList.size())
			       ? inputList[size_t(o.inputNumber - 1)]->sceneSource()
			       : nullptr;
	case OutputSettings::Source::Program:
		if (o.mainVideo())
			break;
		CleanFeed::setOverlays(cleanFeeds[size_t(output - 1)], o.overlays);
		return cleanFeeds[size_t(output - 1)];
	}
	return nullptr;
}

void Engine::releaseStream(int channel)
{
	StreamRuntime &rt = streams[size_t(channel)];
	const int used = rt.usedOutput;
	dropStreamRuntime(rt);
	rt.usedOutput = 0;
	if (used > 1 && started)
		applyNetOutputs(); // that output's view may stop rendering now
}

void Engine::releaseStreamsOn(int output)
{
	for (int c = 0; c < StreamSettings::Count; c++) {
		StreamRuntime &rt = streams[size_t(c)];
		if (rt.usedOutput != output)
			continue;
		blog(LOG_WARNING, "[obsMix] stream %d stopped: output %d changed", c + 1, output);
		dropStreamRuntime(rt);
		rt.usedOutput = 0;
	}
}

bool Engine::streamUsesOutput(int output) const
{
	for (const StreamRuntime &rt : streams)
		if (rt.usedOutput == output)
			return true;
	return false;
}

Engine::FrameStats Engine::frameStats() const
{
	FrameStats st;
	st.rendered = obs_get_total_frames();
	st.renderLagged = obs_get_lagged_frames();
	if (video_t *video = obs_get_video()) {
		st.encoded = video_output_get_total_frames(video);
		st.encodeSkipped = video_output_get_skipped_frames(video);
	}
	std::vector<obs_output_t *> outs{recordOutput.Get()};
	for (const StreamRuntime &rt : streams)
		outs.push_back(rt.output.Get());
	for (obs_output_t *out : outs)
		if (out && obs_output_active(out))
			st.outputDropped += obs_output_get_frames_dropped(out);
	if (net)
		for (const OutputRuntime &rt : net->outputs)
			if (rt.srt)
				st.outputDropped += rt.srt->droppedFrames();
	return st;
}

Engine::FrameStats Engine::shownFrameStats()
{
	FrameStats st = frameStats();
	if (!dropsCounting) {
		if (openedAt.isValid() && openedAt.elapsed() >= OpeningMs) {
			dropsCounting = true;
			if (dropsBase.renderLagged || dropsBase.encodeSkipped)
				blog(LOG_INFO, "[obsMix] frames lost while opening (not counted): %u render, %u encoding",
				     dropsBase.renderLagged, dropsBase.encodeSkipped);
		} else {
			dropsBase = st;
		}
	}
	// A new video format makes a new video output, whose counters start again from 0: the base
	// starts again with them (subtracting the old base wrapped round to billions: "Drops 4294967...").
	if (st.encoded < dropsBase.encoded || st.encodeSkipped < dropsBase.encodeSkipped) {
		dropsBase.encoded = st.encoded;
		dropsBase.encodeSkipped = st.encodeSkipped;
	}
	if (st.rendered < dropsBase.rendered || st.renderLagged < dropsBase.renderLagged) {
		dropsBase.rendered = st.rendered;
		dropsBase.renderLagged = st.renderLagged;
	}
	st.rendered -= dropsBase.rendered;
	st.renderLagged -= dropsBase.renderLagged;
	st.encoded -= dropsBase.encoded;
	st.encodeSkipped -= dropsBase.encodeSkipped;
	// Output drops are counted by each running output: one that stops takes its own with it.
	if (st.outputDropped < outputDroppedBase)
		outputDroppedBase = st.outputDropped;
	st.outputDropped -= outputDroppedBase;
	return st;
}

void Engine::resetFrameStats()
{
	const FrameStats st = frameStats();
	const FrameStats shown = shownFrameStats();
	blog(LOG_INFO, "[obsMix] statistics reset by the operator (had %u render, %u encoding, %d output frames lost)",
	     shown.renderLagged, shown.encodeSkipped, shown.outputDropped);
	dropsCounting = true;
	dropsBase = st;
	outputDroppedBase = st.outputDropped;
	emit frameStatsReset();
}

std::vector<Engine::OutputReport> Engine::outputReport() const
{
	std::vector<OutputReport> out;
	auto fromOutput = [&](obs_output_t *o, const QString &name, const QString &detail) {
		OutputReport r;
		r.name = name;
		r.detail = detail;
		r.active = o && obs_output_active(o);
		if (r.active) {
			r.bytes = obs_output_get_total_bytes(o);
			r.dropped = obs_output_get_frames_dropped(o);
			r.total = obs_output_get_total_frames(o);
			r.congestion = obs_output_get_congestion(o);
		}
		out.push_back(r);
	};
	fromOutput(recordOutput.Get(), QCoreApplication::translate("Engine", "Record"), lastRecordingPath);
	for (int i = 0; i < StreamSettings::Count; i++) {
		const StreamSettings &s = streamConfigs[size_t(i)];
		QString name = QCoreApplication::translate("Engine", "Stream %1").arg(i + 1);
		if (!s.name.isEmpty())
			name += QStringLiteral(" (%1)").arg(s.name);
		fromOutput(streams[size_t(i)].output.Get(), name, QString());
	}
	if (net)
		for (size_t i = 0; i < net->outputs.size(); i++) {
			const OutputRuntime &rt = net->outputs[i];
			if (!rt.running)
				continue;
			QStringList kinds;
			if (rt.ndi)
				kinds << QStringLiteral("NDI");
			if (rt.omt)
				kinds << QStringLiteral("OMT");
			if (rt.srt)
				kinds << QStringLiteral("SRT");
			if (rt.rtsp)
				kinds << QStringLiteral("RTSP");
			if (kinds.isEmpty())
				continue;
			OutputReport r;
			r.name = QCoreApplication::translate("Engine", "Output %1: %2").arg(i + 1).arg(kinds.join(QStringLiteral(" + ")));
			r.active = true;
			r.dropped = rt.srt ? rt.srt->droppedFrames() : 0;
			out.push_back(r);
		}
	return out;
}

double Engine::cpuUsage()
{
	return cpuInfo ? os_cpu_usage_info_query(cpuInfo) : 0.0;
}
