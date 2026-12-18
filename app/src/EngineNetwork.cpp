// Engine: SRT input; the 4 outputs sent over NDI and SRT; the MultiView (docs/20, docs/21).

#include "Engine.hpp"

#include "Ndi.hpp"
#include "SrtInput.hpp"
#include "SrtLink.hpp"
#include "VideoCall.hpp"

#include "Multiview.hpp"
#include "NetOutputs.hpp"
#include "PortraitSource.hpp"
#include "CleanFeed.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QUrl>

#include <algorithm>

namespace {

const char *modeName(SrtSettings::Mode mode)
{
	switch (mode) {
	case SrtSettings::Mode::Listener:
		return "listener";
	case SrtSettings::Mode::Rendezvous:
		return "rendezvous";
	case SrtSettings::Mode::Caller:
		break;
	}
	return "caller";
}

} // namespace

QString SrtSettings::url() const
{
	const QString h = mode == Mode::Listener ? QStringLiteral("0.0.0.0") : host.trimmed();
	QString u = QStringLiteral("srt://%1:%2?mode=%3&latency=%4")
			    .arg(h)
			    .arg(port)
			    .arg(QLatin1String(modeName(mode)))
			    .arg(qint64(std::max(0, latencyMs)) * 1000);
	if (!passphrase.isEmpty())
		u += QStringLiteral("&pbkeylen=%1&passphrase=%2")
			     .arg(keyLength)
			     .arg(QString::fromUtf8(QUrl::toPercentEncoding(passphrase)));
	if (!streamId.isEmpty())
		u += QStringLiteral("&streamid=%1").arg(QString::fromUtf8(QUrl::toPercentEncoding(streamId)));
	return u;
}

SrtLink::Options SrtSettings::linkOptions() const
{
	SrtLink::Options o;
	o.mode = mode == Mode::Listener ? SrtLink::Mode::Listener : mode == Mode::Rendezvous ? SrtLink::Mode::Rendezvous : SrtLink::Mode::Caller;
	o.host = host.trimmed().toStdString();
	o.port = port;
	o.localPort = localPort;
	o.latencyMs = latencyMs;
	o.passphrase = passphrase.toStdString();
	o.keyLength = keyLength;
	o.streamId = streamId.toStdString();
	return o;
}

QString SrtSettings::describe() const
{
	switch (mode) {
	case Mode::Listener:
		return QStringLiteral("Listener %1").arg(port);
	case Mode::Rendezvous:
		return QStringLiteral("Rendezvous %1:%2").arg(host).arg(port);
	case Mode::Caller:
		break;
	}
	return QStringLiteral("Caller %1:%2").arg(host).arg(port);
}

QJsonObject SrtSettings::toJson() const
{
	return QJsonObject{{"mode", modeName(mode)},
			   {"host", host},
			   {"port", port},
			   {"localPort", localPort},
			   {"latencyMs", latencyMs},
			   {"passphrase", passphrase},
			   {"keyLength", keyLength},
			   {"streamId", streamId},
			   {"hardwareDecoder", hardwareDecoder},
			   {"videoKbps", videoKbps},
			   {"audioKbps", audioKbps},
			   {"audioMix", audioMix},
			   {"hardwareEncoder", hardwareEncoder}};
}

SrtSettings SrtSettings::fromJson(const QJsonObject &o)
{
	SrtSettings s;
	const QString mode = o["mode"].toString();
	s.mode = mode == QLatin1String("listener")     ? Mode::Listener
		 : mode == QLatin1String("rendezvous") ? Mode::Rendezvous
						       : Mode::Caller;
	s.host = o["host"].toString();
	s.port = std::clamp(o["port"].toInt(s.port), 1, 65535);
	s.localPort = std::clamp(o["localPort"].toInt(0), 0, 65535);
	s.latencyMs = std::clamp(o["latencyMs"].toInt(s.latencyMs), 20, 8000);
	s.passphrase = o["passphrase"].toString();
	const int key = o["keyLength"].toInt(32);
	s.keyLength = key == 16 || key == 24 ? key : 32;
	s.streamId = o["streamId"].toString();
	s.hardwareDecoder = o["hardwareDecoder"].toBool(true);
	s.videoKbps = std::clamp(o["videoKbps"].toInt(s.videoKbps), 200, 100000);
	s.audioKbps = std::clamp(o["audioKbps"].toInt(s.audioKbps), 32, 512);
	s.audioMix = std::clamp(o["audioMix"].toInt(0), 0, AudioEngine::BusCount);
	s.hardwareEncoder = o["hardwareEncoder"].toBool(true);
	return s;
}

Input *Engine::addOmtInput(const QString &source)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "omt_name", source.toUtf8().constData());
	// The input is named after the source ("Camera 1" of "MACHINE (Camera 1)"), as for NDI.
	const qsizetype open = source.indexOf(QLatin1Char('(')), close = source.lastIndexOf(QLatin1Char(')'));
	const QString name = open >= 0 && close > open ? source.mid(open + 1, close - open - 1) : source;
	return addInput(InputType::OMT, name, settings);
}

Input *Engine::addCallInput(const QString &server, const QString &name, const QString &access)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "call_server", server.trimmed().toUtf8().constData());
	obs_data_set_string(settings, "call_access", access.trimmed().toUtf8().constData());
	obs_data_set_string(settings, "call_room", VideoCall::newRoomId().toUtf8().constData());
	obs_data_set_string(settings, "call_key", VideoCall::newKey().toUtf8().constData());
	return addInput(InputType::Call, name.isEmpty() ? QStringLiteral("Video Call") : name, settings);
}

bool Engine::desktopPortal()
{
#if defined(_WIN32) || defined(__APPLE__)
	return false;
#else
	// Asked once libobs has its plugins (the PipeWire one registers only when the portal answers).
	static const bool portal = qEnvironmentVariable("XDG_SESSION_TYPE") == QLatin1String("wayland") &&
				   obs_source_get_display_name(PortalSourceId) != nullptr;
	return portal;
#endif
}

const char *Engine::desktopSourceId(bool window)
{
#if defined(_WIN32)
	return window ? "window_capture" : "monitor_capture";
#elif defined(__APPLE__)
	(void)window;
	return "screen_capture";
#else
	if (desktopPortal())
		return PortalSourceId; // screen or window, the system asks which
	return window ? "xcomposite_input" : "xshm_input";
#endif
}

QList<QPair<QString, QString>> Engine::desktopTargets(bool window)
{
	QList<QPair<QString, QString>> out;
	if (desktopPortal()) {
		if (!window) // one entry: the screen or window is chosen in the system's window
			out.append({QStringLiteral("portal"), QObject::tr("Screen or window (chosen when added)")});
		return out;
	}
	obs_properties_t *props = sourceTypeProperties(desktopSourceId(window));
#if defined(_WIN32) || defined(__APPLE__)
	const char *key = window ? "window" : "monitor_id";
#else
	const char *key = window ? "capture_window" : "screen";
#endif
	obs_property_t *list = props ? obs_properties_get(props, key) : nullptr;
	const bool isInt = list && obs_property_list_format(list) == OBS_COMBO_FORMAT_INT;
	for (size_t i = 0; list && i < obs_property_list_item_count(list); i++) {
		const QString id = isInt ? QString::number(obs_property_list_item_int(list, i))
					 : QString::fromUtf8(obs_property_list_item_string(list, i));
		const QString name = QString::fromUtf8(obs_property_list_item_name(list, i));
		if (!id.isEmpty() && !name.isEmpty())
			out.append({id, name});
	}
	obs_properties_destroy(props);
	return out;
}

Input *Engine::addDesktopInput(bool window, const QString &id, const QString &name, bool cursor, bool sound)
{
	OBSDataAutoRelease settings = obs_data_create();
#if !defined(_WIN32) && !defined(__APPLE__)
	(void)sound;
	if (desktopPortal()) {
		// PipeWire: the portal asks which screen or window; its answer is kept in the settings
		// ("RestoreToken"), so the project opens again without asking.
		(void)id;
		obs_data_set_bool(settings, "ShowCursor", cursor);
		return addInput(InputType::Screen, name, settings);
	}
	// X11 capture (xcomposite_input / xshm_input): no window sound.
	if (window)
		obs_data_set_string(settings, "capture_window", id.toUtf8().constData());
	else
		obs_data_set_int(settings, "screen", id.toInt());
	obs_data_set_bool(settings, "show_cursor", cursor);
#else
	if (window) {
		obs_data_set_string(settings, "window", id.toUtf8().constData());
		obs_data_set_bool(settings, "cursor", cursor);
		obs_data_set_bool(settings, "capture_audio", sound);
	} else {
		obs_data_set_string(settings, "monitor_id", id.toUtf8().constData());
		obs_data_set_bool(settings, "capture_cursor", cursor);
	}
#endif
	return addInput(window ? InputType::Window : InputType::Screen, name, settings);
}

Input *Engine::addRtspInput(const RtspCamera &camera, const QString &name)
{
	// RtspSource: no buffering, the GPU decoder, reconnects by itself.
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, "rtsp_host", camera.host.toUtf8().constData());
	obs_data_set_int(settings, "rtsp_port", camera.port);
	obs_data_set_string(settings, "rtsp_stream", camera.path.toUtf8().constData());
	obs_data_set_string(settings, "rtsp_user", camera.user.toUtf8().constData());
	obs_data_set_string(settings, "rtsp_pass", camera.password.toUtf8().constData());
	obs_data_set_string(settings, "rtsp_protocol", camera.protocol.toUtf8().constData());
	obs_data_set_string(settings, "hw_decode", camera.decoder.toUtf8().constData());
	obs_data_set_bool(settings, "unbuffered", camera.lowLatency);
	obs_data_set_bool(settings, "freeze_on_disconnect", camera.freezeOnDrop);
	if (!camera.sound)
		obs_data_set_bool(settings, "obsmix_no_audio", true); // no mixer channel
	return addInput(InputType::Rtsp, name.isEmpty() ? camera.host : name, settings);
}

bool Engine::streamReceiving(const Input *input)
{
	if (!input || input->type != InputType::Stream)
		return false;
#ifdef OBSMIX_OWN_SRT
	return SrtInput::receiving(input->source);
#else
	return obs_source_media_get_state(input->source) == OBS_MEDIA_STATE_PLAYING;
#endif
}

Input *Engine::addSrtInput(const SrtSettings &srt, const QString &name)
{
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_bool(settings, "is_local_file", false);
	obs_data_set_string(settings, "input", srt.url().toUtf8().constData());
	obs_data_set_bool(settings, "hw_decode", srt.hardwareDecoder);
	obs_data_set_int(settings, "reconnect_delay_sec", 2); // the other side went away: try again soon
	obs_data_set_int(settings, "buffering_mb", 1);        // live: as little buffering as possible
	obs_data_set_bool(settings, "close_when_inactive", false);
	obs_data_set_bool(settings, "restart_on_activate", false);
	obs_data_set_bool(settings, "clear_on_media_end", false);
	// Kept with the source (saved in the project): what Input Settings shows.
	OBSDataAutoRelease json = obs_data_create_from_json(
		QJsonDocument(srt.toJson()).toJson(QJsonDocument::Compact).constData());
	obs_data_set_obj(settings, "obsmix_srt", json);
	return addInput(InputType::Stream, name.isEmpty() ? QStringLiteral("SRT %1").arg(srt.describe()) : name, settings);
}

// ---------------------------------------------------------------------------
// The 4 outputs (NDI / SRT) and the MultiView

namespace {

const char *sourceName(OutputSettings::Source s)
{
	switch (s) {
	case OutputSettings::Source::Preview:
		return "preview";
	case OutputSettings::Source::MultiView:
		return "multiview";
	case OutputSettings::Source::Input:
		return "input";
	case OutputSettings::Source::Program:
		break;
	}
	return "program";
}

OutputSettings::Source sourceFrom(const QString &name)
{
	for (auto s : {OutputSettings::Source::Preview, OutputSettings::Source::MultiView, OutputSettings::Source::Input})
		if (name == QLatin1String(sourceName(s)))
			return s;
	return OutputSettings::Source::Program;
}

const char *layoutNames[] = {"inputs8", "inputs18", "previewProgram", "programOnly"};

} // namespace

QJsonObject OutputSettings::toJson() const
{
	return QJsonObject{{"source", sourceName(source)},
			   {"input", inputNumber},
			   {"overlays", int(overlays)},
			   {"ndi", ndi},
			   {"omt", omt},
			   {"srt", srt},
			   {"rtsp", rtsp},
			   {"rtspVideoKbps", rtspVideoKbps},
			   {"rtspAudioKbps", rtspAudioKbps},
			   {"srtSettings", srtSettings.toJson()}};
}

OutputSettings OutputSettings::fromJson(const QJsonObject &o)
{
	OutputSettings s;
	s.source = sourceFrom(o["source"].toString());
	s.inputNumber = std::max(1, o["input"].toInt(1));
	s.overlays = uint8_t(o["overlays"].toInt(CleanFeed::AllOverlays));
	s.ndi = o["ndi"].toBool();
	s.omt = o["omt"].toBool();
	s.srt = o["srt"].toBool();
	s.rtsp = o["rtsp"].toBool();
	s.rtspVideoKbps = std::clamp(o["rtspVideoKbps"].toInt(8000), 500, 50000);
	s.rtspAudioKbps = std::clamp(o["rtspAudioKbps"].toInt(384), 64, 384);
	if (o["srtSettings"].isObject())
		s.srtSettings = SrtSettings::fromJson(o["srtSettings"].toObject());
	return s;
}

QJsonObject MultiviewSettings::toJson() const
{
	QJsonArray list;
	for (int n : tiles)
		list.append(n);
	return QJsonObject{{"layout", layoutNames[int(layout)]}, {"tiles", list}};
}

MultiviewSettings MultiviewSettings::fromJson(const QJsonObject &o)
{
	MultiviewSettings m;
	for (int i = 0; i < 4; i++)
		if (o["layout"].toString() == QLatin1String(layoutNames[i]))
			m.layout = Layout(i);
	for (const QJsonValue &v : o["tiles"].toArray())
		m.tiles.append(std::max(0, v.toInt()));
	return m;
}

void OutputRuntime::stop()
{
	links.clear();
	ndi.reset();
	omt.reset();
	srt.reset(); // waits for its thread: our SRT output stops at once
	rtsp.reset();
	if (view) {
		obs_view_remove(view);
		obs_view_destroy(view);
	}
	view = nullptr;
	video = nullptr;
	viewSource = nullptr;
	running = false;
}

void Engine::loadNetOutputs()
{
	QSettings s;
	s.beginGroup("netOutputs");
	const QJsonArray outs = QJsonDocument::fromJson(s.value("outputs").toByteArray()).array();
	if (!outs.isEmpty()) {
		for (int i = 0; i < NetOutputSettings::Count && i < outs.size(); i++)
			netConfig.outputs[size_t(i)] = OutputSettings::fromJson(outs[i].toObject());
	} else {
		// Saved before there were 4 outputs: that was Output 1.
		netConfig.outputs[0].ndi = s.value("ndi", false).toBool();
		netConfig.outputs[0].srt = s.value("srt", false).toBool();
		const QJsonObject srt = QJsonDocument::fromJson(s.value("srtSettings").toByteArray()).object();
		if (!srt.isEmpty())
			netConfig.outputs[0].srtSettings = SrtSettings::fromJson(srt);
	}
	netConfig.outputs[0].source = OutputSettings::Source::Program;
	netConfig.outputs[0].overlays = CleanFeed::AllOverlays;
	for (int d = 0; d < NetOutputSettings::FullscreenCount; d++) {
		const QString suffix = d ? QString::number(d + 1) : QString();
		if (s.contains("fullscreen" + suffix))
			netConfig.fullscreen[size_t(d)] = sourceFrom(s.value("fullscreen" + suffix).toString());
		netConfig.fullscreenInput[size_t(d)] = std::max(1, s.value("fullscreenInput" + suffix, 1).toInt());
		netConfig.fullscreenOverlays[size_t(d)] = uint8_t(s.value("fullscreenOverlays" + suffix, int(CleanFeed::AllOverlays)).toInt());
	}
	netConfig.multiview =
		MultiviewSettings::fromJson(QJsonDocument::fromJson(s.value("multiview").toByteArray()).object());
	netConfig.rtspPort = std::clamp(s.value("rtspPort", 8554).toInt(), 1, 65535);
	s.endGroup();
	if (!multiview)
		multiview = obs_source_create_private(Multiview::SourceId, "MultiView", nullptr);
	for (OBSSourceAutoRelease &feed : cleanFeeds)
		if (!feed)
			feed = CleanFeed::create();
	applyNetOutputs();
}

void Engine::setNetOutputSettings(const NetOutputSettings &settings)
{
	netConfig = settings;
	netConfig.outputs[0].source = OutputSettings::Source::Program;
	netConfig.outputs[0].overlays = CleanFeed::AllOverlays;
	QJsonArray outs;
	for (const OutputSettings &o : netConfig.outputs)
		outs.append(o.toJson());
	QSettings s;
	s.beginGroup("netOutputs");
	s.remove("ndi"); // the old single-output keys
	s.remove("srt");
	s.remove("srtSettings");
	s.setValue("outputs", QJsonDocument(outs).toJson(QJsonDocument::Compact));
	for (int d = 0; d < NetOutputSettings::FullscreenCount; d++) {
		const QString suffix = d ? QString::number(d + 1) : QString();
		s.setValue("fullscreen" + suffix, QLatin1String(sourceName(netConfig.fullscreen[size_t(d)])));
		s.setValue("fullscreenInput" + suffix, netConfig.fullscreenInput[size_t(d)]);
		s.setValue("fullscreenOverlays" + suffix, int(netConfig.fullscreenOverlays[size_t(d)]));
	}
	s.setValue("multiview", QJsonDocument(netConfig.multiview.toJson()).toJson(QJsonDocument::Compact));
	s.setValue("rtspPort", netConfig.rtspPort);
	s.endGroup();
	applyNetOutputs();
	emit stateChanged();
}

void Engine::applyNetOutputs()
{
	if (!started)
		return;
	if (!net)
		net = std::make_unique<NetOutputs>();
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	// The RTSP server: up while an output is served over RTSP; another port makes a new one.
	bool anyRtsp = false;
	for (const OutputSettings &o : netConfig.outputs)
		anyRtsp = anyRtsp || o.rtsp;
	if (net->rtspServer && (!anyRtsp || net->rtspServer->port() != quint16(netConfig.rtspPort))) {
		for (OutputRuntime &rt : net->outputs)
			rt.rtsp.reset();
		net->rtspServer.reset();
		RtspServer::setCurrent(nullptr);
	}
	if (anyRtsp && !net->rtspServer) {
		net->rtspServer = std::make_shared<RtspServer>(quint16(netConfig.rtspPort));
		RtspServer::setCurrent(net->rtspServer);
	}
	for (int i = 0; i < NetOutputSettings::Count; i++) {
		OutputRuntime &rt = net->outputs[size_t(i)];
		OutputSettings want = netConfig.outputs[size_t(i)];
		const bool streamed = i > 0 && streamUsesOutput(i + 1); // a stream channel sends it
		const bool recorded = recordUsedOutput == i + 1 || clipUsedOutput == i + 1; // a recording is of it
		// Between the main video (the Program with all overlays) and anything else the output needs another
		// video, which would end a recording of it: that change waits until the recording stops
		// (releaseRecording comes back here).
		if (recorded && rt.running && (recording() || clipRecording()) && rt.applied.mainVideo() != want.mainVideo()) {
			blog(LOG_WARNING, "[obsMix] output %d is being recorded: it changes when the recording stops", i + 1);
			want.source = rt.applied.source;
			want.inputNumber = rt.applied.inputNumber;
			want.overlays = rt.applied.overlays;
		}
		if (!want.ndi && !want.omt && !want.srt && !want.rtsp && !rt.callUsers && !linkUsers(i) && !streamed && !recorded) {
			dropCallEncoders(i);
			rt.stop(); // nothing sent: no view rendered either
			continue;
		}
		bool rebuilt = false;
		// (Everything else shares the same view: syncOutputSources changes what it shows.)
		if (!rt.running || rt.applied.mainVideo() != want.mainVideo()) {
			dropCallEncoders(i); // the Video Call return encoders hold its video
			if (i > 0)
				releaseStreamsOn(i + 1); // so do the streams sending it (Output 1 is the main video: nothing goes)
			rt.stop();
			if (want.mainVideo()) {
				rt.video = obs_get_video();
			} else {
				rt.view = obs_view_create();
				rt.video = rt.view ? obs_view_add2(rt.view, &ovi) : nullptr;
				if (!rt.video) {
					rt.stop();
					blog(LOG_WARNING, "[obsMix] output %d: could not create its view", i + 1);
					continue;
				}
			}
			rt.running = true;
			rebuilt = true;
		}
		if (want.ndi && !rt.ndi) {
			rt.ndi = std::make_unique<NetSender>(NetSender::Protocol::Ndi, QStringLiteral("obsMix - Output %1").arg(i + 1),
							     rt.video);
			if (!rt.ndi->ok()) {
				rt.ndi.reset();
				blog(LOG_WARNING, "[obsMix NDI] output %d not started: %s", i + 1,
				     Ndi::available() ? "NDI refused the sender (its name may be in use by another obsMix running)"
						      : "the NDI runtime is missing");
			}
		} else if (!want.ndi) {
			rt.ndi.reset();
		}
		if (want.omt && !rt.omt) {
			rt.omt = std::make_unique<NetSender>(NetSender::Protocol::Omt, QStringLiteral("obsMix - Output %1").arg(i + 1),
							     rt.video);
			if (!rt.omt->ok()) {
				rt.omt.reset();
				blog(LOG_WARNING, "[obsMix OMT] output %d not started (libomt missing?)", i + 1);
			}
		} else if (!want.omt) {
			rt.omt.reset();
		}
		if (want.srt) {
			const bool changed = !rt.srt || rebuilt || !rt.applied.srt ||
					     rt.applied.srtSettings.toJson() != want.srtSettings.toJson();
			if (!rt.srt)
				rt.srt = std::make_unique<SrtOutput>(QStringLiteral("Output %1").arg(i + 1));
			if (changed)
				rt.srt->configure(true, want.srtSettings, rt.video);
		} else {
			rt.srt.reset();
		}
		if (want.rtsp && net->rtspServer && net->rtspServer->listening()) {
			if (!rt.rtsp || rebuilt || !rt.applied.rtsp || rt.applied.rtspVideoKbps != want.rtspVideoKbps ||
			    rt.applied.rtspAudioKbps != want.rtspAudioKbps) {
				rt.rtsp.reset();
				rt.rtsp = std::make_unique<RtspOutput>(i + 1, net->rtspServer, rt.video, want.rtspVideoKbps,
								       want.rtspAudioKbps, true);
			}
		} else {
			rt.rtsp.reset();
		}
		syncLinkFeeds(i, rt, rebuilt);
		rt.applied = want;
	}
	syncOutputSources();
}

void Engine::stopNetOutputs()
{
	dropCallEncoders(-1);
	if (net)
		net->stopAll();
}

void Engine::syncOutputSources()
{
	auto inputNumbered = [this](int n) -> Input * {
		return n >= 1 && n <= int(inputList.size()) ? inputList[size_t(n - 1)].get() : nullptr;
	};
	// The views follow what they show: the Preview changes, an input goes away.
	if (net) {
		for (size_t i = 0; i < net->outputs.size(); i++) {
			OutputRuntime &rt = net->outputs[i];
			if (!rt.view)
				continue;
			obs_source_t *wanted = nullptr;
			switch (rt.applied.source) {
			case OutputSettings::Source::Preview:
				wanted = previewInput ? previewInput->sceneSource() : nullptr;
				break;
			case OutputSettings::Source::MultiView:
				wanted = multiview;
				break;
			case OutputSettings::Source::Input:
				if (Input *in = inputNumbered(rt.applied.inputNumber))
					wanted = in->sceneSource();
				break;
			case OutputSettings::Source::Program:
				CleanFeed::setOverlays(cleanFeeds[i], rt.applied.overlays);
				wanted = cleanFeeds[i];
				break;
			}
			if (wanted != rt.viewSource) {
				obs_view_set_source(rt.view, 0, wanted);
				rt.viewSource = wanted;
			}
		}
	}
	// Vertical streams follow what their output shows too.
	for (StreamRuntime &rt : streams)
		if (rt.portrait)
			PortraitSource::setContent(rt.portrait, outputContent(rt.portraitOutput));
	if (!multiview)
		return;
	// The MultiView: Preview / Program and the inputs of its tiles, with their tally.
	auto weak = [](obs_source_t *s) {
		OBSWeakSourceAutoRelease w = s ? obs_source_get_weak_source(s) : nullptr;
		return OBSWeakSource(w.Get());
	};
	auto name = [this](const Input *in) { return QStringLiteral("%1  %2").arg(numberText(in)).arg(inputLabel(in)); };
	Multiview::Frame frame;
	frame.layout = Multiview::Layout(int(netConfig.multiview.layout));
	frame.preview = weak(previewInput ? previewInput->sceneSource() : nullptr);
	frame.previewLabel = previewInput ? name(previewInput) : tr("Preview");
	frame.programLabel = programInput ? name(programInput) : tr("Output");
	const int count = Multiview::tileCount(frame.layout);
	for (int t = 0; t < count; t++) {
		Multiview::Tile tile;
		if (Input *in = inputNumbered(netConfig.multiview.inputFor(t))) {
			tile.source = weak(in->sceneSource());
			tile.label = name(in);
			tile.tally = isOnAir(in) ? 2 : previewInput == in ? 1 : 0;
		}
		frame.tiles.push_back(tile);
	}
	Multiview::setFrame(multiview, frame);
}

obs_source_t *Engine::fullscreenSource(int display) const
{
	const size_t d = size_t(std::clamp(display, 0, NetOutputSettings::FullscreenCount - 1));
	switch (netConfig.fullscreen[d]) {
	case OutputSettings::Source::MultiView:
		return multiview;
	case OutputSettings::Source::Preview:
		return previewInput ? previewInput->sceneSource() : nullptr;
	case OutputSettings::Source::Input: {
		const int n = netConfig.fullscreenInput[d];
		return n >= 1 && n <= int(inputList.size()) ? inputList[size_t(n - 1)]->sceneSource() : nullptr;
	}
	case OutputSettings::Source::Program:
		if (netConfig.fullscreenOverlays[d] != CleanFeed::AllOverlays) {
			obs_source_t *feed = cleanFeeds[size_t(NetOutputSettings::Count) + d];
			CleanFeed::setOverlays(feed, netConfig.fullscreenOverlays[d]);
			return feed;
		}
		break;
	}
	return nullptr; // the Program
}

void Engine::setFullscreenSource(int display, OutputSettings::Source source, int inputNumber)
{
	const size_t d = size_t(std::clamp(display, 0, NetOutputSettings::FullscreenCount - 1));
	netConfig.fullscreen[d] = source;
	netConfig.fullscreenInput[d] = std::max(1, inputNumber);
	const QString suffix = d ? QString::number(d + 1) : QString();
	QSettings s;
	s.beginGroup("netOutputs");
	s.setValue("fullscreen" + suffix, QLatin1String(sourceName(source)));
	s.setValue("fullscreenInput" + suffix, netConfig.fullscreenInput[d]);
	s.endGroup();
	emit stateChanged();
}

Engine::SrtState Engine::srtState() const
{
	SrtState state = SrtState::Off;
	if (net)
		for (const OutputRuntime &rt : net->outputs) {
			if (!rt.srt)
				continue;
			if (rt.srt->state() == SrtState::Connected)
				return SrtState::Connected;
			if (rt.srt->state() == SrtState::Waiting)
				state = SrtState::Waiting;
		}
	return state;
}

QString Engine::srtStatusText() const
{
	QStringList lines;
	if (net)
		for (size_t i = 0; i < net->outputs.size(); i++)
			if (net->outputs[i].srt)
				lines << tr("Output %1 - %2").arg(i + 1).arg(net->outputs[i].srt->statusText());
	return lines.join(QLatin1Char('\n'));
}

QString Engine::rtspStatusText() const
{
	QStringList lines;
	if (!net || !net->rtspServer)
		return QString();
	if (!net->rtspServer->listening())
		return tr("RTSP: port %1 is not free (%2)").arg(net->rtspServer->port()).arg(net->rtspServer->error());
	for (size_t i = 0; i < net->outputs.size(); i++)
		if (const RtspOutput *r = net->outputs[i].rtsp.get())
			lines << tr("Output %1 - RTSP: %2  (%3)")
					 .arg(i + 1)
					 .arg(r->url())
					 .arg(!r->running()       ? tr("starting")
					      : r->receivers() == 1 ? tr("1 receiver")
								    : tr("%1 receivers").arg(r->receivers()));
	return lines.join(QLatin1Char('\n'));
}

int Engine::ndiConnections() const
{
	int n = 0;
	if (net)
		for (const OutputRuntime &rt : net->outputs)
			for (const NetSender *s : {rt.ndi.get(), rt.omt.get()})
				if (s)
					n += s->connections();
	return n;
}
