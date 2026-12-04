#include "AudioEngine.hpp"

#include <QTimer>

#include <obs-module.h>
#include <util/platform.h>
#include <util/util_uint64.h>

#include <QSettings>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace {

AudioEngine *instance = nullptr;

// Same curve as libobs' OBS_FADER_LOG, so faders feel like OBS (top = 0 dB).
constexpr float LogOffsetDb = 6.0f;
constexpr float LogRangeDb = 96.0f;

float dbToMul(float db)
{
	return db <= -LogRangeDb ? 0.0f : std::pow(10.0f, db / 20.0f);
}

float mulToDb(float mul)
{
	return mul > 0.0f ? 20.0f * std::log10(mul) : -100.0f;
}

// --- Mixer and headphones source types ----------------------------------------------------

const char *mixerName(void *)
{
	return "obsMix Audio Mixer";
}

void *mixerCreate(obs_data_t *, obs_source_t *)
{
	return instance;
}

void mixerDestroy(void *) {}

// An output feed carries one mix (Master, Headphones or a bus) to a sound device through
// libobs audio monitoring, on the device set with obs_source_set_monitoring_device.
const char *feedName(void *)
{
	return "obsMix Output";
}

void *feedCreate(obs_data_t *, obs_source_t *)
{
	static int token = 0;
	return &token;
}

void feedDestroy(void *) {}

void storePeak(AudioEngine::Peak &peak, const float *left, const float *right, size_t frames)
{
	float l = 0.0f, r = 0.0f;
	for (size_t i = 0; i < frames; i++) {
		l = std::max(l, std::fabs(left[i]));
		r = std::max(r, std::fabs(right[i]));
	}
	peak.left = mulToDb(l);
	peak.right = mulToDb(r);
}

bool collectDevice(void *data, const char *name, const char *id)
{
	auto *out = static_cast<std::pair<QStringList *, QStringList *> *>(data);
	out->first->append(QString::fromUtf8(name));
	out->second->append(QString::fromUtf8(id));
	return true;
}

} // namespace

AudioEngine::AudioEngine(QObject *parent) : QObject(parent) {}

AudioEngine::~AudioEngine()
{
	stop();
}

float AudioEngine::faderToDb(float def)
{
	if (def >= 1.0f)
		return 0.0f;
	if (def <= 0.0f)
		return -std::numeric_limits<float>::infinity();
	return -(LogRangeDb + LogOffsetDb) * std::pow((LogRangeDb + LogOffsetDb) / LogOffsetDb, -def) + LogOffsetDb;
}

float AudioEngine::faderToMul(float def)
{
	return def <= 0.0f ? 0.0f : dbToMul(faderToDb(def));
}

void AudioEngine::registerSourceTypes()
{
	obs_source_info mixer = {};
	mixer.id = "obsmix_audio_mixer";
	mixer.type = OBS_SOURCE_TYPE_INPUT;
	// Like scenes: composite only (libobs rejects COMPOSITE | AUDIO); audio comes from audio_render.
	mixer.output_flags = OBS_SOURCE_COMPOSITE | OBS_SOURCE_CAP_DISABLED;
	mixer.get_name = mixerName;
	mixer.create = mixerCreate;
	mixer.destroy = mixerDestroy;
	mixer.audio_render = mixerAudioRender;
	mixer.enum_active_sources = mixerEnumSources;
	mixer.enum_all_sources = mixerEnumSources;
	obs_register_source(&mixer);

	obs_source_info feed = {};
	feed.id = "obsmix_output_feed";
	feed.type = OBS_SOURCE_TYPE_INPUT;
	feed.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_CAP_DISABLED;
	feed.get_name = feedName;
	feed.create = feedCreate;
	feed.destroy = feedDestroy;
	obs_register_source(&feed);

	Equalizer::registerFilter();
}

bool AudioEngine::start(uint32_t outputChannel)
{
	instance = this;
	channel = outputChannel;
	loadSettings();

	mixerSource = obs_source_create_private("obsmix_audio_mixer", "obsMix Audio Mixer", nullptr);
	if (!mixerSource)
		return false;
	for (int i = 0; i < OutputCount; i++) {
		QByteArray name = QStringLiteral("obsMix Output %1").arg(outputName(i)).toUtf8();
		feeds[i] = obs_source_create_private("obsmix_output_feed", name.constData(), nullptr);
		if (!feeds[i])
			return false;
		// Fed from the mix itself, one tick behind by nature: never a reason for libobs to add audio
		// buffering (a device reopened - the system's default output changed - pushed it to 960 ms).
		obs_source_set_audio_not_buffering(feeds[i], true);
	}
	obs_source_set_volume(feeds[HeadphonesOutput], faderToMul(headphones));

	// Outputs on the system default follow it when it changes in Windows (no restart). Windows
	// reports a change several times (per role, per step): settle before reopening.
	defaultSettle = new QTimer(this);
	defaultSettle->setSingleShot(true);
	defaultSettle->setInterval(300);
	connect(defaultSettle, &QTimer::timeout, this, &AudioEngine::followDefaultDevice);
	defaultWatch = std::make_unique<DefaultAudioDevice>([this] {
		QMetaObject::invokeMethod(this, [this] { if (defaultSettle) defaultSettle->start(); }, Qt::QueuedConnection);
	});

	// Inputs only fill mix 0 while something consumes it; keep it consumed so meters and
	// outputs work even when nothing is recording or streaming.
	audio_output_connect(obs_get_audio(), 0, nullptr, keepMixAlive, this);

	obs_set_output_source(channel, mixerSource);
	// libobs only plays monitored audio of active sources: the feeds are children of the mixer.
	for (auto &f : feeds)
		obs_source_add_active_child(mixerSource, f);
	for (int i = 0; i < OutputCount; i++)
		applyOutputDevice(i);

	running = true;
	return true;
}

void AudioEngine::stop()
{
	if (!running)
		return;
	running = false;

	defaultWatch.reset();
	if (defaultSettle)
		defaultSettle->stop();
	if (reopenThread.joinable())
		reopenThread.join();

	obs_set_output_source(channel, nullptr);
	audio_output_disconnect(obs_get_audio(), 0, keepMixAlive, this);

	std::map<obs_source_t *, std::unique_ptr<Channel>> doomed;
	{
		std::lock_guard<std::mutex> lock(mutex);
		doomed.swap(channelMap);
		renderList.clear();
	}
	doomed.clear();

	for (auto &f : feeds) {
		obs_source_set_monitoring_type(f, OBS_MONITORING_TYPE_NONE);
		f = nullptr;
	}
	mixerSource = nullptr;
	instance = nullptr;
}

void AudioEngine::keepMixAlive(void *, size_t, audio_data *) {}

// ---------------------------------------------------------------------------
// Channels

AudioEngine::Channel *AudioEngine::find(obs_source_t *source) const
{
	auto it = channelMap.find(source);
	return it == channelMap.end() ? nullptr : it->second.get();
}

void AudioEngine::addInput(obs_source_t *source, bool withAudio)
{
	auto c = std::make_unique<Channel>();
	c->source = source;
	c->audio = withAudio && (obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO) != 0;
	// New inputs start silent (Audio off, on the default buses - none unless set in Settings > Audio): a
	// video added during a show must never be heard before the operator turns it on. With Auto, it comes
	// on when the input goes on air.
	c->routing = testNew ? testNewRoute : defaultRoute;
	c->follow = testNew ? false : autoMixNew;
	c->on = testNew && testNewOn;

	// Only mix 0 of each input is read by the mixer; skip copying the other seven.
	obs_source_set_audio_mixers(source, 1);
	applyVolume(*c);

	{
		std::lock_guard<std::mutex> lock(mutex);
		renderList.push_back(c.get());
		channelMap[source] = std::move(c);
	}
	// Outside the lock: libobs may call back into mixerEnumSources.
	obs_source_add_active_child(mixerSource, source);
	emit configChanged();
}

void AudioEngine::removeInput(obs_source_t *source)
{
	std::unique_ptr<Channel> doomed;
	{
		std::lock_guard<std::mutex> lock(mutex);
		auto it = channelMap.find(source);
		if (it == channelMap.end())
			return;
		renderList.erase(std::remove(renderList.begin(), renderList.end(), it->second.get()), renderList.end());
		doomed = std::move(it->second);
		channelMap.erase(it);
	}
	obs_source_remove_active_child(mixerSource, source);
	doomed.reset();
	emit configChanged();
}

bool AudioEngine::hasAudio(obs_source_t *source) const
{
	Channel *c = find(source);
	return c && c->audio;
}

void AudioEngine::applyVolume(Channel &c)
{
	float mul = faderToMul(c.fader) * dbToMul(c.gainDb) * (c.pad ? 0.1f : 1.0f);
	obs_source_set_volume(c.source, mul);
}

uint32_t AudioEngine::routing(obs_source_t *source) const
{
	std::lock_guard<std::mutex> lock(mutex);
	Channel *c = find(source);
	return c ? c->routing : 0;
}

void AudioEngine::setRouting(obs_source_t *source, uint32_t mask)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (Channel *c = find(source))
			c->routing = mask;
	}
	emit configChanged();
}

void AudioEngine::toggleRoute(obs_source_t *source, uint32_t bit)
{
	setRouting(source, routing(source) ^ bit);
}

bool AudioEngine::follow(obs_source_t *source) const
{
	std::lock_guard<std::mutex> lock(mutex);
	Channel *c = find(source);
	return c && c->follow;
}

void AudioEngine::setFollow(obs_source_t *source, bool on)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (Channel *c = find(source)) {
			c->follow = on;
			// Turning Auto on takes effect right away: audio on only if the input is on air.
			if (on)
				c->on = c->onAir;
		}
	}
	emit configChanged();
}

bool AudioEngine::isOn(obs_source_t *source) const
{
	std::lock_guard<std::mutex> lock(mutex);
	Channel *c = find(source);
	return c && c->on;
}

void AudioEngine::setOn(obs_source_t *source, bool on)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (Channel *c = find(source))
			c->on = on;
	}
	emit configChanged();
}

bool AudioEngine::solo(obs_source_t *source) const
{
	std::lock_guard<std::mutex> lock(mutex);
	Channel *c = find(source);
	return c && c->solo;
}

void AudioEngine::setSolo(obs_source_t *source, bool on)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (Channel *c = find(source))
			c->solo = on;
	}
	emit configChanged();
}

bool AudioEngine::muteInHeadphones(obs_source_t *source) const
{
	std::lock_guard<std::mutex> lock(mutex);
	const Channel *c = find(source);
	return c && c->noPhones;
}

void AudioEngine::setMuteInHeadphones(obs_source_t *source, bool mute)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		if (Channel *c = find(source))
			c->noPhones = mute;
	}
	emit configChanged();
}

AudioEngine::ChannelMode AudioEngine::channelMode(obs_source_t *source) const
{
	std::lock_guard<std::mutex> lock(mutex);
	Channel *c = find(source);
	return c ? c->mode : ChannelMode::Stereo;
}

void AudioEngine::setChannelMode(obs_source_t *source, ChannelMode mode)
{
	std::lock_guard<std::mutex> lock(mutex);
	if (Channel *c = find(source))
		c->mode = mode;
}

float AudioEngine::fader(obs_source_t *source) const
{
	Channel *c = find(source);
	return c ? c->fader : 0.0f;
}

void AudioEngine::setFader(obs_source_t *source, float deflection)
{
	if (Channel *c = find(source)) {
		c->fader = std::clamp(deflection, 0.0f, 1.0f);
		applyVolume(*c);
	}
}

float AudioEngine::gainDb(obs_source_t *source) const
{
	Channel *c = find(source);
	return c ? c->gainDb : 0.0f;
}

void AudioEngine::setGainDb(obs_source_t *source, float db)
{
	if (Channel *c = find(source)) {
		c->gainDb = db;
		applyVolume(*c);
	}
}

bool AudioEngine::pad(obs_source_t *source) const
{
	Channel *c = find(source);
	return c && c->pad;
}

void AudioEngine::setPad(obs_source_t *source, bool on)
{
	if (Channel *c = find(source)) {
		c->pad = on;
		applyVolume(*c);
	}
}

int AudioEngine::delayMs(obs_source_t *source) const
{
	Channel *c = find(source);
	return c ? c->delayMs : 0;
}

void AudioEngine::setDelayMs(obs_source_t *source, int ms)
{
	if (Channel *c = find(source)) {
		c->delayMs = ms;
		obs_source_set_sync_offset(source, int64_t(ms) * 1000000);
	}
}

bool AudioEngine::visibleInMixer(obs_source_t *source) const
{
	Channel *c = find(source);
	return c && c->visible;
}

void AudioEngine::setVisibleInMixer(obs_source_t *source, bool visible)
{
	if (Channel *c = find(source)) {
		c->visible = visible;
		emit inputVisibilityChanged();
	}
}

AudioEngine::Dsp AudioEngine::dsp(obs_source_t *source) const
{
	Channel *c = find(source);
	return c ? c->dsp : Dsp{};
}

void AudioEngine::setDsp(obs_source_t *source, const Dsp &dsp)
{
	if (Channel *c = find(source)) {
		c->dsp = dsp;
		applyDsp(*c);
	}
}

void AudioEngine::applyDsp(Channel &c)
{
	// Created together on first use so the chain order is always gate → EQ → compressor.
	if (!c.gateFilter) {
		c.gateFilter = obs_source_create_private("noise_gate_filter", "obsMix Noise Gate", nullptr);
		c.eqFilter = obs_source_create_private(Equalizer::FilterId, "obsMix EQ", nullptr);
		c.compressorFilter = obs_source_create_private("compressor_filter", "obsMix Compressor", nullptr);
		for (obs_source_t *f : {c.gateFilter.Get(), c.eqFilter.Get(), c.compressorFilter.Get()})
			if (f)
				obs_source_filter_add(c.source, f);
	}

	const Dsp &d = c.dsp;
	if (c.gateFilter) {
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_double(s, "open_threshold", d.gateThresholdDb);
		obs_data_set_double(s, "close_threshold", d.gateThresholdDb - 6.0);
		obs_data_set_int(s, "attack_time", 25);
		obs_data_set_int(s, "hold_time", 200);
		obs_data_set_int(s, "release_time", 150);
		obs_source_update(c.gateFilter, s);
		obs_source_set_enabled(c.gateFilter, d.gateOn);
	}
	if (c.eqFilter) {
		OBSDataAutoRelease s = obs_data_create();
		for (int band = 0; band < Equalizer::BandCount; band++)
			obs_data_set_double(s, Equalizer::bandKey(band), d.eqDb[band]);
		obs_source_update(c.eqFilter, s);
		obs_source_set_enabled(c.eqFilter, d.eqOn);
	}
	if (c.compressorFilter) {
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_double(s, "ratio", d.compressorRatio);
		obs_data_set_double(s, "threshold", d.compressorThresholdDb);
		obs_data_set_int(s, "attack_time", 6);
		obs_data_set_int(s, "release_time", 60);
		obs_data_set_double(s, "output_gain", 0.0);
		obs_source_update(c.compressorFilter, s);
		obs_source_set_enabled(c.compressorFilter, d.compressorOn);
	}
}

void AudioEngine::setOnAir(const std::vector<obs_source_t *> &sources, int ramp)
{
	bool changed = false;
	{
		std::lock_guard<std::mutex> lock(mutex);
		rampMs = std::max(ramp, 20);
		for (auto &[source, c] : channelMap) {
			const bool onAir = std::find(sources.begin(), sources.end(), source) != sources.end();
			// Audio follows video: switch the audio on when going on air, off when leaving.
			if (c->follow && onAir != c->onAir && c->on != onAir) {
				c->on = onAir;
				changed = true;
			}
			c->onAir = onAir;
		}
	}
	if (changed)
		emit configChanged();
}

std::shared_ptr<AudioTap> AudioEngine::addTap(obs_source_t *exclude, int mix)
{
	obs_audio_info oai = {};
	obs_get_audio_info(&oai);
	auto tap = std::make_shared<AudioTap>(oai.samples_per_sec ? oai.samples_per_sec : 48000);
	tap->exclude = exclude;
	tap->mix = mix;
	std::lock_guard<std::mutex> lock(mutex);
	taps.push_back(tap);
	// Room made here, so the audio thread never allocates.
	tapContrib.reserve(taps.size() * 2 * AUDIO_OUTPUT_FRAMES);
	masterGains.reserve(AUDIO_OUTPUT_FRAMES);
	tapOut.reserve(2 * AUDIO_OUTPUT_FRAMES);
	return tap;
}

void AudioEngine::removeTap(const std::shared_ptr<AudioTap> &tap)
{
	std::lock_guard<std::mutex> lock(mutex);
	taps.erase(std::remove(taps.begin(), taps.end(), tap), taps.end());
}

void AudioEngine::setTapMix(const std::shared_ptr<AudioTap> &tap, int mix)
{
	std::lock_guard<std::mutex> lock(mutex);
	if (tap)
		tap->mix = mix;
}

// Each tap's mix without its excluded input, with the same gains the mix got. mixes[m]: Master
// (0) and buses (1..7), final; tapContrib: what the excluded input added (post fader / Auto, before
// bus and Master gains); masterGains: the Master gain of each sample (fader, mute, FTB).
void AudioEngine::renderTaps(const float *const *mixes, const float *phonesL, const float *phonesR, bool useSolo,
			     bool useNoPhones, size_t channels, size_t frames)
{
	for (size_t t = 0; t < taps.size(); t++) {
		AudioTap &tap = *taps[t];
		const float *cl = tapContrib.data() + t * 2 * frames;
		const float *cr = cl + frames;
		const Channel *excluded = find(static_cast<obs_source_t *>(tap.exclude));
		const uint32_t routing = excluded ? excluded->routing : 0;
		float *outL = tapOut.data(), *outR = tapOut.data() + frames;
		if (tap.mix >= 1 && tap.mix <= BusCount) {
			const Bus &bus = buses[size_t(tap.mix - 1)];
			if (!bus.enabled) {
				std::fill(tapOut.begin(), tapOut.begin() + 2 * frames, 0.0f);
			} else {
				const float k = (routing & (1u << tap.mix)) ? (bus.muted ? 0.0f : faderToMul(bus.fader)) : 0.0f;
				const float *l = mixes[tap.mix * channels], *r = mixes[tap.mix * channels + (channels > 1 ? 1 : 0)];
				for (size_t i = 0; i < frames; i++) {
					outL[i] = l[i] - cl[i] * k;
					outR[i] = r[i] - cr[i] * k;
				}
			}
		} else {
			// Master (or Headphones): straight and through buses sent to Master.
			float k = (routing & MasterBit) ? 1.0f : 0.0f;
			for (int b = 0; b < BusCount; b++)
				if ((routing & (1u << (b + 1))) && buses[b].enabled && buses[b].toMaster)
					k += buses[b].muted ? 0.0f : faderToMul(buses[b].fader);
			const float *l = mixes[0], *r = mixes[channels > 1 ? 1 : 0];
			if (tap.mix == AudioTap::Headphones && useSolo) {
				l = phonesL; // what the operator soloes (talkback)
				r = phonesR;
				k = 0.0f;
			} else if (tap.mix == AudioTap::Headphones && useNoPhones) {
				l = phonesL; // Master without the Mute in Headphones inputs
				r = phonesR;
				if (excluded && excluded->noPhones)
					k = 0.0f;
			}
			for (size_t i = 0; i < frames; i++) {
				const float g = k * masterGains[i];
				outL[i] = l[i] - cl[i] * g;
				outR[i] = r[i] - cr[i] * g;
			}
		}
		tap.write(outL, outR, frames);
	}
}

void AudioEngine::startCapture(int seconds)
{
	std::vector<float> buffer(size_t(std::max(seconds, 1)) * 48000);
	std::lock_guard<std::mutex> lock(mutex);
	capture.swap(buffer);
	captureLen = 0;
	capturing = true;
}

std::vector<float> AudioEngine::stopCapture()
{
	std::lock_guard<std::mutex> lock(mutex);
	capturing = false;
	capture.resize(captureLen);
	return std::move(capture);
}

void AudioEngine::captureBlock(const float *samples, size_t frames)
{
	if (!capturing)
		return;
	const size_t n = std::min(frames, capture.size() - captureLen);
	if (samples)
		std::memcpy(capture.data() + captureLen, samples, n * sizeof(float));
	else
		std::fill_n(capture.data() + captureLen, n, 0.0f);
	captureLen += n;
}

void AudioEngine::holdInput(obs_source_t *source, bool hold, int settleMs, bool byStamp)
{
	std::lock_guard<std::mutex> lock(mutex);
	Channel *c = find(source);
	if (!c)
		return;
	// See the header: ends with the audio stamped settleMs from now (and, after a seek/restart,
	// once the new audio runs steadily); starts at once, or by stamp.
	const uint64_t now = os_gettime_ns();
	if (hold) {
		c->releaseTs = 0;
		c->stampedHold = byStamp;
		if (byStamp) {
			c->holdFromTs = now;
		} else {
			c->hold = true;
			c->holdFromTs = 0;
		}
	} else {
		c->releaseTs = now + uint64_t(std::max(settleMs, 0)) * 1000000ULL;
	}
	if (!hold && settleMs > 0) {
		// The old audio may still arrive until the seek/restart lands: wait for that jump, then
		// for settleMs of steady audio - counted from the audio stamped now on (the audio from
		// before, still in libobs's buffer, plays normally).
		c->pendingSettle = size_t(settleMs) * 48; // 48 kHz; only needs to be roughly right
		c->settleFromTs = now;
	}
}

uint64_t AudioEngine::mixNow() const
{
	const uint64_t t = mixClock.load(std::memory_order_relaxed);
	return t ? t + mixBlockNs.load(std::memory_order_relaxed) : os_gettime_ns();
}

uint64_t AudioEngine::bufferingNs() const
{
	const uint64_t now = os_gettime_ns(), mix = mixNow();
	return now > mix ? now - mix : 0;
}

void AudioEngine::releaseInputAt(obs_source_t *source, uint64_t ts)
{
	std::lock_guard<std::mutex> lock(mutex);
	Channel *c = find(source);
	if (!c)
		return;
	c->hold = true;
	c->holdFromTs = 0;
	c->settleFromTs = 0;
	c->releaseTs = ts;
	c->settleSamples = 0;
	c->awaitJump = false;
}

void AudioEngine::setFadeToBlack(bool on, int ramp)
{
	std::lock_guard<std::mutex> lock(mutex);
	ftbOn = on;
	rampMs = std::max(ramp, 20);
}

// ---------------------------------------------------------------------------
// Master, buses, headphones

AudioEngine::Bus AudioEngine::bus(int index) const
{
	std::lock_guard<std::mutex> lock(mutex);
	return buses[index];
}

QString AudioEngine::busLabel(int index) const
{
	std::lock_guard<std::mutex> lock(mutex);
	return buses[index].name.isEmpty() ? busLetter(index) : buses[index].name;
}

void AudioEngine::setBusEnabled(int index, bool enabled)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		buses[index].enabled = enabled;
	}
	saveSettings();
	emit configChanged();
}

void AudioEngine::setBusName(int index, const QString &name)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		buses[index].name = name;
	}
	saveSettings();
	emit configChanged();
}

void AudioEngine::setBusFader(int index, float deflection)
{
	std::lock_guard<std::mutex> lock(mutex);
	buses[index].fader = std::clamp(deflection, 0.0f, 1.0f);
}

void AudioEngine::setBusMuted(int index, bool muted)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		buses[index].muted = muted;
	}
	emit configChanged();
}

void AudioEngine::setBusToMaster(int index, bool on)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		buses[index].toMaster = on;
	}
	emit configChanged();
}

void AudioEngine::setBusSolo(int index, bool on)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		buses[index].solo = on;
	}
	emit configChanged();
}

float AudioEngine::masterFader() const
{
	std::lock_guard<std::mutex> lock(mutex);
	return master;
}

void AudioEngine::setMasterFader(float deflection)
{
	std::lock_guard<std::mutex> lock(mutex);
	master = std::clamp(deflection, 0.0f, 1.0f);
}

bool AudioEngine::masterMuted() const
{
	std::lock_guard<std::mutex> lock(mutex);
	return masterMute;
}

void AudioEngine::setMasterMuted(bool muted)
{
	{
		std::lock_guard<std::mutex> lock(mutex);
		masterMute = muted;
	}
	emit configChanged();
}

float AudioEngine::headphonesVolume() const
{
	return headphones;
}

void AudioEngine::setHeadphonesVolume(float deflection)
{
	headphones = std::clamp(deflection, 0.0f, 1.0f);
	if (feeds[HeadphonesOutput])
		obs_source_set_volume(feeds[HeadphonesOutput], faderToMul(headphones));
	saveSettings();
}

bool AudioEngine::anySolo() const
{
	std::lock_guard<std::mutex> lock(mutex);
	for (auto &[source, c] : channelMap)
		if (c->solo)
			return true;
	for (const Bus &b : buses)
		if (b.enabled && b.solo)
			return true;
	return false;
}

// ---------------------------------------------------------------------------
// Settings

void AudioEngine::setShowAllBusButtons(bool on)
{
	showAllBuses = on;
	saveSettings();
	emit configChanged();
}

void AudioEngine::setAutoMixDefault(bool on)
{
	autoMixNew = on;
	saveSettings();
}

void AudioEngine::setDefaultRouting(uint32_t mask)
{
	defaultRoute = mask;
	saveSettings();
}

void AudioEngine::setFtbIncludesAudio(bool on)
{
	std::lock_guard<std::mutex> lock(mutex);
	ftbAudio = on;
	saveSettings();
}

QString AudioEngine::outputName(int output) const
{
	if (output == MasterOutput)
		return tr("Master");
	if (output == HeadphonesOutput)
		return tr("Headphones");
	return tr("Bus %1").arg(busLetter(output - FirstBusOutput));
}

void AudioEngine::setOutputDevice(int output, const QString &id)
{
	if (output < 0 || output >= OutputCount)
		return;
	deviceIds[output] = id;
	applyOutputDevice(output);
	saveSettings();
}

void AudioEngine::applyOutputDevice(int output)
{
	obs_source_t *feed = feeds[output];
	if (!feed)
		return;
	const QString &id = deviceIds[output];
	{
		std::lock_guard<std::mutex> lock(mutex);
		outputLive[output] = !id.isEmpty();
	}
	std::lock_guard<std::mutex> lock(deviceMutex);
	if (id.isEmpty()) {
		obs_source_set_monitoring_type(feed, OBS_MONITORING_TYPE_NONE);
		return;
	}
	obs_source_set_monitoring_device(feed, id.toUtf8().constData());
	obs_source_set_monitoring_type(feed, OBS_MONITORING_TYPE_MONITOR_ONLY);
}

void AudioEngine::followDefaultDevice()
{
	if (!running)
		return;
	std::vector<obs_source_t *> moving; // the feeds live until stop(), which joins this thread
	for (int i = 0; i < OutputCount; i++)
		if (feeds[i] && deviceIds[i] == QLatin1String(SystemDefaultDevice))
			moving.push_back(feeds[i]);
	if (moving.empty())
		return;
	if (reopenThread.joinable())
		reopenThread.join(); // the previous reopen (a few ms); changes come seconds apart
	blog(LOG_INFO, "[obsMix audio] system default output changed: reopening %d output(s)", int(moving.size()));
	reopenThread = std::thread([this, moving] {
		DefaultAudioDevice::ThreadScope com;
		std::lock_guard<std::mutex> lock(deviceMutex);
		// Setting the same id tears the monitor down and opens it again: it reads the default anew.
		for (obs_source_t *feed : moving)
			obs_source_set_monitoring_device(feed, SystemDefaultDevice);
	});
}

QStringList AudioEngine::outputDevices(QStringList *ids)
{
	QStringList names;
	std::pair<QStringList *, QStringList *> out{&names, ids};
	obs_enum_audio_monitoring_devices(collectDevice, &out);
	return names;
}

void AudioEngine::loadSettings()
{
	QSettings s;
	s.beginGroup("audio");
	for (int i = 0; i < BusCount; i++) {
		buses[i].enabled = s.value(QStringLiteral("bus%1/enabled").arg(i), false).toBool();
		buses[i].name = s.value(QStringLiteral("bus%1/name").arg(i)).toString();
		buses[i].toMaster = s.value(QStringLiteral("bus%1/toMaster").arg(i), false).toBool();
	}
	showAllBuses = s.value("showAllBusButtons", false).toBool();
	autoMixNew = s.value("autoMix", false).toBool();
	defaultRoute = s.value("newInputRouting", 0u).toUInt(); // ("defaultRouting" was Master by default)
	ftbAudio = s.value("ftbIncludesAudio", false).toBool();
	headphones = s.value("headphones", 1.0).toFloat();
	// Headphones play on the system default device unless set otherwise; the other outputs start off.
	for (int i = 0; i < OutputCount; i++)
		deviceIds[i] = s.value(QStringLiteral("output%1/device").arg(i),
				       i == HeadphonesOutput ? QString::fromLatin1(SystemDefaultDevice) : QString())
				       .toString();
	s.endGroup();
}

void AudioEngine::saveSettings() const
{
	QSettings s;
	s.beginGroup("audio");
	for (int i = 0; i < BusCount; i++) {
		s.setValue(QStringLiteral("bus%1/enabled").arg(i), buses[i].enabled);
		s.setValue(QStringLiteral("bus%1/name").arg(i), buses[i].name);
		s.setValue(QStringLiteral("bus%1/toMaster").arg(i), buses[i].toMaster);
	}
	s.setValue("showAllBusButtons", showAllBuses);
	s.setValue("autoMix", autoMixNew);
	s.setValue("newInputRouting", defaultRoute);
	s.setValue("ftbIncludesAudio", ftbAudio);
	s.setValue("headphones", headphones);
	for (int i = 0; i < OutputCount; i++)
		s.setValue(QStringLiteral("output%1/device").arg(i), deviceIds[i]);
	s.endGroup();
}

// ---------------------------------------------------------------------------
// Audio thread

void AudioEngine::mixerEnumSources(void *data, obs_source_enum_proc_t callback, void *param)
{
	auto *self = static_cast<AudioEngine *>(data);
	if (!self)
		return;
	std::vector<OBSSource> children;
	{
		std::lock_guard<std::mutex> lock(self->mutex);
		for (Channel *c : self->renderList)
			children.push_back(c->source);
	}
	for (auto &f : self->feeds)
		if (f)
			children.push_back(f.Get());
	for (obs_source_t *child : children)
		callback(self->mixerSource, child, param);
}

bool AudioEngine::mixerAudioRender(void *data, uint64_t *tsOut, obs_source_audio_mix *audio, uint32_t mixers,
				   size_t channels, size_t sampleRate)
{
	auto *self = static_cast<AudioEngine *>(data);
	return self && self->render(tsOut, audio, mixers, channels, sampleRate);
}

void AudioEngine::sendToFeed(int output, float *const *planes, size_t channels, size_t frames, size_t sampleRate,
			     uint64_t timestamp)
{
	obs_source_t *feed = feeds[output];
	if (!feed || !outputLive[output])
		return;
	obs_source_audio out = {};
	for (size_t ch = 0; ch < channels; ch++)
		out.data[ch] = reinterpret_cast<const uint8_t *>(planes[ch]);
	out.frames = uint32_t(frames);
	out.speakers = speaker_layout(channels);
	out.format = AUDIO_FORMAT_FLOAT_PLANAR;
	out.samples_per_sec = uint32_t(sampleRate);
	out.timestamp = timestamp;
	obs_source_output_audio(feed, &out);
}

bool AudioEngine::render(uint64_t *tsOut, obs_source_audio_mix *audio, uint32_t mixers, size_t channels,
			 size_t sampleRate)
{
	constexpr size_t frames = AUDIO_OUTPUT_FRAMES;
	std::lock_guard<std::mutex> lock(mutex);

	const uint64_t blockNs = util_mul_div64(frames, 1000000000ULL, sampleRate);
	uint64_t earliest = 0;
	for (Channel *c : renderList) {
		if (!c->audio || obs_source_audio_pending(c->source))
			continue;
		uint64_t ts = obs_source_get_audio_timestamp(c->source);
		if (ts && (!earliest || ts < earliest))
			earliest = ts;
	}

	// Output clock = the libobs mix clock (obsMix libobs: obs_get_audio_render_ts), one block per
	// audio tick. Following the inputs' own timestamps made the output jump by part of a block (or
	// repeat one) whenever a video paused, seeked or restarted - heard as clicks and stutter.
	if (const uint64_t tick = obs_get_audio_render_ts())
		outTs = tick;
	else if (earliest)
		outTs = earliest;
	else if (outTs)
		outTs += blockNs;
	const uint64_t timestamp = outTs;
	if (timestamp) {
		mixClock.store(timestamp, std::memory_order_relaxed);
		mixBlockNs.store(blockNs, std::memory_order_relaxed);
	}

	// An input heard until the last block whose audio did not come: the block is mixed as usual, so its
	// sound falls to silence from its last sample (fallToSilence) instead of stopping dead.
	bool falling = false;
	for (const Channel *c : renderList)
		falling = falling || (c->nextTs && c->tail < TailSamples && c->lastGain != 0.0f);
	if (!earliest && (!falling || !timestamp)) {
		masterLevels.left = masterLevels.right = -100.0f;
		for (Peak &p : busLevels)
			p.left = p.right = -100.0f;
		for (Channel *c : renderList) {
			c->nextTs = 0;
			c->declick = 0.0f;
		}
		// Keep the devices fed with silence, so they do not drain and re-buffer (another click)
		// when audio comes back.
		if (timestamp) {
			work.assign(channels * frames, 0.0f);
			float *planes[MAX_AUDIO_CHANNELS] = {};
			for (size_t ch = 0; ch < channels; ch++)
				planes[ch] = work.data() + ch * frames;
			for (int o = 0; o < OutputCount; o++)
				sendToFeed(o, planes, channels, frames, sampleRate, timestamp);
			captureBlock(nullptr, frames);
			for (const auto &tap : taps)
				tap->write(work.data(), work.data(), frames); // calls keep a steady clock
		}
		return false;
	}

	work.assign(MixCount * channels * frames, 0.0f);
	phones.assign(channels * frames, 0.0f);
	phonesMain.assign(channels * frames, 0.0f); // first: what the Mute in Headphones inputs add to Master
	bool anyNoPhones = false;
	gains.resize(frames);
	tapContrib.assign(taps.size() * 2 * frames, 0.0f); // (room made in addTap)
	masterGains.resize(frames);
	tapOut.resize(2 * frames);
	auto buf = [&](size_t mix, size_t ch) { return work.data() + (mix * channels + ch) * frames; };
	auto phonesBuf = [&](size_t ch) { return phones.data() + ch * frames; };

	const float step = 1.0f / (float(rampMs) / 1000.0f * float(sampleRate));
	bool anyInputSolo = false;

	const float declickStep = 1.0f / (0.008f * float(sampleRate)); // 8 ms fades
	// An input whose next block did not come or jumped: its sound falls from its last sample to 0 at the
	// start of this block, routed like its audio (mixes, the Video Call returns it is taken out of, headphones).
	auto fallToSilence = [&](Channel *c) {
		const size_t n = std::min(frames, TailSamples - c->tail);
		for (size_t i = 0; i < n; i++) {
			c->tail++;
			const float f = 1.0f - float(c->tail) / float(TailSamples);
			const float gl = c->lastL * f * c->lastGain, gr = c->lastR * f * c->lastGain;
			for (size_t t = 0; t < taps.size(); t++)
				if (taps[t]->exclude == c->source.Get()) {
					float *contrib = tapContrib.data() + t * 2 * frames;
					contrib[i] += gl;
					contrib[frames + i] += gr;
				}
			if (c->noPhones && (c->routing & 1u)) {
				phonesMain[i] += gl;
				if (channels > 1)
					phonesMain[frames + i] += gr;
				anyNoPhones = true;
			}
			for (int m = 0; m < MixCount; m++) {
				if (!(c->routing & (1u << m)) || (m > 0 && !buses[m - 1].enabled))
					continue;
				buf(m, 0)[i] += gl;
				if (channels > 1)
					buf(m, 1)[i] += gr;
			}
		}
	};
	for (Channel *c : renderList) {
		uint64_t ts = 0;
		if (c->audio && !obs_source_audio_pending(c->source))
			ts = obs_source_get_audio_timestamp(c->source);
		if (!ts) {
			// No audio this block (paused, seeking, ended): it comes back with a fade-in. Playing until
			// the last block, it ends with a short fall from its last sample, not a step to silence.
			if (c->nextTs && c->tail < TailSamples)
				fallToSilence(c);
			c->nextTs = 0;
			c->declick = 0.0f;
			continue;
		}

		// A gap or a jump in the input's own audio (seek, restart, new file) starts over: the
		// first moments after one stutter in libobs, so they stay muted for settleSamples.
		// The input's block may start before or after the output block (by part of a block). In
		// steady playback it starts exactly with it; otherwise its audio is (re)starting.
		size_t pos = 0, skip = 0;
		if (ts >= timestamp)
			pos = size_t(util_mul_div64(ts - timestamp, sampleRate, 1000000000ULL));
		else
			skip = size_t(util_mul_div64(timestamp - ts, sampleRate, 1000000000ULL));
		if (c->settleFromTs && ts + blockNs / 2 >= c->settleFromTs) {
			c->settleSamples = c->pendingSettle;
			c->stableSamples = 0;
			c->awaitJump = true;
			c->awaitSamples = 0;
			c->settleFromTs = 0;
		}
		const uint64_t jump = c->nextTs > ts ? c->nextTs - ts : ts - c->nextTs;
		if (!c->nextTs || jump > 2000000 || pos || skip) {
			// Heard until the last block and now its audio jumps (libobs moved its time stamp by a
			// block, measured 300 ms after Play): fall from the last sample first, then fade in again.
			if (c->nextTs && c->tail < TailSamples)
				fallToSilence(c);
			c->stableSamples = 0;
			c->declick = 0.0f;
			c->awaitJump = false;
			c->waitSignal = true;
		}
		c->nextTs = ts + blockNs;
		if (pos >= frames || skip >= frames)
			continue;
		const size_t count = frames - pos - skip;

		obs_source_audio_mix child;
		obs_source_get_audio_mix(c->source, &child);
		const float *inL = child.output[0].data[0];
		const float *inR = channels > 1 ? child.output[0].data[1] : inL;
		if (!inL || !inR)
			continue;
		inL += skip;
		inR += skip;

		c->stableSamples += count;
		if (c->awaitJump) {
			c->awaitSamples += count;
			// No jump came (seek to the same spot, or a List's next file continuing the timeline). A List
			// switch: its old audio is held by its time stamps anyway, 0.2 s is enough. A seek / restart:
			// 0.5 s, the stutter libobs makes right after one must be over (0.2 s let clicks through).
			if (c->awaitSamples > size_t(sampleRate) / (c->stampedHold ? 5 : 2))
				c->awaitJump = false;
		}
		const bool settled = !c->awaitJump && c->stableSamples >= c->settleSamples;
		if (settled)
			c->settleSamples = 0; // only right after the hold, not on later gaps
		// A hold that ends at a given time: released with the block that reaches it (by the
		// middle), then the usual short fade-in. (Releasing at the exact sample measured worse:
		// occasional clicks at the join.)
		if (c->holdFromTs && ts + blockNs / 2 >= c->holdFromTs) {
			c->hold = true;
			c->holdFromTs = 0;
		}
		if (c->releaseTs && !c->holdFromTs && ts + blockNs / 2 >= c->releaseTs) {
			c->hold = false;
			c->releaseTs = 0;
		}
		const float clickTarget = (c->hold || !settled) ? 0.0f : 1.0f;

		// Audio on/off fades over the transition time (Auto switches it with the video).
		const float target = c->on ? 1.0f : 0.0f;
		float g = c->gate;
		float k = c->declick;
		bool waitSignal = c->waitSignal;
		size_t zeroRun = c->zeroRun;
		for (size_t i = 0; i < count; i++) {
			if (g < target)
				g = std::min(target, g + step);
			else if (g > target)
				g = std::max(target, g - step);
			// libobs fills gaps in an input's audio with digital silence, keeping its time
			// continuous: audio starting again after it must fade in too, or it clicks.
			const bool zero = inL[i] == 0.0f && inR[i] == 0.0f;
			if (zero && ++zeroRun >= 64) {
				waitSignal = true;
				k = 0.0f;
			} else if (!zero) {
				zeroRun = 0;
			}
			if (waitSignal) {
				if (zero) {
					gains[i] = 0.0f;
					continue;
				}
				waitSignal = false;
			}
			if (k < clickTarget)
				k = std::min(clickTarget, k + declickStep);
			else if (k > clickTarget)
				k = std::max(clickTarget, k - declickStep);
			gains[i] = g * k;
		}
		c->gate = g;
		c->declick = k;
		c->waitSignal = waitSignal;
		c->zeroRun = zeroRun;
		if (c->solo)
			anyInputSolo = true;
		const bool silent = g == 0.0f && target == 0.0f;
		if (silent && !c->solo) {
			c->tail = TailSamples; // nothing heard: nothing to fall from
			continue;
		}

		// Video Call taps that take this input out (its guest's return).
		size_t tapIndex[16];
		size_t tapCount = 0;
		for (size_t t = 0; t < taps.size() && tapCount < 16; t++)
			if (taps[t]->exclude == c->source.Get())
				tapIndex[tapCount++] = t;
		for (size_t i = 0; i < count; i++) {
			float l = inL[i], r = inR[i];
			switch (c->mode) {
			case ChannelMode::MonoLeft:
				r = l;
				break;
			case ChannelMode::MonoRight:
				l = r;
				break;
			case ChannelMode::MonoMix:
				l = r = 0.5f * (l + r);
				break;
			case ChannelMode::Stereo:
				break;
			}
			// Sound that stops dead (libobs padded a missing block with silence): falls from its last
			// sample to 0 over TailSamples instead of stepping there.
			if (inL[i] == 0.0f && inR[i] == 0.0f) {
				if (c->tail < TailSamples) {
					c->tail++;
					const float f = 1.0f - float(c->tail) / float(TailSamples);
					l = c->lastL * f;
					r = c->lastR * f;
				}
			} else {
				c->lastL = l;
				c->lastR = r;
				c->tail = 0;
			}
			c->lastGain = gains[i];

			// Solo is pre-Auto (PFL-like): you can listen to an input before it is on air.
			if (c->solo) {
				phonesBuf(0)[pos + i] += l * k;
				if (channels > 1)
					phonesBuf(1)[pos + i] += r * k;
			}

			const float gl = l * gains[i], gr = r * gains[i];
			for (size_t t = 0; t < tapCount; t++) {
				float *contrib = tapContrib.data() + tapIndex[t] * 2 * frames;
				contrib[pos + i] += gl;
				contrib[frames + pos + i] += gr;
			}
			if (c->noPhones && (c->routing & 1u)) {
				phonesMain[pos + i] += gl;
				if (channels > 1)
					phonesMain[frames + pos + i] += gr;
				anyNoPhones = true;
			}
			for (int m = 0; m < MixCount; m++) {
				if (!(c->routing & (1u << m)) || (m > 0 && !buses[m - 1].enabled))
					continue;
				buf(m, 0)[pos + i] += gl;
				if (channels > 1)
					buf(m, 1)[pos + i] += gr;
			}
		}

		// Surround layouts: extra channels pass straight through the routing.
		for (size_t ch = 2; ch < channels; ch++) {
			const float *in = child.output[0].data[ch];
			if (!in)
				continue;
			in += skip;
			for (int m = 0; m < MixCount; m++) {
				if (!(c->routing & (1u << m)) || (m > 0 && !buses[m - 1].enabled))
					continue;
				float *out = buf(m, ch) + pos;
				for (size_t i = 0; i < count; i++)
					out[i] += in[i] * gains[i];
			}
		}
	}

	// Buses A-G: fader/mute, meters, optional send to Master, solo to headphones.
	bool anyBusSolo = false;
	for (int b = 0; b < BusCount; b++) {
		const Bus &bus = buses[b];
		const size_t mix = size_t(b) + 1;
		if (!bus.enabled) {
			busLevels[b].left = busLevels[b].right = -100.0f;
			continue;
		}
		const float mul = bus.muted ? 0.0f : faderToMul(bus.fader);
		for (size_t ch = 0; ch < channels; ch++) {
			float *p = buf(mix, ch);
			for (size_t i = 0; i < frames; i++)
				p[i] *= mul;
		}
		storePeak(busLevels[b], buf(mix, 0), buf(mix, channels > 1 ? 1 : 0), frames);

		if (bus.toMaster) {
			for (size_t ch = 0; ch < channels; ch++) {
				float *dst = buf(0, ch);
				const float *src = buf(mix, ch);
				for (size_t i = 0; i < frames; i++)
					dst[i] += src[i];
			}
		}
		if (bus.solo && !anyInputSolo) {
			anyBusSolo = true;
			for (size_t ch = 0; ch < channels; ch++) {
				float *dst = phonesBuf(ch);
				const float *src = buf(mix, ch);
				for (size_t i = 0; i < frames; i++)
					dst[i] += src[i];
			}
		}
	}

	// Headphones without the Mute in Headphones inputs: Master minus what they added (before the
	// Master gain, which both then get).
	if (anyNoPhones) {
		for (size_t ch = 0; ch < channels && ch < 2; ch++) {
			float *dst = phonesMain.data() + ch * frames;
			const float *src = buf(0, ch);
			for (size_t i = 0; i < frames; i++)
				dst[i] = src[i] - dst[i];
		}
		for (size_t ch = 2; ch < channels; ch++)
			std::memcpy(phonesMain.data() + ch * frames, buf(0, ch), frames * sizeof(float));
	}

	// Master: fader, mute and (optionally) Fade To Black.
	const float masterMul = masterMute ? 0.0f : faderToMul(master);
	const float ftbTarget = (ftbAudio && ftbOn) ? 0.0f : 1.0f;
	for (size_t i = 0; i < frames; i++) {
		if (ftbGain < ftbTarget)
			ftbGain = std::min(ftbTarget, ftbGain + step);
		else if (ftbGain > ftbTarget)
			ftbGain = std::max(ftbTarget, ftbGain - step);
		const float g = masterMul * ftbGain;
		masterGains[i] = g;
		for (size_t ch = 0; ch < channels; ch++)
			buf(0, ch)[i] *= g;
		if (anyNoPhones)
			for (size_t ch = 0; ch < channels; ch++)
				phonesMain[ch * frames + i] *= g;
	}
	storePeak(masterLevels, buf(0, 0), buf(0, channels > 1 ? 1 : 0), frames);
	captureBlock(buf(0, 0), frames);

	// Physical outputs: Master, Headphones (Master, or only what is soloed) and buses A-G.
	float *planes[MAX_AUDIO_CHANNELS] = {};
	for (size_t ch = 0; ch < channels; ch++)
		planes[ch] = buf(0, ch);
	sendToFeed(MasterOutput, planes, channels, frames, sampleRate, timestamp);

	for (size_t ch = 0; ch < channels; ch++)
		planes[ch] = (anyInputSolo || anyBusSolo) ? phonesBuf(ch)
			     : anyNoPhones                ? phonesMain.data() + ch * frames
							  : buf(0, ch);
	sendToFeed(HeadphonesOutput, planes, channels, frames, sampleRate, timestamp);

	for (int b = 0; b < BusCount; b++) {
		if (!buses[b].enabled)
			continue;
		for (size_t ch = 0; ch < channels; ch++)
			planes[ch] = buf(size_t(b) + 1, ch);
		sendToFeed(FirstBusOutput + b, planes, channels, frames, sampleRate, timestamp);
	}

	if (!taps.empty()) {
		const float *mixes[MixCount * MAX_AUDIO_CHANNELS] = {};
		for (size_t m = 0; m < MixCount; m++)
			for (size_t ch = 0; ch < channels; ch++)
				mixes[m * channels + ch] = buf(m, ch);
		const bool solo = anyInputSolo || anyBusSolo;
		const float *pl = solo ? phonesBuf(0) : phonesMain.data();
		const float *pr = solo ? phonesBuf(channels > 1 ? 1 : 0) : phonesMain.data() + (channels > 1 ? frames : 0);
		renderTaps(mixes, pl, pr, solo, anyNoPhones, channels, frames);
	}

	for (int m = 0; m < MixCount; m++) {
		if (!(mixers & (1u << m)))
			continue;
		for (size_t ch = 0; ch < channels; ch++)
			std::memcpy(audio->output[m].data[ch], buf(m, ch), frames * sizeof(float));
	}

	*tsOut = timestamp;
	return true;
}
