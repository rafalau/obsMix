#pragma once

#include <obs.hpp>

#include <QObject>
#include <QString>
#include <QStringList>

#include <array>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

#include "AudioTap.hpp"
#include "DefaultAudioDevice.hpp"
#include "Equalizer.hpp"

// Audio engine on top of libobs.
//
// libobs normally mixes audio along the video tree (a source is heard when its scene is on air).
// obsMix instead has an audio mixer that is independent of video: every input is a channel with
// its own on/off, "Auto" (audio follows video), solo and routing to Master and buses A-G.
// To get that, inputs reach the video tree only through a video-only proxy source, and all
// audio flows through one composite "mixer" source placed on an output channel. That source's
// audio_render does the mix: libobs mix 0 is Master, mixes 1-7 are buses A-G.
class AudioEngine : public QObject {
	Q_OBJECT

public:
	static constexpr int BusCount = 7; // A..G
	static constexpr int MixCount = BusCount + 1;
	static constexpr uint32_t MasterBit = 1u;

	// Physical outputs (Settings → Audio Outputs): each plays on its own sound device.
	static constexpr int MasterOutput = 0;
	static constexpr int HeadphonesOutput = 1;
	static constexpr int FirstBusOutput = 2; // + bus index
	static constexpr int OutputCount = FirstBusOutput + BusCount;
	static constexpr const char *SystemDefaultDevice = "default";

	enum class ChannelMode { Stereo, MonoLeft, MonoRight, MonoMix };

	struct Dsp {
		bool eqOn = false;
		std::array<float, Equalizer::BandCount> eqDb{};
		bool compressorOn = false;
		float compressorRatio = 4.0f;
		float compressorThresholdDb = -18.0f;
		bool gateOn = false;
		float gateThresholdDb = -40.0f;
	};

	struct Bus {
		bool enabled = false;
		QString name;
		float fader = 1.0f; // deflection 0..1
		bool muted = false;
		bool toMaster = false;
		bool solo = false;
	};

	struct Peak {
		std::atomic<float> left{-100.0f};
		std::atomic<float> right{-100.0f};
	};

	explicit AudioEngine(QObject *parent = nullptr);
	~AudioEngine() override;

	static void registerSourceTypes();
	static QString busLetter(int bus) { return QString(QChar('A' + bus)); }
	static float faderToMul(float deflection);
	static float faderToDb(float deflection);

	bool start(uint32_t outputChannel);
	void stop();

	void addInput(obs_source_t *source, bool withAudio = true); // false: picture only, never mixed
	void removeInput(obs_source_t *source);
	bool hasAudio(obs_source_t *source) const;

	// Per input (UI thread)
	uint32_t routing(obs_source_t *source) const;
	void setRouting(obs_source_t *source, uint32_t mask);
	void toggleRoute(obs_source_t *source, uint32_t bit);
	// Audio on/off (the "Audio" button). With Auto (follow) on, it is switched on when the
	// input goes on air and off when it leaves (audio follows video).
	bool isOn(obs_source_t *source) const;
	void setOn(obs_source_t *source, bool on);
	bool follow(obs_source_t *source) const;
	void setFollow(obs_source_t *source, bool on);
	bool solo(obs_source_t *source) const;
	void setSolo(obs_source_t *source, bool on);
	ChannelMode channelMode(obs_source_t *source) const;
	void setChannelMode(obs_source_t *source, ChannelMode mode);
	// "Mute in Headphones": the input goes to Master (and buses) but not to the Headphones
	// mix (e.g. the operator's own microphone). Solo still lets it be heard there.
	bool muteInHeadphones(obs_source_t *source) const;
	void setMuteInHeadphones(obs_source_t *source, bool mute);
	float fader(obs_source_t *source) const;
	void setFader(obs_source_t *source, float deflection);
	float gainDb(obs_source_t *source) const;
	void setGainDb(obs_source_t *source, float db);
	bool pad(obs_source_t *source) const;
	void setPad(obs_source_t *source, bool on);
	int delayMs(obs_source_t *source) const;
	void setDelayMs(obs_source_t *source, int ms);
	bool visibleInMixer(obs_source_t *source) const;
	void setVisibleInMixer(obs_source_t *source, bool visible);
	Dsp dsp(obs_source_t *source) const;
	void setDsp(obs_source_t *source, const Dsp &dsp);

	// Which inputs are on air (Output or an Overlay), for "Auto" channels.
	void setOnAir(const std::vector<obs_source_t *> &sources, int rampMs);
	void setFadeToBlack(bool on, int rampMs);

	// Media transport without clicks: hold(true) fades the input out in a few ms (call it, wait
	// HoldFadeMs, then pause/seek); hold(false) lets it back in with a short fade once its audio
	// has run without jumps for settleMs (hides the stutter right after a seek or restart).
	// The release goes by the audio's own time, not by when the mixer gets it: libobs's audio
	// buffering (up to ~1 s with a bad NDI source) delays everything the mixer hears, so the input
	// comes back no earlier than its audio stamped settleMs after the release - what it had
	// buffered from before (a List's previous video) stays silent. The hold starts at once, except
	// with byStamp (a List switching to another file): then it starts with the audio stamped from
	// the call on, and the old file plays to the switch. Not for a seek: libobs drops the input's
	// buffered audio at a seek, which only a hold at once hides.
	static constexpr int HoldFadeMs = 25;
	static constexpr size_t TailSamples = 48; // 1 ms: sound that stops dead falls to 0 over this (Channel::lastL)

	// Self-test: records the Master output (left channel, mixer sample rate) into memory reserved
	// up front, so the audio thread never allocates.
	void startCapture(int seconds);
	std::vector<float> stopCapture();

	// Video Call returns (docs/25): a mix (AudioTap::Mix) without `exclude`'s own audio - the guest
	// never hears themself (auto mix-minus). Read from another thread through the tap.
	std::shared_ptr<AudioTap> addTap(obs_source_t *exclude, int mix);
	void removeTap(const std::shared_ptr<AudioTap> &tap);
	void setTapMix(const std::shared_ptr<AudioTap> &tap, int mix);
	void holdInput(obs_source_t *source, bool hold, int settleMs = 0, bool byStamp = false);
	// Ends a hold exactly where the audio reaches `ts` (system clock, ns), with the short fade-in:
	// what the input still had buffered from before stays silent (a List's next file, opened
	// ahead, takes over at `ts`; the old file's last buffered samples never sound).
	void releaseInputAt(obs_source_t *source, uint64_t ts);
	// The audio time the mixer is at (the block it mixes next; libobs's mix clock, which runs
	// behind the system clock by libobs's audio buffering). A sound that must start "now" is
	// timed from here, not from the system clock.
	uint64_t mixNow() const;
	// How far the mix runs behind the system clock: libobs's audio buffering (+ one block).
	uint64_t bufferingNs() const;

	// Master, buses and headphones
	Bus bus(int index) const;
	void setBusEnabled(int index, bool enabled);
	void setBusName(int index, const QString &name);
	void setBusFader(int index, float deflection);
	void setBusMuted(int index, bool muted);
	void setBusToMaster(int index, bool on);
	void setBusSolo(int index, bool on);
	QString busLabel(int index) const;
	float masterFader() const;
	void setMasterFader(float deflection);
	bool masterMuted() const;
	void setMasterMuted(bool muted);
	float headphonesVolume() const;
	void setHeadphonesVolume(float deflection);
	bool anySolo() const;

	const Peak &masterPeak() const { return masterLevels; }
	const Peak &busPeak(int index) const { return busLevels[index]; }

	// Settings → Audio / Audio Outputs
	bool showAllBusButtons() const { return showAllBuses; }
	void setShowAllBusButtons(bool on);
	bool autoMixDefault() const { return autoMixNew; }
	void setAutoMixDefault(bool on);
	uint32_t defaultRouting() const { return defaultRoute; }
	void setDefaultRouting(uint32_t mask);
	// --selftest only (not saved): new inputs heard at once on these buses, so the tests have sound.
	void setTestNewInputs(bool on, uint32_t routing) { testNewOn = on; testNewRoute = routing; testNew = true; }
	void clearTestNewInputs() { testNew = false; }
	bool ftbIncludesAudio() const { return ftbAudio; }
	void setFtbIncludesAudio(bool on);
	// Device id per output: "" = none, "default" = system default, otherwise a device id.
	QString outputDevice(int output) const { return deviceIds[output]; }
	void setOutputDevice(int output, const QString &id);
	QString outputName(int output) const;
	static QStringList outputDevices(QStringList *ids);

signals:
	void configChanged(); // buses enabled/renamed, routing, solo... strips refresh
	void inputVisibilityChanged();

private:
	struct Channel {
		OBSSource source;
		bool audio = false;
		// Shared with the audio thread (guarded by mutex)
		uint32_t routing = MasterBit;
		bool on = true;
		bool follow = true;
		bool solo = false;
		bool onAir = false;
		ChannelMode mode = ChannelMode::Stereo;
		bool noPhones = false; // Mute in Headphones
		float gate = 0.0f; // current on/off ramp value, audio thread only
		bool hold = false;          // transport hold (pause/seek in progress)
		size_t settleSamples = 0;   // after a hold: stable audio needed before fading back in
		uint64_t releaseTs = 0;     // a hold that ends at this audio time (releaseInputAt, holdInput)
		uint64_t holdFromTs = 0;    // a hold that starts at this audio time (holdInput(true))
		uint64_t settleFromTs = 0;  // settling (pendingSettle samples) starts at this audio time
		size_t pendingSettle = 0;
		bool stampedHold = false;   // the last hold was byStamp (a List switch): shorter wait for the jump
		// audio thread only
		float declick = 0.0f;       // short fade on transport changes and audio gaps
		size_t stableSamples = 0;   // audio without timestamp jumps since the last gap
		bool awaitJump = false;     // after a seek/restart: the old audio may still be arriving
		size_t awaitSamples = 0;
		bool waitSignal = false;    // after a gap: fade in from the first real sample (libobs pads with zeros)
		size_t zeroRun = 0;         // consecutive digital-silence samples
		// The input's last sample (after its channel mode) and gain: when its audio stops dead in the middle
		// (a block libobs did not deliver, or padded with silence), it falls from there to 0 over
		// TailSamples instead of in one sample (a click; measured 300 ms after Play on Linux).
		float lastL = 0.0f, lastR = 0.0f, lastGain = 0.0f;
		size_t tail = 0;            // samples of that fall already played (TailSamples = done)
		uint64_t nextTs = 0;        // where the next block should start; 0 = had no audio
		// UI thread only
		float fader = 1.0f;
		float gainDb = 0.0f;
		bool pad = false;
		int delayMs = 0;
		bool visible = true;
		Dsp dsp;
		OBSSourceAutoRelease eqFilter;
		OBSSourceAutoRelease compressorFilter;
		OBSSourceAutoRelease gateFilter;
	};

	Channel *find(obs_source_t *source) const;
	void applyVolume(Channel &c);
	void applyDsp(Channel &c);
	void loadSettings();
	void saveSettings() const;
	void applyOutputDevice(int output);
	void followDefaultDevice(); // the system default changed: reopen the outputs set to "default"
	void sendToFeed(int output, float *const *planes, size_t channels, size_t frames, size_t sampleRate,
			uint64_t timestamp);

	static bool mixerAudioRender(void *data, uint64_t *tsOut, obs_source_audio_mix *audio, uint32_t mixers,
				     size_t channels, size_t sampleRate);
	static void mixerEnumSources(void *data, obs_source_enum_proc_t callback, void *param);
	static void keepMixAlive(void *param, size_t mix, audio_data *data);
	bool render(uint64_t *tsOut, obs_source_audio_mix *audio, uint32_t mixers, size_t channels, size_t sampleRate);

	mutable std::mutex mutex;
	std::map<obs_source_t *, std::unique_ptr<Channel>> channelMap;
	std::vector<Channel *> renderList;

	std::array<Bus, BusCount> buses;
	float master = 1.0f;
	bool masterMute = false;
	float headphones = 1.0f;
	int rampMs = 500;
	bool ftbOn = false;
	float ftbGain = 1.0f; // audio thread
	uint64_t outTs = 0;   // audio thread: steady output clock (one block per audio tick)
	std::atomic<uint64_t> mixClock{0};   // the last block's time (mixNow)
	std::atomic<uint64_t> mixBlockNs{0};
	std::vector<float> capture; // self-test capture of Master (guarded by mutex)
	size_t captureLen = 0;
	bool capturing = false;
	void captureBlock(const float *samples, size_t frames);

	std::array<Peak, BusCount> busLevels;
	Peak masterLevels;

	bool showAllBuses = false;
	// A new input starts silent: Audio off, no Auto and (by default) on no bus - nothing new is ever
	// heard on air until the operator turns it on.
	bool autoMixNew = false;
	uint32_t defaultRoute = 0;
	bool testNew = false, testNewOn = false;
	uint32_t testNewRoute = 0;
	bool ftbAudio = false;
	std::array<QString, OutputCount> deviceIds;
	std::array<bool, OutputCount> outputLive{}; // has a device (audio thread reads under mutex)

	OBSSourceAutoRelease mixerSource;
	std::array<OBSSourceAutoRelease, OutputCount> feeds;
	// Reopening devices (libobs monitors) happens off the UI thread; one at a time.
	std::mutex deviceMutex;
	std::thread reopenThread;
	std::unique_ptr<DefaultAudioDevice> defaultWatch;
	class QTimer *defaultSettle = nullptr;
	uint32_t channel = 0;
	bool running = false;

	// Audio-thread scratch buffers
	std::vector<float> work;   // MixCount * channels * frames
	std::vector<float> phones; // channels * frames
	std::vector<float> phonesMain; // Master without the Mute in Headphones inputs (channels * frames)
	std::vector<float> gains;  // frames
	// Video Call returns: the taps (guarded by mutex), what each excluded input added this block
	// (2 * frames per tap) and the Master gain per sample (for the mix-minus).
	std::vector<std::shared_ptr<AudioTap>> taps;
	std::vector<float> tapContrib;
	std::vector<float> masterGains;
	std::vector<float> tapOut; // 2 * frames
	void renderTaps(const float *const *mixes, const float *phonesL, const float *phonesR, bool useSolo,
			bool useNoPhones, size_t channels, size_t frames);
};
