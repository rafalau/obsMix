// Video Call figures, once a second on the control thread (docs/25): how the connection is doing (Call
// Manager, the guest's bitrate) and the guest's picture that stopped. See VideoCallInternal.hpp.

#include "VideoCallInternal.hpp"

#include <algorithm>
#include <cstdio>

namespace VideoCallImpl {

void Call::updateHealth(int videoKbps, int audioKbps, int fps, double seconds, bool camOn)
{
	using Health = VideoCall::Health;
	const std::array<uint64_t, 4> now{link->expected, link->missed, link->lost, sentBytes};
	std::array<uint64_t, 4> d{};
	for (size_t i = 0; i < d.size(); i++)
		d[i] = now[i] - lastLink[i];
	lastLink = now;
	const int queueMs = queue.update(link->minDelay.exchange(INT64_MAX));
	if (!guestConnected) {
		std::lock_guard<std::mutex> lock(mutex);
		std::vector<Health::Second> history = std::move(health.history);
		health = {};
		health.history = std::move(history); // what came before a drop stays in sight
		return;
	}
	Health h;
	h.width = videoWidth;
	h.height = videoHeight;
	h.fps = fps;
	h.videoKbps = videoKbps;
	h.audioKbps = audioKbps;
	h.sentKbps = int(double(d[3]) * 8 / 1000 / seconds);
	h.roundTripMs = returnReport->roundTripMs;
	h.returnLossPercent = returnReport->lossPermille < 0 ? -1.0 : returnReport->lossPermille / 10.0;
	h.missedPercent = d[0] ? std::min(100.0, 100.0 * double(d[1]) / double(d[0])) : 0.0;
	h.lostPercent = d[0] ? std::min(100.0, 100.0 * double(d[2]) / double(d[0])) : 0.0;
	h.queueMs = queueMs;
	rtc::Candidate local, remote;
	if (pc && pc->getSelectedCandidatePair(&local, &remote))
		h.route = local.type() == rtc::Candidate::Type::Relayed || remote.type() == rtc::Candidate::Type::Relayed
				  ? QStringLiteral("Via server")
				  : QStringLiteral("Direct");
	const bool nothing = videoKbps == 0 && audioKbps == 0;
	if (nothing || (camOn && fps < 5) || h.missedPercent > 5 || queueMs > 300)
		h.level = Health::Bad;
	else if (h.missedPercent > 1 || h.lostPercent > 0 || queueMs > 100 || h.roundTripMs > 400)
		h.level = Health::Fair;
	else
		h.level = Health::Good;
	{
		std::lock_guard<std::mutex> lock(mutex);
		const int limit = guestConfig.value(QStringLiteral("kbps")).toInt(0);
		h.allowedKbps = rate.update(h.missedPercent, queueMs, videoKbps, limit > 0 ? limit : GuestMaxKbps);
		h.history = std::move(health.history);
		h.history.push_back({videoKbps + audioKbps, h.sentKbps, fps, h.level});
		if (h.history.size() > 120)
			h.history.erase(h.history.begin());
		health = h;
	}
	// The bad seconds one by one in the log (30 in a row at most): what a freeze on air was.
	if (h.level != Health::Bad) {
		badSecondsLogged = 0;
	} else if (badSecondsLogged++ < 30) {
		blog(LOG_INFO,
		     "[obsMix Call] '%s': bad connection: picture %d kbps %d fps, sound %d kbps, sent %d kbps, round trip %d ms, "
		     "missed %.1f %%, given up %.1f %%, piling up %d ms, guest may send %d kbps, %s",
		     obs_source_get_name(source), videoKbps, fps, audioKbps, h.sentKbps, h.roundTripMs, h.missedPercent, h.lostPercent,
		     queueMs, h.allowedKbps, h.route.toUtf8().constData());
	}
}

void Call::updateStats()
{
	const uint64_t t = now();
	const double seconds = lastStats ? double(t - lastStats) / 1e9 : 1.0;
	lastStats = t;
	auto &prev = lastCounts;
	const quint64 vb = videoBytes, ab = audioBytes, vf = videoFrames, af = audioFrames;
	std::string video, audio;
	const int videoKbps = int(double(vb - prev[0]) * 8 / 1000 / seconds), fps = int(double(vf - prev[2]) / seconds + 0.5);
	const int audioKbps = int(double(ab - prev[1]) * 8 / 1000 / seconds);
	if (guestConnected) {
		char text[96];
		snprintf(text, sizeof(text), "%dx%d %d kbps %d fps", int(videoWidth), int(videoHeight),
			 videoKbps, fps);
		video = text;
		snprintf(text, sizeof(text), "48000 Hz %d kbps", audioKbps);
		audio = text;
	}
	// Picture stuck while the sound goes on (the guest's camera still on): ask for a fresh picture,
	// and if none comes, connect to the guest again.
	bool camOn = true;
	{
		std::lock_guard<std::mutex> lock(mutex);
		camOn = guestConfig.value(QStringLiteral("cam")).toBool(true);
	}
	updateHealth(videoKbps, audioKbps, fps, seconds, camOn);
	bool autoOn = false;
	{
		std::lock_guard<std::mutex> lock(mutex);
		autoOn = autoReconnect;
	}
	const bool stalled = guestConnected && camOn && af > prev[3] && vf == prev[2];
	if (stalled) { // what goes on while the picture is stopped (diagnostics)
		blog(LOG_INFO,
		     "[obsMix Call] '%s': picture stopped: %llu video packets in, %llu decoder errors, wantKeyframe %d, "
		     "keyframe asks %llu (%llu sent), %llu frames decoded, decoder reopened %llu, sender restarts %llu; RTP %llu, lost %llu, "
		     "padded %llu (padding only %llu), other type %llu, broken %llu",
		     obs_source_get_name(source), (unsigned long long)videoPackets.load(), (unsigned long long)decodeErrors.load(),
		     int(wantKeyframe.load()), (unsigned long long)keyframeAsks.load(), (unsigned long long)keyframeAsksSent.load(),
		     (unsigned long long)vf, (unsigned long long)decoderResets.load(), (unsigned long long)senderRestarts.load(),
		     (unsigned long long)videoRtp->packets.load(),
		     (unsigned long long)videoRtp->lost.load(), (unsigned long long)videoRtp->padded.load(),
		     (unsigned long long)videoRtp->paddingOnly.load(), (unsigned long long)videoRtp->otherType.load(),
		     (unsigned long long)videoRtp->broken.load());
	}
	prev = {vb, ab, vf, af};
	if (guestConnected && t - lastRtpLog >= RtpLogIntervalNs) { // how the guest's network is doing (log)
		lastRtpLog = t;
		blog(LOG_INFO,
		     "[obsMix Call] '%s': video RTP %llu, lost %llu, padded %llu (padding only %llu), other type %llu, "
		     "broken %llu; %llu pictures, %llu empty, %llu decoder errors, keyframe asks %llu; sound: late (silence put in) %llu, "
		     "shortened %llu, lost %llu ms, lengthened for the picture %llu; pictures with their sound %llu (late %llu), "
		     "picture delay %d ms; video packets missed %llu, came when asked again %llu, given up %llu, skipped until a keyframe %llu",
		     obs_source_get_name(source), (unsigned long long)videoRtp->packets.load(), (unsigned long long)videoRtp->lost.load(),
		     (unsigned long long)videoRtp->padded.load(), (unsigned long long)videoRtp->paddingOnly.load(),
		     (unsigned long long)videoRtp->otherType.load(), (unsigned long long)videoRtp->broken.load(),
		     (unsigned long long)vf, (unsigned long long)emptyPictures.load(), (unsigned long long)decodeErrors.load(),
		     (unsigned long long)keyframeAsks.load(),
		     (unsigned long long)audioInserts.load(), (unsigned long long)audioTrims.load(),
		     (unsigned long long)(audioLostSamples.load() / 48), (unsigned long long)audioGrows.load(),
		     (unsigned long long)picturesSynced.load(), (unsigned long long)picturesLate.load(), pictureNeedMs.load(),
		     (unsigned long long)link->missed.load(), (unsigned long long)link->recovered.load(),
		     (unsigned long long)link->lost.load(), (unsigned long long)link->skipped.load());
	}
	if (!stalled) {
		if (stallReported) { // the picture came back by itself
			blog(LOG_INFO, "[obsMix Call] '%s': %s's picture is back", obs_source_get_name(source), guestName.c_str());
			setState(guestName + " - connected");
		}
		stallReported = false;
		videoStalledSince = 0;
		decoderResetThisStall = false;
	} else if (!videoStalledSince) {
		videoStalledSince = t;
		errorLogBudget = 5; // the first refusals of this stall go to the log in detail
	} else if (t - videoStalledSince >= StallDecoderResetNs && !decoderResetThisStall) {
		// Keyframes did not help: a decoder stuck on something it was given. A fresh one costs
		// nothing and the guest sees nothing (the connection and the return stay as they are).
		blog(LOG_WARNING, "[obsMix Call] '%s': %s's picture stopped: opening the decoder again",
		     obs_source_get_name(source), guestName.c_str());
		decoderResetThisStall = true;
		decoderResets++;
		errorLogBudget = 5;
		resetVideoDecoder = true; // the sound goes on untouched
		wantKeyframe = true;
	} else if (t - videoStalledSince >= StallSenderRestartNs && t - lastSenderRestart >= SenderRestartIntervalNs &&
		   control && control->isOpen()) {
		// Still nothing: the guest's browser restarts sending its picture (its page shows nothing of it).
		blog(LOG_WARNING, "[obsMix Call] '%s': %s's picture stopped: asking the guest page to restart its picture",
		     obs_source_get_name(source), guestName.c_str());
		lastSenderRestart = t;
		senderRestarts++;
		errorLogBudget = 5;
		sendControl(QJsonObject{{QStringLiteral("t"), QStringLiteral("restartVideo")}});
		wantKeyframe = true;
	} else if (t - videoStalledSince >= StallReconnectNs && autoOn) {
		blog(LOG_WARNING, "[obsMix Call] '%s': %s's picture stopped (sound still coming): connecting again",
		     obs_source_get_name(source), guestName.c_str());
		videoStalledSince = 0;
		stallReported = false;
		dropPeer(false);
		startPeer();
		return;
	} else if (t - videoStalledSince >= StallReconnectNs && !stallReported) {
		// Automatic reconnection off: the operator decides (Reset in the input's menu).
		blog(LOG_WARNING, "[obsMix Call] '%s': %s's picture stopped (sound still coming); Reset connects again",
		     obs_source_get_name(source), guestName.c_str());
		setState(guestName + " - picture stopped (Reset to connect again)");
		stallReported = true;
	} else if (t - videoStalledSince >= StallKeyframeNs) {
		wantKeyframe = true;
	}
	std::lock_guard<std::mutex> lock(mutex);
	videoStats = video;
	audioStats = audio;
}

} // namespace VideoCallImpl
