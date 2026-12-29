#include "FrameWindow.hpp"
#include "Engine.hpp"
#include "CameraModes.hpp"

#include "ChromaKey.hpp"
#include "VideoProxy.hpp"

#include "Gpu.hpp"
#include "MediaProbe.hpp"
#include "ShaderTransitions.hpp"
#include "Ndi.hpp"
#include "Omt.hpp"
#include "RtspSource.hpp"
#include "SrtInput.hpp"
#include "SrtLink.hpp"
#include "VideoCall.hpp"
#include "DataSource.hpp"
#include "StillImage.hpp"
#include "Multiview.hpp"
#include "NetOutputs.hpp"
#include "RtspOutput.hpp"
#include "SrtSender.hpp"
#include "TitleSource.hpp"
#include "CaptionSource.hpp"
#include "RaffleSource.hpp"
#include "OutputInput.hpp"
#include "PortraitSource.hpp"
#include "CleanFeed.hpp"
#include "ListFader.hpp"
#include "Stinger.hpp"
#include "PtzManager.hpp"
#include "PtzView.hpp"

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
#include <QUuid>

#include <algorithm>
#include <cstring>
#include <thread>

namespace {

constexpr uint32_t ProgramChannel = 0;
constexpr uint32_t FirstOverlayChannel = 1;
constexpr uint32_t StingerChannel = 9; // above every layer and overlay (Stinger.hpp)
constexpr uint32_t AudioChannel = 10; // AudioEngine mixer: audio only, draws nothing
constexpr uint32_t FtbChannel = 11;    // covers everything (CleanFeed.cpp knows these too)
constexpr int OverlayDurationMs = 500;
constexpr int FtbDurationMs = 1000;
constexpr int QuickPlayDurationMs = 500;

const char *graphicsModule()
{
#ifdef _WIN32
	return "libobs-d3d11";
#else
	return "libobs-opengl";
#endif
}

const char *cameraSourceId()
{
#if defined(_WIN32)
	return "dshow_input";
#elif defined(__APPLE__)
	return "macos-avcapture";
#else
	return "v4l2_input";
#endif
}

const char *cameraDeviceProperty()
{
#if defined(_WIN32)
	return "video_device_id";
#elif defined(__APPLE__)
	return "device";
#else
	return "device_id";
#endif
}

const char *sourceIdFor(InputType type)
{
	switch (type) {
	case InputType::Camera:
		return cameraSourceId();
	case InputType::Video:
		return "ffmpeg_source";
	case InputType::Image:
		return StillImage::SourceId; // decodes off the video thread (OBS's image_source stalls it)
	case InputType::Colour:
		return "color_source";
	case InputType::NDI:
		return Ndi::SourceId;
	case InputType::Browser:
		return "browser_source";
	case InputType::List:
		return "ffmpeg_source";
	case InputType::Title:
		return TitleSource::SourceId;
	case InputType::Photos:
	case InputType::Slides:
		return "fade_transition"; // EnginePhotos.cpp swaps it for the chosen effect
	case InputType::Stream:
#ifdef OBSMIX_OWN_SRT
		return SrtInput::SourceId; // SRT on our own connection (SrtInput.hpp)
#else
		return "ffmpeg_source"; // an SRT URL (EngineNetwork.cpp)
#endif
	case InputType::OMT:
		return Omt::SourceId;
	case InputType::Call:
		return VideoCall::SourceId;
	case InputType::Ptz:
		return PtzView::SourceId;
	case InputType::Rtsp:
		return Engine::RtspSourceId;
	case InputType::Screen:
		return Engine::desktopSourceId(false);
	case InputType::Window:
		return Engine::desktopSourceId(true);
	case InputType::Raffle:
		return RaffleSource::SourceId;
	case InputType::Output:
		return OutputInput::SourceId;
	case InputType::AudioInput:
		return Engine::audioInputSourceId(AudioInputKind::Device); // see addInput: the kind is in the settings
	}
	return "color_source";
}

OBSSourceAutoRelease makeTransition(const char *id, const char *name)
{
	return obs_source_create_private(id, name, nullptr);
}

} // namespace

Engine::Engine(QObject *parent) : QObject(parent)
{
	connect(this, &Engine::listChanged, this, [this](Input *in) { updateCaption(in); }); // a List edited
	// Mark Out is enforced by watching the position (the media player has no end point).
	markTimer = new QTimer(this);
	connect(markTimer, &QTimer::timeout, this, &Engine::checkMarks);
	markTimer->start(15);
	titleTimeTimer = new QTimer(this);
	connect(titleTimeTimer, &QTimer::timeout, this, &Engine::tickTitleTimes);
	titleTimeTimer->start(250);
	// Videos decoded at the size they are shown (EngineDecodeSize.cpp): on every switch, and twice a second for the
	// rest (layers, positions, outputs changed).
	decodeSizeTimer = new QTimer(this);
	connect(decodeSizeTimer, &QTimer::timeout, this, &Engine::updateDecodeSizes);
	decodeSizeTimer->start(500);
	connect(this, &Engine::stateChanged, this, &Engine::updateDecodeSizes);
	// NDI cameras show tally: red when on air, green when in Preview.
	connect(this, &Engine::stateChanged, this, &Engine::updateTally);
	// Outputs showing Preview / an input, and the MultiView, follow the switcher.
	connect(this, &Engine::stateChanged, this, &Engine::syncOutputSources);
	connect(this, &Engine::inputsChanged, this, &Engine::syncOutputSources);
	sources = new DataSources(this);
	ptzManager = new PtzManager(this);
	connect(sources, &DataSources::sourceChanged, this, &Engine::applyDataSource);
}

void Engine::updateTally()
{
	for (const auto &in : inputList) {
		if (in->type == InputType::NDI)
			Ndi::setTally(in->source, isOnAir(in.get()), previewInput == in.get());
		else if (in->type == InputType::OMT)
			Omt::setTally(in->source, isOnAir(in.get()), previewInput == in.get());
		else if (in->type == InputType::Call)
			VideoCall::setTally(in->source, isOnAir(in.get()), previewInput == in.get());
	}
}

Engine::~Engine()
{
	*engineAlive = false; // background duration probes stop reporting back
	shutdown();
}


namespace {
// Plugin-loading progress, driven by libobs' "Loading module: <file>" log lines.
std::function<void(const QString &)> moduleObserver;
} // namespace

void Engine::observeLog(const char *message)
{
	static const char prefix[] = "Loading module: ";
	// Modules load on the GUI thread; log lines from other threads never drive the splash.
	if (QThread::currentThread() != QCoreApplication::instance()->thread())
		return;
	if (moduleObserver && strncmp(message, prefix, sizeof(prefix) - 1) == 0)
		moduleObserver(QString::fromUtf8(message + sizeof(prefix) - 1));
}

bool Engine::start(QString *error, const Progress &progress)
{
	auto report = [&progress](int percent, const QString &status) {
		if (progress)
			progress(percent, status);
	};

	report(2, tr("Starting libobs..."));
	QString pluginConfig = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/plugin_config";
	QDir().mkpath(pluginConfig);

	if (!obs_startup("pt-BR", pluginConfig.toUtf8().constData(), nullptr)) {
		*error = tr("Could not start libobs.");
		return false;
	}
	started = true;
	openedAt.start();

	{
		// Output Size / Master Frame Rate chosen in Settings > Display (EngineOutputs.cpp).
		QSettings s;
		s.beginGroup("video");
		const uint32_t w = s.value("width", width).toUInt(), h = s.value("height", height).toUInt();
		const uint32_t num = s.value("fpsNum", fpsNum).toUInt(), den = s.value("fpsDen", fpsDen).toUInt();
		if (w >= 64 && h >= 64 && w <= 7680 && h <= 7680 && num && den) {
			width = w & ~1u;
			height = h & ~1u;
			fpsNum = num;
			fpsDen = den;
		}
	}

	obs_video_info ovi = {};
	ovi.graphics_module = graphicsModule();
	ovi.fps_num = fpsNum;
	ovi.fps_den = fpsDen;
	ovi.base_width = width;
	ovi.base_height = height;
	ovi.output_width = width;
	ovi.output_height = height;
	ovi.output_format = VIDEO_FORMAT_NV12;
	// Always render on the most powerful GPU (the dedicated one on hybrid notebooks).
	GpuChoice choice = pickBestGpu();
	ovi.adapter = choice.adapter;
	gpu = choice.name;
	if (!gpu.isEmpty())
		blog(LOG_INFO, "[obsMix] GPU: adapter %u '%s' (%llu MB dedicated)", choice.adapter,
		     choice.name.toUtf8().constData(), (unsigned long long)(choice.dedicatedMemory / (1024 * 1024)));
	ovi.gpu_conversion = true;
	ovi.colorspace = VIDEO_CS_709;
	ovi.range = VIDEO_RANGE_PARTIAL;
	ovi.scale_type = OBS_SCALE_BICUBIC;

	report(6, tr("Starting video on %1...").arg(gpu.isEmpty() ? tr("GPU") : gpu));
	int videoResult = obs_reset_video(&ovi);
	// How bright white is (nits) when an HDR video (phones record in it) is brought to the output's SDR; libobs
	// has none of its own and divided by zero: the video was black.
	if (videoResult == OBS_VIDEO_SUCCESS)
		obs_set_video_levels(300.0f, 1000.0f);
	if (videoResult != OBS_VIDEO_SUCCESS) {
		*error = tr("Could not start video (code %1).").arg(videoResult);
		return false;
	}
	if (gpu.isEmpty()) {
		// Linux / macOS: the system chose the card; ask the driver which one.
		gpu = renderingGpuName();
		blog(LOG_INFO, "[obsMix] GPU: '%s'", gpu.toUtf8().constData());
	}

	report(12, tr("Starting audio..."));
	obs_audio_info oai = {};
	oai.samples_per_sec = 48000;
	oai.speakers = SPEAKERS_STEREO;
	if (!obs_reset_audio(&oai)) {
		*error = tr("Could not start audio.");
		return false;
	}

	// These modules expect the OBS Studio frontend and do nothing useful here.
	for (const char *module :
	     {"frontend-tools", "obs-websocket", "decklink-output-ui", "aja-output-ui", "decklink-captions"})
		obs_add_disabled_module(module);

	// Plugins take most of the startup time: 15% → 85%, one step per plugin.
	int moduleTotal = 0;
	obs_find_modules2([](void *param, const obs_module_info2 *) { ++*static_cast<int *>(param); }, &moduleTotal);
	int moduleCount = 0;
	moduleObserver = [&](const QString &file) {
		moduleCount++;
		const int span = std::max(1, moduleTotal);
		report(15 + std::min(70, 70 * moduleCount / span), tr("Loading plugins: %1").arg(file));
	};
	report(15, tr("Loading plugins..."));
	obs_load_all_modules();
	moduleObserver = nullptr;
	obs_log_loaded_modules();
	report(86, tr("Finishing plugins..."));
	obs_post_load_modules();

	report(90, tr("Preparing the audio mixer..."));
	AudioEngine::registerSourceTypes();
	VideoProxy::registerType();
	StillImage::registerSource();
	TitleSource::registerSource();
	RaffleSource::registerSource();
	CaptionSource::registerSource();
	Ndi::registerSource();
	Omt::registerSource();
	Rtsp::registerSource();
#ifdef OBSMIX_OWN_SRT
	SrtInput::registerSource();
#endif
	VideoCall::registerSource();
	SrtSender::registerOutput();
	RtspOutput::registerOutput();
	NetSender::registerType();
	FrameWindow::registerType();
	Multiview::registerSource();
	PortraitSource::registerSource();
	CleanFeed::registerSource();
	OutputInput::registerSource();
	PtzView::registerSource();
	ChromaKey::registerFilter();
	audioEngine = std::make_unique<AudioEngine>();
	if (!audioEngine->start(AudioChannel)) {
		*error = tr("Could not start the audio mixer.");
		return false;
	}

	report(95, tr("Preparing transitions and outputs..."));
	ShaderTransitions::registerSources();
	Stinger::registerSources();
	ListFader::registerSource();
	const char *defaultSlots[TransitionSlotCount] = {"Fade", "Wipe", "Slide", "Swipe"};
	for (int i = 0; i < TransitionSlotCount; i++)
		setSlotType(i, defaultSlots[i]);

	cutTransition = makeTransition("cut_transition", "Cut");
	quickPlayTransition = makeTransition("fade_transition", "Quick Play");
	activeTransition = cutTransition;
	obs_set_output_source(ProgramChannel, cutTransition);

	for (int i = 0; i < OverlayCount; i++) {
		QByteArray name = QStringLiteral("Overlay %1").arg(i + 1).toUtf8();
		overlayTransitions[i] = makeTransition("fade_transition", name.constData());
		obs_set_output_source(FirstOverlayChannel + i, overlayTransitions[i]);
	}

	OBSDataAutoRelease black = obs_data_create();
	obs_data_set_int(black, "color", 0xFF000000);
	obs_data_set_int(black, "width", width);
	obs_data_set_int(black, "height", height);
	blackSource = obs_source_create_private("color_source", "FTB Black", black);
	ftbTransition = makeTransition("fade_transition", "FTB");
	obs_set_output_source(FtbChannel, ftbTransition);
	OBSSourceAutoRelease stingerTop = Stinger::createTop();
	obs_set_output_source(StingerChannel, stingerTop);

	cpuInfo = os_cpu_usage_info_start();

	QSettings s;
	s.beginGroup("recording");
	recordConfig.folder = s.value("folder").toString();
	recordConfig.format = s.value("format", recordConfig.format).toString();
	recordConfig.videoKbps = s.value("videoKbps", recordConfig.videoKbps).toInt();
	recordConfig.audioKbps = s.value("audioKbps", recordConfig.audioKbps).toInt();
	recordConfig.output = std::clamp(s.value("output", 1).toInt(), 1, NetOutputSettings::Count);
	s.endGroup();
	loadStreamSettings();
	loadExternalSettings();
	startDeviceWatch();
	// NDI sources take a moment to appear on the network: look for them from the start.
	Ndi::setExtraIps(QSettings().value("ndi/extraIps").toString());
	Ndi::startDiscovery();
	Omt::startDiscovery();
	loadNetOutputs(); // NDI / SRT outputs switched on last time start again
	syncCallReturns(); // starts its timer
	return true;
}

void Engine::shutdown()
{
	if (!started)
		return;
	waitForSnapshots();
	waitForDeviceCheck();

	// Streams first (an output's view may feed them), then Video Call returns, then NDI / SRT:
	// they hold libobs callbacks and outputs of their own.
	for (StreamRuntime &rt : streams) {
		dropStreamRuntime(rt);
		rt.usedOutput = 0;
	}
	dropRecordRuntime(); // before the views of the outputs: its encoder may be bound to one
	dropClipRuntime();
	dropCleanClipRuntime();
	stopCallReturns();
	net.reset();
	// PTZ cameras hold references to their inputs' sources: gone before them.
	delete ptzManager;
	ptzManager = nullptr;
	multiview = nullptr;
	for (OBSSourceAutoRelease &feed : cleanFeeds)
		feed = nullptr;
	for (OBSOutputAutoRelease *o : {&virtualCamOutput, &deckLinkOutput}) {
		if (*o && obs_output_active(*o))
			obs_output_force_stop(*o);
		*o = nullptr;
	}

	for (uint32_t channel = 0; channel <= FtbChannel; channel++)
		obs_set_output_source(channel, nullptr);
	if (audioEngine)
		audioEngine->stop();

	previewInput = nullptr;
	programInput = nullptr;
	tbarTarget = nullptr;
	overlayInputs.fill(nullptr);
	overlayLast.fill(nullptr);
	// Devices first (cameras, capture cards, microphones, screen capture): they are given back to
	// the system before anything else is torn down, each one in the log, so a driver that hangs
	// shows by name (ShutdownWatchdog ends the process if one never returns).
	auto holdsDevice = [](InputType type) {
		return type == InputType::Camera || type == InputType::AudioInput || type == InputType::Screen ||
		       type == InputType::Window;
	};
	for (auto it = inputList.begin(); it != inputList.end();) {
		Input *input = it->get();
		if (!holdsDevice(input->type)) {
			++it;
			continue;
		}
		// libobs then destroys the source (and gives the device back) as its last user lets go: its
		// "destroyed" / "Terminated" lines follow in the log.
		blog(LOG_INFO, "[obsMix] closing: giving back the device of '%s'", input->name.toUtf8().constData());
		obs_source_dec_showing(input->source);
		it = inputList.erase(it);
	}
	for (auto &input : inputList) {
		delete input->listTimer;
		photosRemoved(input.get());
		input->listWaitIndex = -1;
		releaseListStinger(input.get());
		if (input->listImage)
			obs_source_dec_showing(input->listImage);
		if (input->listImageNext)
			obs_source_dec_showing(input->listImageNext);
		obs_source_dec_showing(input->source);
	}
	inputList.clear();
	for (auto &asset : assetList)
		obs_source_dec_showing(asset->source);
	assetList.clear();
	audioEngine.reset();

	for (auto &slot : transitionSlots)
		slot.transition = nullptr;
	for (auto &tr : overlayTransitions)
		tr = nullptr;
	activeTransition = nullptr;
	cutTransition = nullptr;
	quickPlayTransition = nullptr;
	effectTransitions.clear();
	ftbTransition = nullptr;
	blackSource = nullptr;

	if (cpuInfo) {
		os_cpu_usage_info_destroy(cpuInfo);
		cpuInfo = nullptr;
	}

	StillImage::waitForLoaders(); // an image still decoding would upload into a dead libobs
	TitleSource::waitForWorkers();
	RaffleSource::waitForWorkers();
	CaptionSource::waitForWorkers();
	Multiview::waitForWorkers();
	obs_shutdown();
	Omt::shutdown(); // after every OMT input and output is gone
	Ndi::shutdown(); // likewise for NDI
	started = false;
}

QString Engine::formatLabel() const
{
	double fps = double(fpsNum) / double(fpsDen);
	const QString rate = QString::number(fps, 'f', 2).replace('.', ',');
	// "1080p29,97" for 16:9; other shapes (vertical, square) show the full size.
	if (uint64_t(width) * 9 == uint64_t(height) * 16)
		return QStringLiteral("%1p%2").arg(height).arg(rate);
	return QStringLiteral("%1x%2p%3").arg(width).arg(height).arg(rate);
}

// ---------------------------------------------------------------------------
// Inputs

Input *Engine::addInput(InputType type, const QString &name, obs_data_t *settings)
{
	auto input = std::make_unique<Input>();
	input->id = nextId++;
	input->key = QUuid::createUuid().toString(QUuid::WithoutBraces);
	input->name = name;
	input->type = type;

	QByteArray utf8 = name.toUtf8();
	// Loads a video paused on its first frame and plays it when it goes on air. The
	// player opens it already paused (no frame played, no sound) instead of being paused later.
	if ((type == InputType::Video || type == InputType::List) && settings) {
		obs_data_set_bool(settings, "start_paused", true);
		// Plays only when the operator (or going on air) says so, never because it became active;
		// also for projects whose settings do not say it (older or hand-written ones).
		obs_data_set_bool(settings, "restart_on_activate", false);
		obs_data_set_bool(settings, "close_when_inactive", false);
	}
	// OBS's browser source makes pages transparent and unscrollable by default (overflow: hidden).
	// A page is white and scrolls; overlays ask for a transparent background (Add Input).
	// A capture always opens active (one let go by Change is saved inactive if obsMix stopped meanwhile).
	if (type == InputType::Camera && settings)
		obs_data_set_bool(settings, "active", true);
	if (type == InputType::Colour && settings) {
		// A colour always fills the output, whatever format the project was saved in.
		obs_data_set_int(settings, "width", width);
		obs_data_set_int(settings, "height", height);
	}
	if (type == InputType::Browser && settings && !obs_data_has_user_value(settings, "css"))
		obs_data_set_string(settings, "css", Engine::BrowserWhiteCss);
	const char *sourceId = sourceIdFor(type);
	if (type == InputType::AudioInput && settings)
		sourceId = audioInputSourceId(AudioInputKind(obs_data_get_int(settings, "obsmix_audio_kind")));
	if (!sourceId)
		return nullptr; // e.g. Application Audio where the system has no such capture
	input->source = obs_source_create_private(sourceId, utf8.constData(), settings);
	if (!input->source)
		return nullptr;
	input->audioFile = type == InputType::Video && settings && obs_data_get_bool(settings, "obsmix_audio_file");

	// The scene holds a video-only proxy; the input's audio reaches the outputs only through the mixer.
	input->scene = obs_scene_create_private(utf8.constData());
	OBSSourceAutoRelease proxy = VideoProxy::create(input->source, utf8.constData());
	input->item = obs_scene_add(input->scene, proxy);
	input->proxy = proxy;
	applyPlacement(input.get(), 0); // fitted to the output

	// Inputs stay "showing" so their thumbnails are live.
	obs_source_inc_showing(input->source);
	input->noAudio = settings && obs_data_get_bool(settings, "obsmix_no_audio");
	audioEngine->addInput(input->source, !input->noAudio);

	if (type == InputType::Video) {
		input->looping = obs_data_get_bool(settings, "looping");
		// Its end, for OnCompletion triggers (a List has its own, EngineList.cpp).
		input->listContext = std::make_unique<std::pair<Engine *, int>>(this, input->id);
		input->mediaEnded.Connect(obs_source_get_signal_handler(input->source), "media_ended", onVideoEnded,
					  input->listContext.get());
	}

	Input *raw = input.get();
	inputList.push_back(std::move(input));
	emit inputsChanged();

	if (!previewInput)
		setPreview(raw);
	if (type == InputType::Camera)
		applyCameraControlsSoon(raw); // the operator's exposure, white balance... (EngineDevices.cpp)
	return raw;
}

void Engine::removeInput(Input *input)
{
	if (!input)
		return;

	emit inputAboutToBeRemoved(input);
	clearLayersShowing(input);

	if (tbarTarget == input) {
		tbarRunning = false;
		tbarTarget = nullptr;
	}
	if (programInput == input) {
		obs_transition_set(activeTransition, nullptr);
		programInput = nullptr;
	}
	if (previewInput == input)
		previewInput = nullptr;
	for (int i = 0; i < OverlayCount; i++) {
		if (overlayInputs[i] == input) {
			obs_transition_set(overlayTransitions[i], nullptr);
			overlayInputs[i] = nullptr;
		}
		if (overlayLast[i] == input)
			overlayLast[i] = nullptr;
	}

	// Its asset layers stop playing unless another composition on air shows them.
	std::vector<int> deckAssets;
	for (Layer &l : input->layers) {
		Asset *asset = l.assetId ? findAsset(l.assetId) : nullptr;
		l.assetId = 0;
		assetMaybeIdle(asset);
		if (asset && asset->deck)
			deckAssets.push_back(asset->id);
	}

	delete input->listTimer;
	input->listTimer = nullptr;
	photosRemoved(input);
	input->mediaEnded.Disconnect();
	input->listWaitIndex = -1;
	releaseListStinger(input);
	if (input->listImage)
		obs_source_dec_showing(input->listImage);
	if (input->listImageNext)
		obs_source_dec_showing(input->listImageNext);
	obs_source_dec_showing(input->source);
	audioEngine->removeInput(input->source);
	updateAudioOnAir(OverlayDurationMs);

	for (auto it = inputList.begin(); it != inputList.end(); ++it) {
		if (it->get() == input) {
			inputList.erase(it);
			break;
		}
	}
	// A wipe's videos close with the last input that shows them.
	for (int id : deckAssets)
		if (Asset *asset = findAsset(id); asset && assetUsers(asset).isEmpty())
			removeAsset(asset);

	emit inputsChanged();
	emit stateChanged();
}

int Engine::numberOf(const Input *input) const
{
	for (size_t i = 0; i < inputList.size(); i++)
		if (inputList[i].get() == input)
			return int(i) + 1;
	return 0;
}

QString Engine::numberText(const Input *input) const
{
	int shown = 0, hidden = 0;
	for (const auto &in : inputList) {
		(in->hidden ? hidden : shown)++;
		if (in.get() == input)
			return in->hidden ? QStringLiteral("H%1").arg(hidden) : QString::number(shown);
	}
	return QString();
}

int Engine::shownNumberOf(const Input *input) const
{
	int shown = 0;
	for (const auto &in : inputList) {
		if (!in->hidden)
			shown++;
		if (in.get() == input)
			return in->hidden ? 0 : shown;
	}
	return 0;
}

Input *Engine::inputByNumberText(const QString &text) const
{
	const QString t = text.trimmed();
	const bool hiddenOne = t.startsWith(QLatin1Char('H'), Qt::CaseInsensitive);
	bool ok = false;
	const int wanted = (hiddenOne ? t.mid(1) : t).toInt(&ok);
	if (!ok || wanted < 1)
		return nullptr;
	int n = 0;
	for (const auto &in : inputList)
		if (in->hidden == hiddenOne && ++n == wanted)
			return in.get();
	return nullptr;
}

void Engine::setHidden(Input *input, bool hidden)
{
	if (!input || input->hidden == hidden)
		return;
	input->hidden = hidden;
	emit inputsChanged(); // renumbered; autosaved
}

int Engine::hiddenCount() const
{
	return int(std::count_if(inputList.begin(), inputList.end(), [](const auto &in) { return in->hidden; }));
}

Input *Engine::inputUsingCamera(const QString &deviceId) const
{
	const QByteArray wanted = deviceId.toUtf8();
	for (const auto &owned : inputList) {
		if (owned->type != InputType::Camera || owned->released)
			continue;
		OBSDataAutoRelease settings = obs_source_get_settings(owned->source);
		if (wanted == obs_data_get_string(settings, cameraDeviceProperty()))
			return owned.get();
	}
	return nullptr;
}

QString Engine::cameraDeviceOf(const Input *input) const
{
	if (!input || input->type != InputType::Camera)
		return {};
	OBSDataAutoRelease settings = obs_source_get_settings(input->source);
	return QString::fromUtf8(obs_data_get_string(settings, cameraDeviceProperty()));
}

void Engine::releaseDevice(Input *input, bool release)
{
	if (!input || input->type != InputType::Camera || input->released == release)
		return;
	input->released = release;
#ifdef _WIN32
	// DirectShow's own "activate(bool)": queued on the capture's thread, never waits here.
	calldata_t cd = {};
	calldata_set_bool(&cd, "active", !release);
	proc_handler_call(obs_source_get_proc_handler(input->source), "activate", &cd);
	calldata_free(&cd);
#endif
	blog(LOG_INFO, "[obsMix] '%s': device %s", input->name.toUtf8().constData(), release ? "let go (Change)" : "opened again");
	emit stateChanged();
}

obs_properties_t *Engine::sourceTypeProperties(const char *sourceId)
{
#if !defined(_WIN32) && !defined(__APPLE__)
	if (strcmp(sourceId, "v4l2_input") == 0 || strcmp(sourceId, "xshm_input") == 0 ||
	    strcmp(sourceId, "xcomposite_input") == 0) {
		OBSSourceAutoRelease probe = obs_source_create_private(sourceId, "obsMix device list", nullptr);
		return probe ? obs_source_properties(probe) : nullptr;
	}
#endif
	return obs_get_source_properties(sourceId);
}

QStringList Engine::cameraAudioDevices(QStringList *ids) const
{
	QStringList names;
#if defined(_WIN32)
	OBSProperties props = sourceTypeProperties(cameraSourceId());
	obs_property_t *list = props ? obs_properties_get(props, "audio_device_id") : nullptr;
	for (size_t i = 0; list && i < obs_property_list_item_count(list); i++) {
		const char *value = obs_property_list_item_string(list, i);
		if (!value || !*value)
			continue;
		names << QString::fromUtf8(obs_property_list_item_name(list, i));
		ids->append(QString::fromUtf8(value));
	}
#else
	Q_UNUSED(ids);
#endif
	return names;
}

QStringList Engine::cameraDevices(QStringList *ids) const
{
	QStringList names;
	OBSProperties props = sourceTypeProperties(cameraSourceId());
	obs_property_t *list = props ? obs_properties_get(props, cameraDeviceProperty()) : nullptr;
	if (!list)
		return names;

	size_t count = obs_property_list_item_count(list);
	for (size_t i = 0; i < count; i++) {
		const char *value = obs_property_list_item_string(list, i);
		if (!value || !*value)
			continue;
		names << QString::fromUtf8(obs_property_list_item_name(list, i));
		ids->append(QString::fromUtf8(value));
	}
	return names;
}

// The camera plugin fills its resolution / frame rate lists when a device (then a resolution) is
// picked in its properties; ask it the same way OBS's own dialog does.
QStringList Engine::cameraResolutions(const QString &deviceId) const
{
	QStringList out;
#if defined(_WIN32)
	OBSProperties props = sourceTypeProperties(cameraSourceId());
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, cameraDeviceProperty(), deviceId.toUtf8().constData());
	obs_data_set_int(settings, "res_type", 1); // custom
	if (obs_property_t *device = props ? obs_properties_get(props, cameraDeviceProperty()) : nullptr)
		obs_property_modified(device, settings);
	obs_property_t *list = props ? obs_properties_get(props, "resolution") : nullptr;
	for (size_t i = 0; list && i < obs_property_list_item_count(list); i++)
		if (const char *res = obs_property_list_item_string(list, i); res && *res)
			out << QString::fromUtf8(res);
#elif defined(__linux__)
	out = CameraModes::resolutions(deviceId); // asked straight from the device (V4L2)
#else
	Q_UNUSED(deviceId);
#endif
	return out;
}

QList<QPair<QString, qint64>> Engine::cameraFrameRates(const QString &deviceId, const QString &resolution) const
{
	QList<QPair<QString, qint64>> out;
#if defined(_WIN32)
	OBSProperties props = sourceTypeProperties(cameraSourceId());
	OBSDataAutoRelease settings = obs_data_create();
	obs_data_set_string(settings, cameraDeviceProperty(), deviceId.toUtf8().constData());
	obs_data_set_int(settings, "res_type", 1);
	obs_data_set_string(settings, "resolution", resolution.toUtf8().constData());
	if (obs_property_t *device = props ? obs_properties_get(props, cameraDeviceProperty()) : nullptr)
		obs_property_modified(device, settings);
	if (obs_property_t *res = props ? obs_properties_get(props, "resolution") : nullptr)
		obs_property_modified(res, settings);
	obs_property_t *list = props ? obs_properties_get(props, "frame_interval") : nullptr;
	for (size_t i = 0; list && i < obs_property_list_item_count(list); i++) {
		const qint64 interval = obs_property_list_item_int(list, i);
		if (interval > 0 && !obs_property_list_item_disabled(list, i))
			out.append({QString::fromUtf8(obs_property_list_item_name(list, i)), interval});
	}
#elif defined(__linux__)
	out = CameraModes::frameRates(deviceId, resolution);
#else
	Q_UNUSED(deviceId);
	Q_UNUSED(resolution);
#endif
	return out;
}

Input *Engine::findInput(int id) const
{
	for (const auto &in : inputList)
		if (in->id == id)
			return in.get();
	return nullptr;
}

QString Engine::inputLabel(const Input *input) const
{
	if (!input)
		return {};
	if (input->type == InputType::List && input->listIndex >= 0 && input->listIndex < int(input->list.size()) &&
	    input->list[size_t(input->listIndex)].enabled) // all items off: just the name (nothing shown)
		return QStringLiteral("%1 - %2").arg(input->name, input->list[size_t(input->listIndex)].title);
	// A stream not receiving yet says so (connecting, or a listener waiting for the other side).
	if (input->type == InputType::Stream && !streamReceiving(input))
		return QStringLiteral("%1 - %2").arg(input->name, tr("waiting for the stream"));
	// A Video Call whose guest picture stopped (sound still coming): Reset connects again.
	if (input->type == InputType::Call && VideoCall::pictureStopped(input->source))
		return QStringLiteral("%1 - %2").arg(input->name, tr("PICTURE STOPPED: Reset"));
	// PowerPoint: "deck - Slide 3"; Photos: "folder - photo".
	if (input->type == InputType::Slides && input->photos && input->photos->index < input->photos->files.size())
		return QStringLiteral("%1 - %2").arg(input->name, tr("Slide %1").arg(input->photos->index + 1));
	if (input->photos && input->photos->index < input->photos->files.size())
		return QStringLiteral("%1 - %2").arg(input->name, QFileInfo(input->photos->files[input->photos->index]).fileName());
	return input->name;
}

void Engine::setPreview(Input *input)
{
	if (previewInput == input)
		return;
	previewInput = input;
	emit stateChanged();
}

obs_source_t *Engine::outputTransition() const
{
	return activeTransition;
}

void Engine::runTransition(obs_source_t *tr, int durationMs, Input *dest)
{
	if (tr != activeTransition) {
		obs_transition_set(tr, programInput ? programInput->sceneSource() : nullptr);
		obs_set_output_source(ProgramChannel, tr);
		activeTransition = tr;
	}
	obs_transition_start(tr, OBS_TRANSITION_MODE_AUTO, uint32_t(durationMs), dest ? dest->sceneSource() : nullptr);
}

void Engine::finishSwap(Input *newProgram, int durationMs)
{
	Input *old = programInput;
	programInput = newProgram;
	// Swap: what was on air comes back to Preview.
	previewInput = old ? old : newProgram;
	goingOnAir(newProgram);
	updateAudioOnAir(durationMs);

	if (old != newProgram) {
		if (newProgram)
			emit inputEvent(newProgram, QStringLiteral("OnTransitionIn"));
		if (old)
			emit inputEvent(old, QStringLiteral("OnTransitionOut"));
	}
	if (old && old != newProgram) {
		QTimer::singleShot(durationMs + 100, this, [this, id = old->id] {
			for (auto &in : inputList)
				if (in->id == id) {
					autoPauseIfIdle(in.get());
					layersMaybeIdle(in.get());
				}
		});
	}
	emit stateChanged();
}

void Engine::cut()
{
	if (!previewInput || tbarRunning)
		return;
	Input *dest = previewInput;
	runTransition(cutTransition, 0, dest);
	finishSwap(dest, 0);
}

void Engine::transition(int slotIndex)
{
	if (!previewInput || tbarRunning || slotIndex < 0 || slotIndex >= TransitionSlotCount)
		return;
	Input *dest = previewInput;
	refreshStingerData();
	const int ms = slotRunMs(slotIndex);
	runTransition(transitionSlots[slotIndex].transition, ms, dest);
	finishSwap(dest, ms);
}

void Engine::quickPlay(Input *input)
{
	if (!input || tbarRunning)
		return;
	previewInput = input;
	runTransition(quickPlayTransition, QuickPlayDurationMs, input);
	finishSwap(input, QuickPlayDurationMs);
}

void Engine::cutDirect(Input *input)
{
	if (!input || tbarRunning)
		return;
	Input *keepPreview = previewInput;
	runTransition(cutTransition, 0, input);
	finishSwap(input, 0);
	if (keepPreview && keepPreview != input) {
		previewInput = keepPreview;
		emit stateChanged();
	}
}

void Engine::setTBar(float t)
{
	if (!tbarRunning) {
		if (t <= 0.0f || !previewInput)
			return;
		obs_source_t *tr = transitionSlots[0].transition;
		if (tr != activeTransition) {
			obs_transition_set(tr, programInput ? programInput->sceneSource() : nullptr);
			obs_set_output_source(ProgramChannel, tr);
			activeTransition = tr;
		}
		tbarTarget = previewInput;
		obs_transition_start(tr, OBS_TRANSITION_MODE_MANUAL, uint32_t(slotRunMs(0)),
				     tbarTarget->sceneSource());
		tbarRunning = true;
		autoPlay(tbarTarget);
	}

	obs_transition_set_manual_time(activeTransition, t);

	if (t >= 1.0f) {
		tbarRunning = false;
		Input *dest = tbarTarget;
		tbarTarget = nullptr;
		finishSwap(dest, 0);
	} else if (t <= 0.0f) {
		tbarRunning = false;
		tbarTarget = nullptr;
		emit stateChanged();
	}
}

void Engine::toggleOverlay(int index, Input *input)
{
	if (index < 0 || index >= OverlayCount || !input)
		return;
	if (overlayInputs[index] == input) {
		overlayOut(index);
		return;
	}
	++overlayToggles[index];
	obs_transition_start(overlayTransitions[index], OBS_TRANSITION_MODE_AUTO, OverlayDurationMs, input->sceneSource());
	overlayInputs[index] = input;
	overlayLast[index] = input;
	goingOnAir(input);
	emit inputEvent(input, QStringLiteral("OnOverlay%1In").arg(index + 1));
	updateAudioOnAir(OverlayDurationMs);
	emit stateChanged();
}

void Engine::overlayOut(int index, bool instant)
{
	if (index < 0 || index >= OverlayCount || !overlayInputs[index])
		return;
	Input *input = overlayInputs[index];
	obs_source_t *tr = overlayTransitions[index];
	const int toggle = ++overlayToggles[index]; // also cancels a TransitionOut still on its way
	int outMs = 0;
	if (instant) {
		obs_transition_set(tr, nullptr);
	} else {
		// A title plays its TransitionOut first; the overlay goes when it has ended.
		outMs = TitleSource::playOut(input->source);
		if (outMs > 0)
			QTimer::singleShot(outMs, this, [this, index, toggle] {
				if (overlayToggles[index] == toggle)
					obs_transition_start(overlayTransitions[index], OBS_TRANSITION_MODE_AUTO,
							     OverlayDurationMs, nullptr);
			});
		else
			obs_transition_start(tr, OBS_TRANSITION_MODE_AUTO, OverlayDurationMs, nullptr);
	}
	overlayInputs[index] = nullptr;
	emit inputEvent(input, QStringLiteral("OnOverlay%1Out").arg(index + 1));
	const int goneMs = instant ? 0 : outMs + OverlayDurationMs;
	QTimer::singleShot(goneMs + 100, this, [this, id = input->id] {
		for (auto &in : inputList)
			if (in->id == id) {
				autoPauseIfIdle(in.get());
				layersMaybeIdle(in.get());
			}
	});
	updateAudioOnAir(goneMs);
	emit stateChanged();
}

void Engine::toggleOverlayLast(int index)
{
	if (index < 0 || index >= OverlayCount)
		return;
	if (overlayInputs[index])
		toggleOverlay(index, overlayInputs[index]);
	else if (overlayLast[index])
		toggleOverlay(index, overlayLast[index]);
}

void Engine::toggleFTB()
{
	ftbOn = !ftbOn;
	obs_transition_start(ftbTransition, OBS_TRANSITION_MODE_AUTO, FtbDurationMs,
			     ftbOn ? blackSource.Get() : nullptr);
	audioEngine->setFadeToBlack(ftbOn, FtbDurationMs);
	emit stateChanged();
}

void Engine::updateAudioOnAir(int rampMs)
{
	std::vector<obs_source_t *> onAir;
	if (programInput)
		onAir.push_back(programInput->source);
	for (Input *o : overlayInputs)
		if (o)
			onAir.push_back(o->source);
	audioEngine->setOnAir(onAir, rampMs);
}

bool Engine::isOnAir(const Input *input) const
{
	if (input == programInput)
		return true;
	for (Input *o : overlayInputs)
		if (o == input)
			return true;
	return isLayerOnAir(input);
}
