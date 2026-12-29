#include "Omt.hpp"
#include "NetClock.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <util/threading.h>

#include <libomt.h>

#include <QCoreApplication>
#include <QDir>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

// ---------------------------------------------------------------------------
// Runtime: libomt's functions, looked up by name.

struct Api {
	decltype(&omt_discovery_getaddresses) discovery = nullptr;
	decltype(&omt_receive_create) receiveCreate = nullptr;
	decltype(&omt_receive_destroy) receiveDestroy = nullptr;
	decltype(&omt_receive) receive = nullptr;
	decltype(&omt_receive_settally) receiveSetTally = nullptr;
	decltype(&omt_send_create) sendCreate = nullptr;
	decltype(&omt_send_destroy) sendDestroy = nullptr;
	decltype(&omt_send) send = nullptr;
	decltype(&omt_send_connections) sendConnections = nullptr;
	decltype(&omt_shutdown) shutdown = nullptr;
};

Api api;
bool loaded = false;
QString loadError;
std::once_flag loadOnce;

void loadRuntime()
{
	const QString dir = QCoreApplication::applicationDirPath();
#ifdef _WIN32
	// libvmx.dll sits next to libomt.dll: let the loader find it there.
	HMODULE lib = LoadLibraryExW(reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(dir + "/libomt.dll").utf16()),
				     nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
	auto find = [lib](const char *name) { return lib ? reinterpret_cast<void *>(GetProcAddress(lib, name)) : nullptr; };
#else
	void *lib = dlopen(QDir(dir).filePath("libomt.so").toUtf8().constData(), RTLD_LOCAL | RTLD_NOW);
	if (!lib)
		lib = dlopen("libomt.so", RTLD_LOCAL | RTLD_NOW);
	auto find = [lib](const char *name) { return lib ? dlsym(lib, name) : nullptr; };
#endif
	if (!lib) {
		loadError = QCoreApplication::translate("Omt", "OMT (libomt) was not found next to obsMix.");
		return;
	}
	bool ok = true;
	auto get = [&](auto &fn, const char *name) {
		fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(find(name));
		ok = ok && fn;
	};
	get(api.discovery, "omt_discovery_getaddresses");
	get(api.receiveCreate, "omt_receive_create");
	get(api.receiveDestroy, "omt_receive_destroy");
	get(api.receive, "omt_receive");
	get(api.receiveSetTally, "omt_receive_settally");
	get(api.sendCreate, "omt_send_create");
	get(api.sendDestroy, "omt_send_destroy");
	get(api.send, "omt_send");
	get(api.sendConnections, "omt_send_connections");
	get(api.shutdown, "omt_shutdown");
	if (!ok) {
		loadError = QCoreApplication::translate("Omt", "libomt is too old or damaged (functions missing).");
		return;
	}
	loaded = true;
	blog(LOG_INFO, "[obsMix OMT] libomt loaded");
}

// ---------------------------------------------------------------------------
// Discovery: on a thread of its own, every second; the list is read without waiting.

std::mutex discoveryMutex;
QStringList discovered;
std::thread discoveryThread;
std::atomic<bool> discoveryStop{false};

void discoveryLoop()
{
	os_set_thread_name("obsmix-omt-discovery");
	while (!discoveryStop) {
		int count = 0;
		char **list = api.discovery(&count);
		QStringList found;
		for (int i = 0; list && i < count; i++)
			if (list[i])
				found << QString::fromUtf8(list[i]);
		found.sort();
		{
			std::lock_guard<std::mutex> lock(discoveryMutex);
			discovered = found;
		}
		for (int i = 0; i < 10 && !discoveryStop; i++)
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
	}
}

// ---------------------------------------------------------------------------
// Receiver (the OMT input)

struct Receiver {
	obs_source_t *source = nullptr;
	std::thread thread;
	std::atomic<bool> stop{false};
	std::mutex mutex;
	std::string name;
	bool changed = false;
	std::atomic<int> tally{0}; // 1 program, 2 preview
	bool senderClock = true;
	int64_t lastVideoTime = 0;
	NetClock clock; // sender time -> this machine, audio and video together (NetClock.hpp)
	std::atomic<quint64> videoFrames{0};
	std::atomic<quint64> audioFrames{0};
};

void outputVideo(Receiver *r, const OMTMediaFrame &f)
{
	obs_source_frame frame = {};
	video_range_type range = VIDEO_RANGE_PARTIAL;
	switch (f.Codec) {
	case OMTCodec_UYVY:
		frame.format = VIDEO_FORMAT_UYVY;
		break;
	case OMTCodec_BGRA:
		frame.format = (f.Flags & OMTVideoFlags_Alpha) ? VIDEO_FORMAT_BGRA : VIDEO_FORMAT_BGRX;
		range = VIDEO_RANGE_FULL;
		break;
	default:
		return; // asked for UYVY or BGRA only
	}
	if (r->senderClock && r->lastVideoTime && f.Timestamp <= r->lastVideoTime) {
		r->senderClock = false;
		obs_source_set_async_unbuffered(r->source, true); // shown as it arrives
		blog(LOG_WARNING, "[obsMix OMT] '%s': sender timestamps do not advance; timing frames by arrival",
		     obs_source_get_name(r->source));
	}
	r->lastVideoTime = f.Timestamp;
	frame.width = uint32_t(f.Width);
	frame.height = uint32_t(f.Height);
	frame.timestamp = r->clock.local(r->senderClock ? int64_t(f.Timestamp) * 100 : int64_t(os_gettime_ns())); // 100 ns units
	if (r->clock.takeNewTimeline())
		obs_source_resync_async_media(r->source); // connected / settled: a new timeline (NetClock.hpp)
	frame.data[0] = static_cast<uint8_t *>(f.Data);
	frame.linesize[0] = uint32_t(f.Stride);
	frame.full_range = range == VIDEO_RANGE_FULL;
	const bool bt709 = f.ColorSpace == OMTColorSpace_BT709 || (f.ColorSpace == OMTColorSpace_Undefined && f.Height >= 720);
	video_format_get_parameters_for_format(bt709 ? VIDEO_CS_709 : VIDEO_CS_601, range, frame.format, frame.color_matrix,
					       frame.color_range_min, frame.color_range_max);
	obs_source_output_video(r->source, &frame);
	r->videoFrames++;
}

void outputAudio(Receiver *r, const OMTMediaFrame &f)
{
	if (f.Codec != OMTCodec_FPA1 || f.Channels <= 0 || f.SamplesPerChannel <= 0)
		return;
	obs_source_audio audio = {};
	const int channels = std::min(f.Channels, 8);
	const auto *base = static_cast<const uint8_t *>(f.Data);
	for (int ch = 0; ch < channels; ch++)
		audio.data[ch] = base + size_t(ch) * size_t(f.SamplesPerChannel) * sizeof(float);
	audio.frames = uint32_t(f.SamplesPerChannel);
	audio.samples_per_sec = uint32_t(f.SampleRate);
	audio.format = AUDIO_FORMAT_FLOAT_PLANAR;
	audio.speakers = channels == 1 ? SPEAKERS_MONO
			 : channels == 2 ? SPEAKERS_STEREO
			 : channels <= 4 ? SPEAKERS_4POINT0
			 : channels <= 6 ? SPEAKERS_5POINT1
					 : SPEAKERS_7POINT1;
	audio.timestamp = r->clock.audio(r->senderClock ? int64_t(f.Timestamp) * 100 : int64_t(os_gettime_ns()), f.SamplesPerChannel,
					 f.SampleRate);
	if (r->clock.takeNewTimeline())
		obs_source_resync_async_media(r->source);
	obs_source_output_audio(r->source, &audio);
	r->audioFrames++;
}

void receiveLoop(Receiver *r)
{
	os_set_thread_name("obsmix-omt-recv");
	omt_receive_t *recv = nullptr;
	int sentTally = -1;
	while (!r->stop) {
		std::string name;
		bool reconnect = false;
		{
			std::lock_guard<std::mutex> lock(r->mutex);
			reconnect = r->changed;
			r->changed = false;
			name = r->name;
		}
		if (reconnect) {
			if (recv)
				api.receiveDestroy(recv);
			recv = nullptr;
			sentTally = -1;
			if (!r->senderClock)
				obs_source_set_async_unbuffered(r->source, false);
			r->senderClock = true;
			r->lastVideoTime = 0;
			r->clock = NetClock(); // a new connection: its own timing
			if (!name.empty()) {
				// UYVY, or BGRA when the sender has alpha.
				recv = api.receiveCreate(name.c_str(), OMTFrameType(OMTFrameType_Video | OMTFrameType_Audio),
							 OMTPreferredVideoFormat_UYVYorBGRA, OMTReceiveFlags_None);
				blog(LOG_INFO, "[obsMix OMT] receiving '%s'", name.c_str());
			}
		}
		if (!recv) {
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			continue;
		}
		const int tally = r->tally;
		if (tally != sentTally) {
			OMTTally t;
			t.program = (tally & 1) != 0;
			t.preview = (tally & 2) != 0;
			api.receiveSetTally(recv, &t);
			sentTally = tally;
		}
		// The frame stays valid until the next call for its type: used right away.
		const OMTMediaFrame *frame = api.receive(recv, OMTFrameType(OMTFrameType_Video | OMTFrameType_Audio), 100);
		if (!frame)
			continue; // nothing yet; libomt reconnects by itself
		if (frame->Type == OMTFrameType_Video)
			outputVideo(r, *frame);
		else if (frame->Type == OMTFrameType_Audio)
			outputAudio(r, *frame);
	}
	if (recv)
		api.receiveDestroy(recv);
}

const char *omtName(void *)
{
	return "obsMix OMT";
}

void omtUpdate(void *data, obs_data_t *settings)
{
	auto *r = static_cast<Receiver *>(data);
	std::lock_guard<std::mutex> lock(r->mutex);
	const std::string name = obs_data_get_string(settings, "omt_name");
	if (name != r->name) {
		r->name = name;
		r->changed = true;
	}
}

void *omtCreate(obs_data_t *settings, obs_source_t *source)
{
	auto *r = new Receiver;
	r->source = source;
	omtUpdate(r, settings);
	obs_source_set_async_unbuffered(source, false); // shown on the sender's clock (smooth)
	if (Omt::available())
		r->thread = std::thread(receiveLoop, r);
	return r;
}

void omtDestroy(void *data)
{
	auto *r = static_cast<Receiver *>(data);
	r->stop = true;
	if (r->thread.joinable())
		r->thread.join(); // at most one receive timeout (100 ms)
	delete r;
}

void omtDefaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, "omt_name", "");
}

Receiver *receiverOf(obs_source_t *source)
{
	if (!source || qstrcmp(obs_source_get_unversioned_id(source), Omt::SourceId) != 0)
		return nullptr;
	return static_cast<Receiver *>(obs_obj_get_data(source));
}

} // namespace

bool Omt::available(QString *error)
{
	if (!Supported) {
		if (error)
			*error = QStringLiteral("OMT is not part of this version.");
		return false;
	}
	std::call_once(loadOnce, loadRuntime);
	if (!loaded && error)
		*error = loadError;
	return loaded;
}

QString Omt::version()
{
	return available() ? QStringLiteral("libomt") : QString();
}

void Omt::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	info.get_name = omtName;
	info.create = omtCreate;
	info.destroy = omtDestroy;
	info.update = omtUpdate;
	info.get_defaults = omtDefaults;
	obs_register_source(&info);
}

void Omt::startDiscovery()
{
	if (!available() || discoveryThread.joinable())
		return;
	discoveryStop = false;
	discoveryThread = std::thread(discoveryLoop);
}

QStringList Omt::sources()
{
	std::lock_guard<std::mutex> lock(discoveryMutex);
	return discovered;
}

void Omt::shutdown()
{
	discoveryStop = true;
	if (discoveryThread.joinable())
		discoveryThread.join();
	if (loaded)
		api.shutdown();
}

void Omt::reconnect(obs_source_t *source)
{
	if (Receiver *r = receiverOf(source)) {
		std::lock_guard<std::mutex> lock(r->mutex);
		r->changed = true; // the receive thread closes and opens the receiver again
	}
}

void Omt::setTally(obs_source_t *source, bool program, bool preview)
{
	if (Receiver *r = receiverOf(source))
		r->tally = (program ? 1 : 0) | (preview ? 2 : 0);
}

quint64 Omt::videoFrames(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r ? r->videoFrames.load() : 0;
}

quint64 Omt::audioFrames(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r ? r->audioFrames.load() : 0;
}

// ---------------------------------------------------------------------------
// Sending (NetSender)

void *Omt::sendCreate(const QString &name)
{
	if (!available())
		return nullptr;
	return api.sendCreate(name.toUtf8().constData(), OMTQuality_Default); // receivers suggest the quality
}

void Omt::sendDestroy(void *sender)
{
	if (sender && loaded)
		api.sendDestroy(static_cast<omt_send_t *>(sender));
}

void Omt::sendVideoNv12(void *sender, const unsigned char *data, int width, int height, int fpsNum, int fpsDen,
			long long timestampNs)
{
	OMTMediaFrame f = {};
	f.Type = OMTFrameType_Video;
	f.Timestamp = timestampNs / 100; // 1 s = 10,000,000
	f.Codec = OMTCodec_NV12;
	f.Width = width;
	f.Height = height;
	f.Stride = width;
	f.Flags = OMTVideoFlags_None;
	f.FrameRateN = fpsNum;
	f.FrameRateD = fpsDen;
	f.AspectRatio = float(width) / float(height);
	f.ColorSpace = OMTColorSpace_BT709;
	f.Data = const_cast<unsigned char *>(data);
	f.DataLength = width * height * 3 / 2;
	api.send(static_cast<omt_send_t *>(sender), &f); // compresses (VMX) here, on the caller's thread
}

void Omt::sendAudioPlanar(void *sender, const float *data, int frames, int channels, int sampleRate, long long timestampNs)
{
	OMTMediaFrame f = {};
	f.Type = OMTFrameType_Audio;
	f.Timestamp = timestampNs / 100;
	f.Codec = OMTCodec_FPA1;
	f.SampleRate = sampleRate;
	f.Channels = channels;
	f.SamplesPerChannel = frames;
	f.Data = const_cast<float *>(data);
	f.DataLength = frames * channels * int(sizeof(float));
	api.send(static_cast<omt_send_t *>(sender), &f);
}

int Omt::sendConnections(void *sender)
{
	if (!sender || !loaded)
		return 0;
	return (api.sendConnections(static_cast<omt_send_t *>(sender)) + 1) / 2; // a receiver opens 2 connections
}
