// --selftest: Video Call (docs/25). Runs when this machine has Node.js (for the call server in
// server/) and Chrome or Edge (the guest, headless, on the page's test mode): a guest joins, its
// picture and sound arrive, and the delay is measured from the clock the test page draws.

#include "SelfTest.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "VideoCall.hpp"
#include "VideoCallInternal.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QStandardPaths>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <random>
#include <vector>

namespace {

constexpr int ServerPort = 8097;

QString findServerDir()
{
	const QString env = qEnvironmentVariable("OBSMIX_CALL_SERVER_DIR");
	if (!env.isEmpty())
		return env;
	// The source tree: obs-studio/build_x64/rundir/<config>/bin/64bit -> ../../../../../../server
	QDir dir(QCoreApplication::applicationDirPath());
	for (int i = 0; i < 7; i++) {
		if (QFileInfo::exists(dir.filePath(QStringLiteral("server/server.js"))) &&
		    QFileInfo::exists(dir.filePath(QStringLiteral("server/node_modules/ws"))))
			return dir.filePath(QStringLiteral("server"));
		if (!dir.cdUp())
			break;
	}
	return QString();
}

QString findBrowser()
{
	const QStringList candidates = {
		QStringLiteral("C:/Program Files/Google/Chrome/Application/chrome.exe"),
		QStringLiteral("C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe"),
		QStringLiteral("C:/Program Files/Microsoft/Edge/Application/msedge.exe"),
	};
	for (const QString &c : candidates)
		if (QFileInfo::exists(c))
			return c;
	for (const char *name : {"google-chrome", "chromium", "chromium-browser", "microsoft-edge"})
		if (const QString path = QStandardPaths::findExecutable(QString::fromLatin1(name)); !path.isEmpty())
			return path;
	return QString();
}

// The test page's clock: 32 blocks of 40 px along the top of a 1280x720 picture, white = 1.
bool readClock(const QImage &image, quint32 *value)
{
	if (image.isNull())
		return false;
	quint32 v = 0;
	for (int i = 0; i < 32; i++) {
		const int x = (i * 40 + 20) * image.width() / 1280;
		const int y = 20 * image.height() / 720;
		const int grey = qGray(image.pixel(x, y));
		if (grey > 90 && grey < 165)
			return false; // not a block (no picture yet)
		v = (v << 1) | (grey >= 165 ? 1u : 0u);
	}
	*value = v;
	return true;
}

void stopProcessTree(QProcess *process)
{
	if (!process || process->state() == QProcess::NotRunning)
		return;
#ifdef _WIN32
	// Chrome starts helper processes: stop the whole tree it made, nothing else.
	const int code = QProcess::execute(QStringLiteral("taskkill"), {QStringLiteral("/F"), QStringLiteral("/T"), QStringLiteral("/PID"),
								      QString::number(process->processId())});
	blog(LOG_INFO, "[selftest] video call: stopped process %lld (taskkill %d)", (long long)process->processId(), code);
#else
	process->kill();
#endif
	process->waitForFinished(3000);
}

} // namespace

// The guest's sound through 10 min of an unsteady network (a model: jitter plus bursts of delay,
// some packets lost): one unbroken run of samples for libobs, never stamped before it arrived, and
// few places where silence had to be put in.
void SelfTest::addCallAudioTimelineCheck()
{
	add(0, [this] {
		std::mt19937 random(7);
		std::normal_distribution<double> jitter(0.0, 15.0);
		std::uniform_real_distribution<double> unit(0.0, 1.0);
		VideoCallImpl::AudioTimeline timeline;
		const int64_t ms = 1000000;
		int64_t lastArrival = 0, burst = 0, expected = -1, delaySum = 0;
		int burstLeft = 0, breaks = 0, past = 0, blocks = 0;
		for (int i = 0; i < 30000; i++) {
			if (!burstLeft && unit(random) < 0.002) {
				burst = int64_t((60 + unit(random) * 190) * double(ms));
				burstLeft = 3 + int(unit(random) * 12);
			}
			int64_t delay = 60 * ms + int64_t(std::abs(jitter(random)) * double(ms)) + (burstLeft ? burst : 0);
			if (burstLeft) {
				burstLeft--;
				burst = burst * 4 / 5;
			}
			if (i >= 15000 && i < 15040)
				delay += (15040 - i) * 20 * ms; // the network holds everything for 800 ms, then sends it at once
			const int64_t arrival = std::max(lastArrival, int64_t(1000000000) + int64_t(i) * 20 * ms + delay);
			lastArrival = arrival;
			if (unit(random) < 0.005)
				continue; // lost
			const bool quiet = unit(random) < 0.3;
			VideoCallImpl::AudioTimeline::Place place;
			if (!timeline.place(uint32_t(i) * 960, uint64_t(arrival), 960, quiet, place))
				continue;
			const int64_t start = int64_t(place.timestamp) - int64_t(place.silence) * 1000000000LL / 48000;
			// Unbroken, or a real gap after the sound ran out (libobs moves the sound back over a gap below 70 ms).
			if (expected >= 0 && std::llabs(start - expected) > 1 * ms && !(expected < arrival && start - expected > 70 * ms))
				breaks++;
			if (start < arrival) // the silence too: stamped in the past it delays all of obsMix's sound
				past++;
			expected = int64_t(place.timestamp) + int64_t(place.keep) * 1000000000LL / 48000;
			delaySum += int64_t(place.timestamp) - (1000000000 + int64_t(i) * 20 * ms);
			blocks++;
		}
		const int64_t delayMs = blocks ? delaySum / blocks / ms : -1;
		check(QStringLiteral("video call: som do convidado continuo com rede instavel (modelo, 10 min)"),
		      breaks == 0 && past == 0 && timeline.inserts < 120 && delayMs < 200,
		      QStringLiteral("%1 breaks, %2 stamped before arriving, silence put in %3x, shortened %4x, lost %5 ms, delay %6 ms")
			      .arg(breaks)
			      .arg(past)
			      .arg(timeline.inserts)
			      .arg(timeline.trims)
			      .arg(timeline.lostSamples / 48)
			      .arg(delayMs));
	});
}

void SelfTest::addCallChecks()
{
	addCallAudioTimelineCheck();
	callMusicFile = files.value(0);
	const QString serverDir = findServerDir();
	const QString node = QStandardPaths::findExecutable(QStringLiteral("node"));
	const QString browser = findBrowser();
	if (serverDir.isEmpty() || node.isEmpty() || browser.isEmpty()) {
		blog(LOG_INFO, "[selftest] video call skipped (needs server/ with node_modules, Node.js and Chrome or Edge)");
		return;
	}
	add(0, [this, serverDir, node] {
		callServer = new QProcess(this);
		callServer->setWorkingDirectory(serverDir);
		QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
		env.insert(QStringLiteral("PORT"), QString::number(ServerPort));
		env.insert(QStringLiteral("HOST"), QStringLiteral("127.0.0.1"));
		env.insert(QStringLiteral("ACCESS_KEY"), QStringLiteral("selftest-access-key"));
		callServer->setProcessEnvironment(env);
		callServer->start(node, {QStringLiteral("server.js")});
	});
	add(1500, [this] {
		callInput = engine->addCallInput(QStringLiteral("http://127.0.0.1:%1").arg(ServerPort), QStringLiteral("selftest call"),
						 QStringLiteral("selftest-access-key"));
		// The same server with a wrong key: refused (checked at the end).
		wrongKeyCall = engine->addCallInput(QStringLiteral("http://127.0.0.1:%1").arg(ServerPort), QStringLiteral("selftest wrong key"),
						    QStringLiteral("not-the-key"));
		// The delay is measured first without a return picture (the test guest, a browser without a
		// GPU, slows down decoding one); the return goes on during the call.
		if (callInput)
			engine->setCallSetting(callInput, "call_video_source", 0);
	});
	add(1500, [this, browser] {
		if (!callInput)
			return;
		callProfile = QDir::temp().filePath(QStringLiteral("obsmix-selftest-call"));
		callGuest = new QProcess(this);
		callGuest->start(browser, {QStringLiteral("--headless=new"), QStringLiteral("--user-data-dir=") + callProfile,
					   QStringLiteral("--autoplay-policy=no-user-gesture-required"), QStringLiteral("--no-first-run"),
					   VideoCall::guestLink(callInput->source) + QStringLiteral("?test=1")});
		callLagBefore = engine->frameStats().renderLagged;
	});
	// 8 s of call, then the delay: the clock in the picture against this machine's clock, read
	// 10 times (the median: one read may fall on a frame being replaced).
	add(8000, [this] {
		callDelays.clear();
		for (int i = 0; i < 10; i++)
			QTimer::singleShot(i * 150, this, [this] {
				if (!callInput)
					return;
				const QImage picture = engine->snapshot(callInput->source, 1280, 720);
				const quint32 nowMs = quint32(QDateTime::currentMSecsSinceEpoch() & 0xFFFFFFFFu);
				quint32 shown = 0;
				if (readClock(picture, &shown))
					callDelays.push_back(qint32(nowMs - shown));
			});
	});
	add(1800, [this] {
		const bool connected = callInput && VideoCall::guestConnected(callInput->source);
		const quint64 video = callInput ? VideoCall::videoFrames(callInput->source) : 0;
		const quint64 audio = callInput ? VideoCall::audioFrames(callInput->source) : 0;
		std::vector<int> delays = callDelays;
		std::sort(delays.begin(), delays.end());
		const int delay = delays.empty() ? -1 : delays[delays.size() / 2];
		const uint32_t lagged = engine->frameStats().renderLagged - callLagBefore;
		check(QStringLiteral("video call: convidado chega (imagem e som), atraso medido"),
		      connected && video > 150 && audio > 200 && delay >= 0 && delay < 400 && lagged <= 2,
		      QStringLiteral("connected %1, %2 video / %3 audio frames, delay %4 ms (%5 reads), %6 frame(s) lost")
			      .arg(connected)
			      .arg(video)
			      .arg(audio)
			      .arg(delay)
			      .arg(delays.size())
			      .arg(lagged));
		// Return feed: the guest's own tone goes to Master (audio on), so Master has it - the
		// guest's return (Master minus their voice) must not. The input goes on air (tally).
		if (callInput) {
			engine->audio()->setFollow(callInput->source, false);
			engine->audio()->setOn(callInput->source, true);
			engine->cutDirect(callInput);
			engine->setCallSetting(callInput, "call_video_source", 1); // Output 1, during the call
		}
		// Something else in Master, which the return must carry: a video with sound, playing.
		OBSDataAutoRelease st = obs_data_create();
		obs_data_set_string(st, "local_file", callMusicFile.toUtf8().constData());
		obs_data_set_bool(st, "restart_on_activate", false);
		obs_data_set_bool(st, "close_when_inactive", false);
		callMusic = engine->addInput(InputType::Video, QStringLiteral("selftest call music"), st);
		if (callMusic) {
			engine->audio()->setFollow(callMusic->source, false);
			engine->audio()->setOn(callMusic->source, true);
			engine->togglePlay(callMusic);
		}
	});
	add(4000, [this] {
		const VideoCall::Guest g = callInput ? VideoCall::guest(callInput->source) : VideoCall::Guest{};
		const QJsonObject r = g.report;
		const float masterDb = engine->audio()->masterPeak().left;
		const bool video = r["videoFrames"].toInt() > 30 && r["width"].toInt() == 1280 && r["height"].toInt() == 720;
		const bool audio = r["audioPackets"].toInt() > 50;
		// The guest's tone (a sharp 440 Hz peak, -12 dB) is gone: what is left at 440 Hz is below the
		// music's own loudest frequency.
		const double tone = r["tone440Db"].toDouble(), other = r["otherDb"].toDouble();
		const bool minus = masterDb > -30.0f && other > -60.0 && tone < other;
		check(QStringLiteral("video call: retorno (Output 1 720p e audio sem a propria voz) e tally"),
		      video && audio && minus && r["tally"].toString() == QLatin1String("program"),
		      QStringLiteral("return %1x%2, %3 frames, %4 audio packets; Master %5 dB; in the return: 440 Hz %6 dB, music %8 dB; tally %7")
			      .arg(r["width"].toInt())
			      .arg(r["height"].toInt())
			      .arg(r["videoFrames"].toInt())
			      .arg(r["audioPackets"].toInt())
			      .arg(double(masterDb), 0, 'f', 1)
			      .arg(r["tone440Db"].toDouble(), 0, 'f', 1)
			      .arg(r["tally"].toString())
			      .arg(other, 0, 'f', 1));
		// "Green room" (a bus enabled with no output device): the guest and the video only on
		// Bus A, the guest's return is Bus A - they hear the video, not themself, and nothing is
		// on air (Master). Bus A is put back as it was afterwards.
		AudioEngine *mixer = engine->audio();
		callBusWasEnabled = mixer->bus(0).enabled;
		mixer->setBusEnabled(0, true);
		const uint32_t busA = 1u << 1;
		if (callInput) {
			mixer->setRouting(callInput->source, busA);
			engine->setCallSetting(callInput, "call_audio_source", 1);
		}
		if (callMusic)
			mixer->setRouting(callMusic->source, busA);
	});
	add(4000, [this] {
		const VideoCall::Guest g = callInput ? VideoCall::guest(callInput->source) : VideoCall::Guest{};
		const QJsonObject r = g.report;
		const float masterDb = engine->audio()->masterPeak().left;
		const double tone = r["tone440Db"].toDouble(), other = r["otherDb"].toDouble();
		check(QStringLiteral("video call: sala verde (Bus A ligado sem dispositivo): ouve o video, nao a si, nada no Master"),
		      masterDb < -60.0f && other > -60.0 && tone < other,
		      QStringLiteral("Master %1 dB; in the return (Bus A): 440 Hz %2 dB, video %3 dB")
			      .arg(double(masterDb), 0, 'f', 1)
			      .arg(tone, 0, 'f', 1)
			      .arg(other, 0, 'f', 1));
		engine->audio()->setBusEnabled(0, callBusWasEnabled);
		if (callInput) {
			engine->audio()->setRouting(callInput->source, AudioEngine::MasterBit);
			engine->setCallSetting(callInput, "call_audio_source", 0);
		}
		if (callMusic)
			engine->removeInput(callMusic);
		callMusic = nullptr;
		// The guest mutes themself on their page (the test page does it when asked over the chat).
		if (callInput)
			VideoCall::sendChat(callInput->source, QStringLiteral("selftest:guest-mute"));
	});
	add(1500, [this] {
		// It went into the settings (kept in the project); then the operator changes something else.
		if (callInput) {
			OBSDataAutoRelease s = obs_source_get_settings(callInput->source);
			callGuestMuteKept = !obs_data_get_bool(s, "call_mic");
		}
		if (callInput)
			engine->setCallSetting(callInput, "call_fps", 25);
	});
	add(1500, [this] {
		const VideoCall::Guest g = callInput ? VideoCall::guest(callInput->source) : VideoCall::Guest{};
		const bool stillMuted = g.state.contains("mic") && !g.state["mic"].toBool();
		check(QStringLiteral("video call: mudo do convidado fica (vai para as settings, outra mudanca nao tira)"),
		      callGuestMuteKept && stillMuted,
		      QStringLiteral("in the settings %1, still muted after a frame rate change %2").arg(callGuestMuteKept).arg(stillMuted));
		// Control: the operator turns the guest's microphone back on and hides their own picture.
		if (callInput) {
			engine->setCallSetting(callInput, "call_fps", 30);
			engine->setCallFlag(callInput, "call_mic", true);
			engine->setCallFlag(callInput, "call_self_view", false);
		}
	});
	add(1500, [this] {
		const VideoCall::Guest g = callInput ? VideoCall::guest(callInput->source) : VideoCall::Guest{};
		check(QStringLiteral("video call: operador liga o microfone e esconde a propria imagem do convidado"),
		      g.state["mic"].toBool() && g.state["cam"].toBool() && g.state.contains("selfView") && !g.state["selfView"].toBool(),
		      QStringLiteral("guest state: mic %1, cam %2, own picture %3")
			      .arg(g.state["mic"].toBool())
			      .arg(g.state["cam"].toBool())
			      .arg(g.state["selfView"].toBool()));
		// A lost packet leaves an empty picture: the next ones go on (they froze for seconds).
		if (callInput) {
			callRecoveryBefore = VideoCall::recovery(callInput->source);
			callFramesBefore = VideoCall::videoFrames(callInput->source);
			VideoCall::testEmptyPicture(callInput->source);
		}
	});
	add(1500, [this] {
		const VideoCall::Recovery r = callInput ? VideoCall::recovery(callInput->source) : VideoCall::Recovery{};
		const quint64 pictures = callInput ? VideoCall::videoFrames(callInput->source) - callFramesBefore : 0;
		check(QStringLiteral("video call: quadro vazio (pacote perdido) nao para a imagem"),
		      pictures > 25 && r.decoderReopens == callRecoveryBefore.decoderReopens,
		      QStringLiteral("%1 pictures in the 1.5 s after it, decoder reopened %2")
			      .arg(pictures)
			      .arg(r.decoderReopens - callRecoveryBefore.decoderReopens));
		// The guest's picture stops while the sound goes on (seen on air: keyframes did not help).
		if (callInput) {
			callRecoveryBefore = VideoCall::recovery(callInput->source);
			VideoCall::testBreakPicture(callInput->source);
		}
	});
	// It comes back by itself, without a new connection (the guest would see the return blink).
	add(12000, [this] {
		const VideoCall::Recovery r = callInput ? VideoCall::recovery(callInput->source) : VideoCall::Recovery{};
		const quint64 before = callInput ? VideoCall::videoFrames(callInput->source) : 0;
		QTimer::singleShot(1000, this, [this, r, before] {
			const quint64 after = callInput ? VideoCall::videoFrames(callInput->source) : 0;
			const bool connected = callInput && VideoCall::guestConnected(callInput->source);
			check(QStringLiteral("video call: imagem parada volta sozinha sem reconectar (decoder de novo, pagina reinicia a imagem)"),
			      connected && after > before + 15 && r.decoderReopens > callRecoveryBefore.decoderReopens &&
				      r.senderRestarts > callRecoveryBefore.senderRestarts && r.peerStarts == callRecoveryBefore.peerStarts,
			      QStringLiteral("%1 pictures in 1 s after, decoder reopened %2, page restarts %3, new connections %4")
				      .arg(after - before)
				      .arg(r.decoderReopens - callRecoveryBefore.decoderReopens)
				      .arg(r.senderRestarts - callRecoveryBefore.senderRestarts)
				      .arg(r.peerStarts - callRecoveryBefore.peerStarts));
			stopProcessTree(callGuest);
		});
	});
	// The guest leaves: the input goes black and waits (nothing else is touched).
	add(3500, [this] { // (the guest left 1 s into the step before)
		const bool waiting = callInput && !VideoCall::guestConnected(callInput->source) &&
				     VideoCall::state(callInput->source).contains(QLatin1String("Waiting"));
		check(QStringLiteral("video call: convidado sai, entrada espera o proximo"), waiting,
		      callInput ? VideoCall::state(callInput->source) : QStringLiteral("no input"));
		const QString refused = wrongKeyCall ? VideoCall::state(wrongKeyCall->source) : QStringLiteral("no input");
		check(QStringLiteral("video call: servidor recusa obsMix com chave de acesso errada"),
		      refused.contains(QLatin1String("wrong access key")), refused);
		if (wrongKeyCall)
			engine->removeInput(wrongKeyCall);
		wrongKeyCall = nullptr;
		if (callInput)
			engine->removeInput(callInput);
		callInput = nullptr;
		stopProcessTree(callServer);
		QDir(callProfile).removeRecursively();
	});
}
