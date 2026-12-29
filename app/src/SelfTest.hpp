#pragma once

#include "Ndi.hpp"
#include "Engine.hpp"
#include "VideoCall.hpp"

#include <QElapsedTimer>
#include <QImage>
#include <QObject>
#include <QString>
#include <QJsonObject>
#include <QStringList>

#include <array>
#include <memory>
#include <functional>
#include <vector>

class QProcess;

class Engine;
struct Input;
struct Asset;

// obsmix.exe --selftest <video1> <video2> [photo]
// Repeats, automatically, the measurements behind the live-safety work (docs/09): video opens
// paused, frame-exact seek, click-free transport audio (Master captured and analysed), Mark
// In/Out, and no lost frames while a List switches between videos and big photos on air.
// Writes a PASS/FAIL report to the log and to %APPDATA%/obsMix/obsMix/selftest.txt, then quits
// with exit code 0 (all passed) or 1. Use it after changing the engine or updating OBS.
class SelfTest : public QObject {
	Q_OBJECT

public:
	struct CallPulses; // (SelfTestCall.cpp)
	SelfTest(Engine *engine, const QStringList &files, QObject *parent = nullptr);
	void start();
	// Renders a source (as it shows on Output) into an image, to check what is really drawn.
	static QImage render(obs_source_t *source, uint32_t w, uint32_t h);
	// A short 25 fps video, with transparency: the colour (0xAARRGGBB) of each quarter (0/1, 0/1) of frame n.
	static bool writeTestVideo(const QString &path, int frames, const std::function<uint32_t(int, int, int)> &bgra);
	// Clicks in a capture of the Master (count, and where in seconds).
	static int clickCount(const std::vector<float> &audio, QString *where);

private:
	struct Step {
		int delayMs; // wait before running
		std::function<void()> run;
	};
	void add(int delayMs, std::function<void()> run) { steps.push_back({delayMs, std::move(run)}); }
	void next();
	void check(const QString &name, bool ok, const QString &detail);
	void finish();
	qint64 time(Input *in) const;
	int state(Input *in) const;

	Engine *engine;
	QStringList files;
	std::vector<Step> steps;
	size_t current = 0;
	QStringList report;
	int failures = 0;

	Input *video = nullptr;
	Input *list = nullptr;
	Input *ndiInput = nullptr;
	Input *colour = nullptr;          // format check
	Input *layerBase = nullptr, *layerTop = nullptr; // position / layers check
	Input *title = nullptr;           // title check
	Input *photoList = nullptr, *photoStay = nullptr; // image time in a List
	QString photoPng;
	Input *endList = nullptr, *endVideo = nullptr; // end of the last item / of a clip
	Input *frameBase = nullptr, *frameTop = nullptr; // border sides / outside check
	Input *assetBlank = nullptr, *assetOff = nullptr; // assets check
	Asset *assetImage = nullptr, *assetVideo = nullptr;
	QString assetPng;
	QString titleFile;
	// SRT / NDI output check (sent and received back by the program itself)
	Input *cascadeList = nullptr; // List Mark Out cascade check
	Input *speedVideo = nullptr; // playback speed check
	// Video Call (SelfTestCall.cpp)
	void addCallChecks();
	void addCallAudioTimelineCheck();
	void addCallLinkChecks();
	void measureCallSync(const QString &name, bool unsteady);
	void addTransitionOptionChecks(); // SelfTestInputs.cpp
	void addTitleAnimationChecks();   // SelfTestTitle.cpp
	void addListSwitchChecks();       // SelfTestListSwitch.cpp
	void addListFreezeChecks();       // SelfTestListFreeze.cpp
	void addListMotionChecks();       // SelfTestListMotion.cpp: Next / Previous / jump on air, read on the Program
	Input *motionList = nullptr;
	void startFreezeSampler(Input *input);
	qint64 stopFreezeSampler();
	Input *freezeList = nullptr;
	qint64 restartFrom = 0; // the time of a List before its Restart
	class QTimer *freezeSampler = nullptr;
	QElapsedTimer freezeClock;
	qint64 freezeLongest = 0, freezeRunStart = -1;
	QByteArray freezeLast;
	void addCutToAirChecks();
	void addListTransitionChecks(); // SelfTestListTransition.cpp: Fade / Stinger between items
	void addAudioBufferChecks();    // SelfTestAudioBuffer.cpp: a stalled player and List changes never delay all the sound
	void addTriggerChecks();         // SelfTestShortcuts.cpp (docs/35)
	void addShortcutChecks();
	void addNetClockChecks();        // SelfTestNetClock.cpp: RTSP / OMT clock on simulated cameras
	void addNdiLongChecks();         // SelfTestNdi.cpp: an NDI camera with a fast clock and a stalling network
	void addNdiPhase(const QString &senderName, const Ndi::TestSenderOptions &options, int measureMs,
			 std::function<void(const Ndi::OutputSmoothness &, uint32_t lagged)> judge);        // SelfTestShortcuts.cpp         // SelfTestListSwitch.cpp
	Input *cutInput = nullptr;
	qint64 cutAt = 0;
	uint64_t cutMixStart = 0;
	Input *switchList = nullptr;
	class QTimer *switchSampler = nullptr;
	QElapsedTimer switchClock;
	std::vector<qint64> switchAt;
	int switchBlack = 0, switchFrames = 0;
	qint64 switchFirstBlack = -1, switchLastBlack = -1;
	void addPtzBridgeChecks();        // SelfTestPtzBridge.cpp
	void addPtzChecks();              // SelfTestPtz.cpp
	void addCameraModeChecks();       // SelfTestCamera.cpp
	void addRtspChecks();             // SelfTestRtsp.cpp
	void addSlidesChecks();           // SelfTestSlides.cpp (docs/37)
	void pptxStep(std::shared_ptr<void> state);
	Input *slidesIn = nullptr, *slidesCopy = nullptr;
	int slidesSeen[6] = {};
	uint32_t slidesAddLag = 0;
	QElapsedTimer slidesWait;
	void addRaffleChecks();           // SelfTestRaffle.cpp
	void addRaffleWheelChecks();      // SelfTestRaffle.cpp
	void addDropsAfterFormatChecks(); // SelfTestAssets.cpp
	void addOutputDeviceChangeChecks(); // SelfTestAssets.cpp
	void addChromaControlChecks();   // SelfTestAssets.cpp (docs/18)
	void addListEmptyChecks();       // SelfTestAssets.cpp
	void addVideoEndRestartChecks(); // SelfTestAssets.cpp
	void addWipeChecks();            // SelfTestWipe.cpp (docs/45)
	void addDecodeSizeChecks();      // SelfTestDecodeSize.cpp
	void addListSyncChecks();        // SelfTestListSync.cpp (docs/07)
	void addAssetReloadChecks();     // SelfTestAssets.cpp (docs/17)
	void addCaptionChecks();          // SelfTestCaption.cpp
	void addTransitionChecks();       // SelfTestTransitions.cpp
	void addScriptChecks();           // SelfTestScripts.cpp (docs/40)
	void addRecordOutputChecks();     // SelfTestOutput.cpp: recording Output 4 (docs/21)
	void addClipChecks();             // SelfTestOutput.cpp: a clip beside the recording, scaled (docs/47)
	void addLayoutChecks();
	void addBackgroundChecks();       // SelfTestCaption.cpp: the colour under an input's picture (docs/16)
	void addWindowChecks();           // SelfTestWindows.cpp: the extra windows (docs/13)
	void addFormatChecks();           // SelfTestFormats.cpp: one clip of each video format (docs/41)
	void addSrtAudioChecks();         // SelfTestOutput.cpp: SRT with a bus instead of Master (docs/20)
	void addLinkChecks();             // SelfTestLink.cpp: obsMix Link, an obsMix receiving another (docs/42)
	void addCleanFeedChecks();        // SelfTestOutput.cpp: an output without overlays (docs/21)
	void addOutputInputChecks();      // SelfTestOutput.cpp (docs/39)
	Input *captionIn = nullptr, *captionList = nullptr;
	int captionOnDark = 0, captionTopDark = 0;
	QString captionListFirst;
	Input *wheelIn = nullptr;
	Input *raffleIn = nullptr;
	int raffleIdleDark = 0;
	uint32_t raffleCreateLag = 0;
	bool raffleBackground = false, raffleDrew = false, raffleBusy = false;
	Input *animTitle = nullptr;
	uint32_t animLag = 0;
	int animAlpha[5] = {};
	Input *optionVideo = nullptr, *optionOther = nullptr;
	QProcess *callServer = nullptr;
	QProcess *callGuest = nullptr;
	Input *callInput = nullptr;
	Input *wrongKeyCall = nullptr;
	Input *desktopInput = nullptr;
	Input *offlineInput = nullptr;
	Input *callMusic = nullptr; // return audio check: something else in Master
	QString callMusicFile;
	bool callBusWasEnabled = false;
	bool callGuestMuteKept = false;
	VideoCall::Recovery callRecoveryBefore;
	quint64 callFramesBefore = 0;
	QString callProfile;
	std::vector<int> callDelays;
	VideoCall::Sync callSyncBefore;
	VideoCall::Link callLinkBefore;
	std::shared_ptr<CallPulses> callPulses;
	uint32_t callLagBefore = 0;
	qint64 speedFrom = 0;
	double speedBrightness = 0.0, speedDarkest = 0.0;
	int speedBackwards = 0;
	qint64 speedLast = 0;
	Input *srtIn = nullptr, *ndiBack = nullptr, *ndiView = nullptr, *omtBack = nullptr;
	Input *rtspTcp = nullptr, *rtspUdp = nullptr; // Output 1 pulled back from obsMix's RTSP server
	Input *srtDead = nullptr;          // an SRT caller with nobody listening: must not drop srtIn
	unsigned long long srtFrames = 0;
	NetOutputSettings savedNet;
	uint32_t netLag = 0;
	uint32_t netStartLost = 0; // lost while the outputs' encoders start (reported, not counted)
	// Photos input check
	Input *photosIn = nullptr, *photosCopy = nullptr;
	QString photosDir;
	QJsonObject photosJson;
	uint32_t photosLag = 0;
	QString countdownBefore, countdownAfter; // title countdown check
	QString jsonSource, csvSource; // data source check
	std::array<uint32_t, 4> formatBefore{}; // width, height, fps num, fps den restored after it
	QElapsedTimer ndiClock;
	void waitForNdi();
	uint32_t lagBefore = 0;
};
