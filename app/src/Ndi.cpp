#include "Ndi.hpp"
#include "NdiLoad.hpp"
#include "NdiRuntime.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <util/threading.h>

#include <Processing.NDI.Lib.h>

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <map>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace {

// ---------------------------------------------------------------------------
// Runtime

const NDIlib_v6 *ndi = nullptr;
QString loadError;
std::once_flag loadOnce;

void loadRuntime()
{
	ndi = NdiLoad::load(&loadError);
}

// ---------------------------------------------------------------------------
// Discovery

std::mutex findMutex;
NDIlib_find_instance_t finder = nullptr;
std::atomic<bool> finderStarting{false};
std::string extraIpList; // guarded by findMutex

void createFinder()
{
	if (!Ndi::available())
		return;
	std::string ips;
	{
		std::lock_guard<std::mutex> lock(findMutex);
		ips = extraIpList;
	}
	NDIlib_find_create_t create;
	create.show_local_sources = true;
	create.p_groups = nullptr;
	create.p_extra_ips = ips.empty() ? nullptr : ips.c_str();
	NDIlib_find_instance_t f = ndi->find_create_v2(&create);
	NDIlib_find_instance_t old = nullptr;
	{
		std::lock_guard<std::mutex> lock(findMutex);
		old = finder;
		finder = f;
	}
	if (old)
		ndi->find_destroy(old);
}

// ---------------------------------------------------------------------------
// Receive source

struct Receiver {
	obs_source_t *source = nullptr;
	std::thread thread;
	std::atomic<bool> stop{false};

	std::mutex mutex; // settings
	std::string name;
	bool lowBandwidth = false;
	bool changed = true;
	std::string receiverName;

	std::atomic<int> tally{0}; // bit 0 = program, bit 1 = preview
	// PTZ over NDI (Ptz.cpp): commands run here, on the receive thread, with the receiver.
	std::vector<Ndi::ReceiverCommand> commands; // guarded by mutex
	std::atomic<bool> ptz{false};               // the sender offers PTZ control

	// Timing (receive thread only). The receiver feeds NDI's frame-sync, and this thread pulls from it once per
	// Output frame, half a frame before libobs draws: the frame-sync picks the picture for that moment (it
	// drops or repeats a frame, with hysteresis, when the camera's clock and ours differ) and resamples the
	// sound to our clock. Nothing queues up, so the delay never grows (docs/10).
	uint64_t lastVideoStamp = 0; // the frame-sync's last picture (it returns the same one until a new one)
	uint64_t audioBaseNs = 0;    // our clock at the first sample pulled
	uint64_t audioSamples = 0;   // samples pulled since then
	std::atomic<quint64> videoFrames{0};
	std::atomic<quint64> audioFrames{0};
};

video_format videoFormat(NDIlib_FourCC_video_type_e fourCC, video_range_type *range)
{
	*range = VIDEO_RANGE_PARTIAL;
	switch (fourCC) {
	case NDIlib_FourCC_video_type_UYVY:
		return VIDEO_FORMAT_UYVY;
	case NDIlib_FourCC_video_type_NV12:
		return VIDEO_FORMAT_NV12;
	case NDIlib_FourCC_video_type_I420:
		return VIDEO_FORMAT_I420;
	case NDIlib_FourCC_video_type_BGRA:
		*range = VIDEO_RANGE_FULL;
		return VIDEO_FORMAT_BGRA;
	case NDIlib_FourCC_video_type_BGRX:
		*range = VIDEO_RANGE_FULL;
		return VIDEO_FORMAT_BGRX;
	case NDIlib_FourCC_video_type_RGBA:
		*range = VIDEO_RANGE_FULL;
		return VIDEO_FORMAT_RGBA;
	case NDIlib_FourCC_video_type_RGBX:
		*range = VIDEO_RANGE_FULL;
		return VIDEO_FORMAT_BGRX; // channel order differs; not produced with UYVY_BGRA
	default:
		return VIDEO_FORMAT_NONE;
	}
}

void outputVideo(Receiver *r, const NDIlib_video_frame_v2_t &v, uint64_t now)
{
	obs_source_frame frame = {};
	video_range_type range;
	frame.format = videoFormat(v.FourCC, &range);
	if (frame.format == VIDEO_FORMAT_NONE)
		return;
	frame.width = uint32_t(v.xres);
	frame.height = uint32_t(v.yres);
	frame.timestamp = now; // pulled for the next Output frame: shown there (the source is unbuffered)
	frame.data[0] = v.p_data;
	frame.linesize[0] = uint32_t(v.line_stride_in_bytes);
	if (frame.format == VIDEO_FORMAT_NV12) {
		frame.data[1] = v.p_data + size_t(v.line_stride_in_bytes) * size_t(v.yres);
		frame.linesize[1] = uint32_t(v.line_stride_in_bytes);
	} else if (frame.format == VIDEO_FORMAT_I420) {
		const size_t luma = size_t(v.line_stride_in_bytes) * size_t(v.yres);
		frame.data[1] = v.p_data + luma;
		frame.data[2] = frame.data[1] + luma / 4;
		frame.linesize[1] = frame.linesize[2] = uint32_t(v.line_stride_in_bytes / 2);
	}
	frame.full_range = range == VIDEO_RANGE_FULL;
	video_format_get_parameters_for_format(v.yres >= 720 ? VIDEO_CS_709 : VIDEO_CS_601, range, frame.format,
					       frame.color_matrix, frame.color_range_min, frame.color_range_max);
	obs_source_output_video(r->source, &frame);
	r->videoFrames++;
}

// The sound up to the next Output frame, resampled by the frame-sync to our clock and stamped on it, each
// packet where the last one ended: libobs never sees it late (no audio buffering added).
void pullAudio(Receiver *r, NDIlib_framesync_instance_t sync, uint64_t now, uint64_t next)
{
	NDIlib_audio_frame_v3_t format = {};
	ndi->framesync_capture_audio_v2(sync, &format, 0, 0, 0); // what arrives, if anything
	const int channels = std::min(format.no_channels, 8);
	ndi->framesync_free_audio_v2(sync, &format);
	if (format.sample_rate <= 0 || channels <= 0)
		return; // no sound from this sender (yet)
	obs_audio_info oai;
	const int rate = obs_get_audio_info(&oai) ? int(oai.samples_per_sec) : 48000;
	if (!r->audioBaseNs || now > r->audioBaseNs + (r->audioSamples * 1000000000ULL) / uint64_t(rate) + 200000000ULL) {
		r->audioBaseNs = now; // first time, or this thread was held: start again from now
		r->audioSamples = 0;
	}
	const uint64_t want = (next - r->audioBaseNs) * uint64_t(rate) / 1000000000ULL;
	if (want <= r->audioSamples)
		return;
	const int samples = int(std::min<uint64_t>(want - r->audioSamples, uint64_t(rate)));
	NDIlib_audio_frame_v3_t a = {};
	ndi->framesync_capture_audio_v2(sync, &a, rate, channels, samples);
	if (a.p_data && a.no_samples > 0 && a.FourCC == NDIlib_FourCC_audio_type_FLTP) {
		obs_source_audio audio = {};
		const int ch = std::min(a.no_channels, 8);
		for (int c = 0; c < ch; c++)
			audio.data[c] = a.p_data + size_t(c) * size_t(a.channel_stride_in_bytes);
		audio.frames = uint32_t(a.no_samples);
		audio.samples_per_sec = uint32_t(rate);
		audio.format = AUDIO_FORMAT_FLOAT_PLANAR;
		audio.speakers = ch == 1 ? SPEAKERS_MONO
				 : ch == 2 ? SPEAKERS_STEREO
				 : ch <= 4 ? SPEAKERS_4POINT0
				 : ch <= 6 ? SPEAKERS_5POINT1
					   : SPEAKERS_7POINT1;
		audio.timestamp = r->audioBaseNs + (r->audioSamples * 1000000000ULL) / uint64_t(rate);
		obs_source_output_audio(r->source, &audio);
		r->audioFrames++;
	}
	r->audioSamples += uint64_t(samples);
	ndi->framesync_free_audio_v2(sync, &a);
}

// When to pull next: half an Output frame after the frame libobs drew last, so the picture is there well
// before the next one is drawn; never twice for the same Output frame.
uint64_t nextPull(uint64_t lastPull, uint64_t *interval)
{
	obs_video_info ovi;
	*interval = obs_get_video_info(&ovi) && ovi.fps_num ? uint64_t(ovi.fps_den) * 1000000000ULL / uint64_t(ovi.fps_num)
							     : 33366667ULL;
	uint64_t t = obs_get_video_frame_time() + *interval / 2;
	while (t < lastPull + *interval * 3 / 4)
		t += *interval;
	const uint64_t now = os_gettime_ns();
	if (t + *interval < now)
		t = now; // far behind (the machine was busy): pull now
	return t;
}

void receiveLoop(Receiver *r)
{
	os_set_thread_name("obsmix-ndi-recv");
	NDIlib_recv_instance_t recv = nullptr;
	NDIlib_framesync_instance_t sync = nullptr;
	int sentTally = -1;
	uint64_t ptzCheckedNs = 0, lastPull = 0;
	auto close = [&] {
		if (sync)
			ndi->framesync_destroy(sync); // before its receiver
		sync = nullptr;
		if (recv)
			ndi->recv_destroy(recv);
		recv = nullptr;
	};
	while (!r->stop) {
		bool reconnect = false;
		std::string name;
		bool low = false;
		std::string recvName;
		std::vector<Ndi::ReceiverCommand> commands;
		{
			std::lock_guard<std::mutex> lock(r->mutex);
			if (r->changed) {
				reconnect = true;
				r->changed = false;
			}
			name = r->name;
			low = r->lowBandwidth;
			recvName = r->receiverName;
			commands.swap(r->commands);
		}
		if (reconnect) {
			close();
			sentTally = -1;
			r->ptz = false;
			r->lastVideoStamp = 0;
			r->audioBaseNs = 0;
			if (!name.empty()) {
				NDIlib_recv_create_v3_t create;
				create.source_to_connect_to.p_ndi_name = name.c_str();
				create.source_to_connect_to.p_url_address = nullptr;
				create.color_format = NDIlib_recv_color_format_UYVY_BGRA;
				create.bandwidth = low ? NDIlib_recv_bandwidth_lowest : NDIlib_recv_bandwidth_highest;
				create.allow_video_fields = false; // progressive frames only
				create.p_ndi_recv_name = recvName.c_str();
				recv = ndi->recv_create_v3(&create);
				if (recv)
					sync = ndi->framesync_create(recv);
				blog(LOG_INFO, "[obsMix NDI] receiving '%s'%s", name.c_str(), low ? " (low bandwidth)" : "");
			}
		}
		if (!recv || !sync) {
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
			continue;
		}

		const int tally = r->tally;
		if (tally != sentTally) {
			NDIlib_tally_t t;
			t.on_program = (tally & 1) != 0;
			t.on_preview = (tally & 2) != 0;
			ndi->recv_set_tally(recv, &t);
			sentTally = tally;
		}
		// PTZ: sent within one Output frame of the operator moving the joystick.
		for (const Ndi::ReceiverCommand &command : commands)
			command(ndi, recv);
		// The sender says whether it offers PTZ a moment after connecting (and on status changes).
		uint64_t now = os_gettime_ns();
		if (now - ptzCheckedNs > 1000000000ULL) {
			r->ptz = ndi->recv_ptz_is_supported(recv);
			ptzCheckedNs = now;
		}

		uint64_t interval = 0;
		const uint64_t pull = nextPull(lastPull, &interval);
		os_sleepto_ns(pull);
		lastPull = pull;
		now = os_gettime_ns();

		NDIlib_video_frame_v2_t video = {};
		ndi->framesync_capture_video(sync, &video, NDIlib_frame_format_type_progressive);
		if (video.p_data) {
			// The same picture comes back until a new one is due: only a new one is handed to libobs.
			const uint64_t stamp = uint64_t(video.timestamp) ^ (uint64_t(video.timecode) << 1);
			if (stamp != r->lastVideoStamp) {
				r->lastVideoStamp = stamp;
				outputVideo(r, video, now);
			}
		}
		ndi->framesync_free_video(sync, &video);
		pullAudio(r, sync, now, pull + interval);
	}
	close();
}

const char *ndiName(void *)
{
	return "obsMix NDI";
}

void ndiUpdate(void *data, obs_data_t *settings)
{
	auto *r = static_cast<Receiver *>(data);
	std::lock_guard<std::mutex> lock(r->mutex);
	const std::string name = obs_data_get_string(settings, "ndi_name");
	const bool low = obs_data_get_bool(settings, "low_bandwidth");
	if (name != r->name || low != r->lowBandwidth) {
		r->name = name;
		r->lowBandwidth = low;
		r->changed = true;
	}
}

void *ndiCreate(obs_data_t *settings, obs_source_t *source)
{
	auto *r = new Receiver;
	r->source = source;
	r->receiverName = std::string("obsMix ") + obs_source_get_name(source);
	ndiUpdate(r, settings);
	// Each picture is pulled for the next Output frame (NDI's frame-sync, see receiveLoop): shown as it comes.
	obs_source_set_async_unbuffered(source, true);
	if (Ndi::available())
		r->thread = std::thread(receiveLoop, r);
	return r;
}

void ndiDestroy(void *data)
{
	auto *r = static_cast<Receiver *>(data);
	r->stop = true;
	if (r->thread.joinable())
		r->thread.join(); // at most one capture timeout (100 ms)
	delete r;
}

Receiver *receiverOf(obs_source_t *source)
{
	if (!source || qstrcmp(obs_source_get_unversioned_id(source), Ndi::SourceId) != 0)
		return nullptr;
	return static_cast<Receiver *>(obs_obj_get_data(source));
}

// ---------------------------------------------------------------------------
// Test sender (self-test)

std::thread senderThread;
std::atomic<bool> senderStop{false};

std::atomic<uint64_t> senderStartNs{0}; // test sender: when frame 0 was due
std::atomic<uint64_t> senderPeriodPs{0}; // and how often frames follow, on this machine's clock (ps)

void sendLoop(std::string name, Ndi::TestSenderOptions o)
{
	NDIlib_send_create_t create;
	create.p_ndi_name = name.c_str();
	create.p_groups = nullptr;
	// Paced by NDI at the frame rate; with jitter, a fast clock or stalls, paced here (each frame sent
	// up to jitterMs late, like a busy sender or network).
	const bool paced = o.jitterMs > 0 || o.clockPpm != 0 || o.stallMs > 0;
	create.clock_video = !paced;
	create.clock_audio = false;
	NDIlib_send_instance_t send = ndi->send_create(&create);
	if (!send)
		return;
	// The sender's frame period (1001/30 ms by its own clock) on this machine's clock.
	const double periodNs = 1001.0e9 / 30000.0 / (1.0 + double(o.clockPpm) / 1e6);
	senderPeriodPs = uint64_t(periodNs * 1000.0);
	const int w = 1280, h = 720;
	std::vector<uint8_t> uyvy(size_t(w) * h * 2);
	const int rate = 48000, samples = 1600; // 30 fps worth of audio
	std::vector<float> tone(size_t(samples) * 2);
	double phase = 0.0;
	const uint64_t start = os_gettime_ns();
	senderStartNs = start;
	uint32_t random = uint32_t(start) | 1u;
	const bool timecodes = o.audioTimecodeJitterMs > 0 || o.clockPpm != 0 || o.stallMs > 0;
	for (int n = 0; !senderStop; n++) {
		if (paced) {
			uint64_t due = start + uint64_t(double(n) * periodNs);
			if (o.jitterMs > 0) {
				random = random * 1103515245u + 12345u;
				due += uint64_t((random >> 8) % uint32_t(o.jitterMs * 1000)) * 1000;
			}
			// A stall: what falls in it leaves when it ends, all at once.
			if (o.stallMs > 0 && o.stallEveryMs > 0) {
				const uint64_t every = uint64_t(o.stallEveryMs) * 1000000ULL, stall = uint64_t(o.stallMs) * 1000000ULL;
				const uint64_t in = (due - start) % every;
				if (due - start >= every && in < stall)
					due += stall - in;
			}
			os_sleepto_ns(due);
		}
		// Grey frame with a white bar moving across it.
		const int bar = (n * 16) % w;
		for (int y = 0; y < h; y++) {
			uint8_t *row = uyvy.data() + size_t(y) * w * 2;
			for (int x = 0; x < w; x += 2) {
				const uint8_t luma = (x >= bar && x < bar + 64) ? 235 : 110;
				row[x * 2 + 0] = 128;
				row[x * 2 + 1] = luma;
				row[x * 2 + 2] = 128;
				row[x * 2 + 3] = luma;
			}
		}
		NDIlib_video_frame_v2_t v;
		v.xres = w;
		v.yres = h;
		v.FourCC = NDIlib_FourCC_video_type_UYVY;
		v.frame_rate_N = 30000;
		v.frame_rate_D = 1001;
		v.picture_aspect_ratio = 16.0f / 9.0f;
		v.frame_format_type = NDIlib_frame_format_type_progressive;
		v.timecode = NDIlib_send_timecode_synthesize;
		if (timecodes) // evenly spaced by the sender's own clock; the same base as the audio's (100 ns units)
			v.timecode = int64_t(start / 100) + int64_t(n) * 10010000000ll / 30000ll;
		v.p_data = uyvy.data();
		v.line_stride_in_bytes = w * 2;
		ndi->send_send_video_v2(send, &v);

		// 1 kHz tone, -12 dB, both channels.
		for (int i = 0; i < samples; i++) {
			const float s = 0.25f * float(std::sin(phase));
			phase += 2.0 * 3.14159265358979 * 1000.0 / rate;
			tone[size_t(i)] = s;
			tone[size_t(samples + i)] = s;
		}
		NDIlib_audio_frame_v3_t a;
		a.sample_rate = rate;
		a.no_channels = 2;
		a.no_samples = samples;
		a.timecode = NDIlib_send_timecode_synthesize;
		if (timecodes) {
			// Where this packet really is, off by up to audioTimecodeJitterMs either way (100 ns units).
			int64_t off = 0;
			if (o.audioTimecodeJitterMs > 0) {
				random = random * 1103515245u + 12345u;
				off = int64_t((random >> 8) % uint32_t(2 * o.audioTimecodeJitterMs + 1)) - o.audioTimecodeJitterMs;
			}
			a.timecode = int64_t(start / 100) + int64_t(n) * 10010000000ll / 30000ll + off * 10000ll;
		}
		a.FourCC = NDIlib_FourCC_audio_type_FLTP;
		a.p_data = reinterpret_cast<uint8_t *>(tone.data());
		a.channel_stride_in_bytes = samples * int(sizeof(float));
		ndi->send_send_audio_v3(send, &a);
	}
	ndi->send_destroy(send);
}

} // namespace

// ---------------------------------------------------------------------------
// Thumbnails

struct Ndi::Previews::State {
	std::function<void(const QString &, const QImage &)> onPicture;
	std::mutex lock;
	QStringList wanted;
	std::atomic<bool> stop{false};
	std::thread thread;
};

namespace {

QImage toPicture(const NDIlib_video_frame_v2_t &v)
{
	if ((v.FourCC != NDIlib_FourCC_type_BGRA && v.FourCC != NDIlib_FourCC_type_BGRX) || v.xres <= 0 ||
	    v.yres <= 0)
		return {};
	const QImage frame(v.p_data, v.xres, v.yres, v.line_stride_in_bytes, QImage::Format_RGB32);
	return frame.scaled(320, 180, Qt::KeepAspectRatio, Qt::SmoothTransformation); // a copy
}

} // namespace

Ndi::Previews::Previews(std::function<void(const QString &, const QImage &)> onPicture) : state(new State)
{
	state->onPicture = std::move(onPicture);
	State *s = state.get();
	s->thread = std::thread([s] {
		std::map<QString, NDIlib_recv_instance_t> feeds;
		QStringList done; // sources that already have their picture
		while (!s->stop) {
			QStringList wanted;
			{
				std::lock_guard<std::mutex> guard(s->lock);
				wanted = s->wanted;
			}
			for (auto it = feeds.begin(); it != feeds.end();) {
				if (wanted.contains(it->first)) {
					++it;
					continue;
				}
				ndi->recv_destroy(it->second);
				it = feeds.erase(it);
			}
			for (const QString &name : wanted) {
				if (feeds.count(name) || done.contains(name))
					continue;
				const QByteArray utf8 = name.toUtf8();
				NDIlib_recv_create_v3_t create;
				create.source_to_connect_to.p_ndi_name = utf8.constData();
				create.source_to_connect_to.p_url_address = nullptr;
				create.color_format = NDIlib_recv_color_format_BGRX_BGRA;
				create.bandwidth = NDIlib_recv_bandwidth_lowest;
				create.allow_video_fields = false;
				create.p_ndi_recv_name = "obsMix thumbnail";
				if (NDIlib_recv_instance_t recv = ndi->recv_create_v3(&create))
					feeds[name] = recv;
			}
			for (auto it = feeds.begin(); it != feeds.end();) {
				NDIlib_video_frame_v2_t v;
				QImage picture;
				if (ndi->recv_capture_v3(it->second, &v, nullptr, nullptr, 0) == NDIlib_frame_type_video) {
					picture = toPicture(v);
					ndi->recv_free_video_v2(it->second, &v);
				}
				if (picture.isNull() || s->stop) {
					++it;
					continue;
				}
				s->onPicture(it->first, picture);
				done << it->first;
				ndi->recv_destroy(it->second);
				it = feeds.erase(it);
			}
			std::this_thread::sleep_for(std::chrono::milliseconds(100));
		}
		for (auto &[name, recv] : feeds)
			ndi->recv_destroy(recv);
	});
}

Ndi::Previews::~Previews()
{
	state->stop = true;
	state->thread.join();
}

void Ndi::Previews::setSources(const QStringList &sources)
{
	std::lock_guard<std::mutex> guard(state->lock);
	state->wanted = sources;
}

bool Ndi::available(QString *error)
{
	std::call_once(loadOnce, loadRuntime);
	if (!ndi && error)
		*error = loadError;
	return ndi != nullptr;
}

const NDIlib_v6 *Ndi::runtime()
{
	return available() ? ndi : nullptr;
}

QString Ndi::runtimeVersion()
{
	return available() && ndi->version ? QString::fromUtf8(ndi->version()) : QString();
}

QString Ndi::downloadUrl()
{
	return QStringLiteral(NDILIB_REDIST_URL);
}

void Ndi::registerSource()
{
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE | OBS_SOURCE_CAP_DISABLED;
	info.get_name = ndiName;
	info.create = ndiCreate;
	info.destroy = ndiDestroy;
	info.update = ndiUpdate;
	obs_register_source(&info);
}

void Ndi::startDiscovery()
{
	if (finderStarting.exchange(true))
		return;
	// Creating the finder can take a moment (network); keep it off the calling thread.
	std::thread(createFinder).detach();
}

void Ndi::setExtraIps(const QString &ips)
{
	{
		std::lock_guard<std::mutex> lock(findMutex);
		const std::string list = ips.simplified().remove(QLatin1Char(' ')).toStdString();
		if (list == extraIpList)
			return;
		extraIpList = list;
	}
	if (finderStarting)
		std::thread(createFinder).detach(); // discovery already running: restart it with the IPs
}

QString Ndi::extraIps()
{
	std::lock_guard<std::mutex> lock(findMutex);
	return QString::fromStdString(extraIpList);
}

QStringList Ndi::sources()
{
	QStringList names;
	std::lock_guard<std::mutex> lock(findMutex);
	if (!finder)
		return names;
	uint32_t count = 0;
	const NDIlib_source_t *list = ndi->find_get_current_sources(finder, &count);
	for (uint32_t i = 0; i < count; i++)
		if (list[i].p_ndi_name)
			names << QString::fromUtf8(list[i].p_ndi_name);
	return names;
}

void Ndi::shutdown()
{
	if (!ndi)
		return;
	NDIlib_find_instance_t f = nullptr;
	{
		std::lock_guard<std::mutex> lock(findMutex);
		f = finder;
		finder = nullptr;
	}
	if (f)
		ndi->find_destroy(f);
	if (ndi->destroy)
		ndi->destroy();
	blog(LOG_INFO, "[obsMix NDI] runtime closed");
}

void Ndi::reconnect(obs_source_t *source)
{
	if (Receiver *r = receiverOf(source)) {
		std::lock_guard<std::mutex> lock(r->mutex);
		r->changed = true; // the receive thread closes and opens the receiver again
	}
}

void Ndi::runOnReceiver(obs_source_t *source, ReceiverCommand command)
{
	if (Receiver *r = receiverOf(source)) {
		std::lock_guard<std::mutex> lock(r->mutex);
		if (r->commands.size() < 64) // a sender that stopped answering must not pile them up
			r->commands.push_back(std::move(command));
	}
}

bool Ndi::ptzSupported(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r && r->ptz;
}

QString Ndi::hostOf(const QString &sourceName)
{
	std::lock_guard<std::mutex> lock(findMutex);
	if (!finder)
		return {};
	uint32_t count = 0;
	const NDIlib_source_t *list = ndi->find_get_current_sources(finder, &count);
	const QByteArray wanted = sourceName.toUtf8();
	for (uint32_t i = 0; i < count; i++)
		if (list[i].p_ndi_name && wanted == list[i].p_ndi_name && list[i].p_url_address) {
			const QString url = QString::fromUtf8(list[i].p_url_address); // "192.168.1.4:5961"
			return url.left(url.lastIndexOf(':') > 0 ? url.lastIndexOf(':') : url.size());
		}
	return {};
}

void Ndi::setTally(obs_source_t *source, bool program, bool preview)
{
	if (Receiver *r = receiverOf(source))
		r->tally = (program ? 1 : 0) | (preview ? 2 : 0);
}

quint64 Ndi::videoFrames(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r ? r->videoFrames.load() : 0;
}

quint64 Ndi::audioFrames(obs_source_t *source)
{
	Receiver *r = receiverOf(source);
	return r ? r->audioFrames.load() : 0;
}

bool Ndi::startTestSender(const QString &name, int jitterMs, int audioTimecodeJitterMs)
{
	TestSenderOptions o;
	o.jitterMs = jitterMs;
	o.audioTimecodeJitterMs = audioTimecodeJitterMs;
	return startTestSender(name, o);
}

bool Ndi::startTestSender(const QString &name, const TestSenderOptions &options)
{
	if (!available() || senderThread.joinable())
		return false;
	senderStop = false;
	senderThread = std::thread(sendLoop, name.toStdString(), options);
	return true;
}

void Ndi::stopTestSender()
{
	senderStop = true;
	if (senderThread.joinable())
		senderThread.join();
}

namespace {

// Self-test: reads the moving bar of the test pattern in every frame leaving the Output.
struct OutputWatch {
	std::atomic<bool> on{false};
	int lastStep = -1;
	quint64 frames = 0, repeats = 0, skips = 0, unreadable = 0;
	uint32_t width = 0, height = 0;
	double latencySumMs = 0, latencyMaxMs = 0;
	quint64 latencyCount = 0;
	int hold = 0, longestHold = 0;
	uint64_t firstNs = 0;
	double firstSum = 0, lastSum = 0;     // latency over the first 3 s, and over the 3 s before now
	quint64 firstCount = 0;
	std::vector<std::pair<uint64_t, double>> recent; // (time, latency) of the last 3 s
} watch;

constexpr int PatternSteps = 1280 / 16; // the bar moves 16 px per frame across 1280 px

void watchFrame(void *, video_data *frame)
{
	if (!watch.on || !frame || !frame->data[0])
		return;
	// Luma plane (NV12 / I420 output); one row through the middle of the picture.
	const uint8_t *row = frame->data[0] + size_t(frame->linesize[0]) * (watch.height / 2);
	int left = -1;
	for (uint32_t x = 0; x < watch.width; x++)
		if (row[x] > 190) {
			left = int(x);
			break;
		}
	watch.frames++;
	if (left < 0) {
		watch.unreadable++;
		return;
	}
	const int step = int(std::lround(double(left) * 1280.0 / watch.width / 16.0)) % PatternSteps;
	if (watch.lastStep >= 0) {
		const int moved = (step - watch.lastStep + PatternSteps) % PatternSteps;
		if (moved == 0) {
			watch.repeats++;
			watch.longestHold = std::max(watch.longestHold, ++watch.hold + 1);
		} else {
			watch.hold = 0;
			if (moved > 1)
				watch.skips += quint64(moved - 1);
		}
	}
	watch.lastStep = step;
	// Glass-to-glass inside obsMix: when this frame leaves the Output vs when the sender made it.
	if (const uint64_t start = senderStartNs) {
		const double period = double(senderPeriodPs.load()) / 1e9, cycle = period * PatternSteps;
		const double sinceStart = double(int64_t(frame->timestamp - start)) / 1e6;
		// Which pass of the bar across the picture this is: the one nearest the expected latency.
		double latency = std::fmod(sinceStart - step * period, cycle);
		if (latency < 0)
			latency += cycle;
		watch.latencySumMs += latency;
		watch.latencyMaxMs = std::max(watch.latencyMaxMs, latency);
		watch.latencyCount++;
		const uint64_t now = frame->timestamp;
		if (!watch.firstNs)
			watch.firstNs = now;
		if (now - watch.firstNs < 3000000000ULL) {
			watch.firstSum += latency;
			watch.firstCount++;
		}
		watch.recent.emplace_back(now, latency);
		size_t drop = 0;
		while (drop < watch.recent.size() && now - watch.recent[drop].first > 3000000000ULL)
			drop++;
		watch.recent.erase(watch.recent.begin(), watch.recent.begin() + ptrdiff_t(drop));
	}
}

} // namespace

void Ndi::startOutputWatch()
{
	obs_video_info ovi;
	if (!obs_get_video_info(&ovi))
		return;
	watch.width = ovi.output_width;
	watch.height = ovi.output_height;
	watch.lastStep = -1;
	watch.frames = watch.repeats = watch.skips = watch.unreadable = 0;
	watch.latencySumMs = watch.latencyMaxMs = 0;
	watch.latencyCount = 0;
	watch.hold = watch.longestHold = 0;
	watch.firstNs = 0;
	watch.firstSum = watch.lastSum = 0;
	watch.firstCount = 0;
	watch.recent.clear();
	watch.on = true;
	obs_add_raw_video_callback(nullptr, watchFrame, nullptr);
}

Ndi::OutputSmoothness Ndi::stopOutputWatch()
{
	obs_remove_raw_video_callback(watchFrame, nullptr); // waits for a running callback
	watch.on = false;
	Ndi::OutputSmoothness out;
	out.frames = watch.frames;
	out.repeats = watch.repeats;
	out.skips = watch.skips;
	out.unreadable = watch.unreadable;
	out.latencyMs = watch.latencyCount ? watch.latencySumMs / double(watch.latencyCount) : -1.0;
	out.maxLatencyMs = watch.latencyMaxMs;
	out.longestHold = watch.longestHold;
	out.firstLatencyMs = watch.firstCount ? watch.firstSum / double(watch.firstCount) : -1.0;
	double recent = 0;
	for (const auto &r : watch.recent)
		recent += r.second;
	out.lastLatencyMs = watch.recent.empty() ? -1.0 : recent / double(watch.recent.size());
	return out;
}
