// Video Call input (docs/25): the call logic on the control thread and the public API.
// See VideoCall.hpp and VideoCallInternal.hpp.

#include "VideoCallInternal.hpp"

#include <util/platform.h>
#include <util/threading.h>

#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QThread>
#include <QTimer>
#include <QSettings>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cstdio>

namespace VideoCallImpl {

Call::~Call()
{
	delete context;
}

void Call::post(std::function<void(Call *)> f)
{
	std::weak_ptr<Call> weak = weak_from_this();
	QMetaObject::invokeMethod(
		context,
		[weak, f = std::move(f)] {
			if (auto c = weak.lock(); c && !c->stop)
				f(c.get());
		},
		Qt::QueuedConnection);
}

void Call::setState(const std::string &text)
{
	std::lock_guard<std::mutex> lock(mutex);
	if (stateText != text) {
		stateText = text;
		blog(LOG_INFO, "[obsMix Call] '%s': %s", obs_source_get_name(source), text.c_str());
	}
}

namespace {

// The server's ICE list ({urls, username?, credential?}, as a browser takes it) for libdatachannel.
// TURN over UDP only (what libjuice speaks); TCP / TLS entries are for browsers.
std::vector<rtc::IceServer> parseIceServers(const QJsonArray &list)
{
	std::vector<rtc::IceServer> servers;
	for (const QJsonValue &v : list) {
		const QJsonObject o = v.toObject();
		QStringList urls;
		if (o["urls"].isArray()) {
			for (const QJsonValue &u : o["urls"].toArray())
				urls << u.toString();
		} else {
			urls << o["urls"].toString();
		}
		const std::string user = o["username"].toString().toStdString();
		const std::string password = o["credential"].toString().toStdString();
		for (const QString &url : urls) {
			// stun:host[:port] / turn:host[:port][?transport=udp|tcp]
			const qsizetype colon = url.indexOf(QLatin1Char(':'));
			if (colon < 0)
				continue;
			const QString scheme = url.left(colon);
			QString rest = url.mid(colon + 1);
			QString transport = QStringLiteral("udp");
			if (const qsizetype q = rest.indexOf(QLatin1Char('?')); q >= 0) {
				const QUrlQuery query(rest.mid(q + 1));
				if (query.hasQueryItem(QStringLiteral("transport")))
					transport = query.queryItemValue(QStringLiteral("transport"));
				rest = rest.left(q);
			}
			const qsizetype portAt = rest.lastIndexOf(QLatin1Char(':'));
			const std::string host = (portAt >= 0 ? rest.left(portAt) : rest).toStdString();
			const uint16_t port = uint16_t(portAt >= 0 ? rest.mid(portAt + 1).toUShort() : 3478);
			if (host.empty() || !port)
				continue;
			try {
				if (scheme == QLatin1String("stun"))
					servers.emplace_back(host, port);
				else if (scheme == QLatin1String("turn") && transport == QLatin1String("udp") && !user.empty())
					servers.emplace_back(host, port, user, password, rtc::IceServer::RelayType::TurnUdp);
			} catch (const std::exception &) {
			}
		}
	}
	return servers;
}

uint32_t randomSsrc()
{
	return QRandomGenerator::system()->bounded(1u, 0x7FFFFFFFu);
}

} // namespace

// ---------------------------------------------------------------------------
// Control thread: the call server

QUrl Call::endpoint(const char *path) const
{
	QString base = QString::fromStdString(server).trimmed();
	while (base.endsWith(QLatin1Char('/')))
		base.chop(1);
	return QUrl(base + QLatin1String(path));
}

void Call::start()
{
	os_set_thread_name("obsmix-call");
	net = new QNetworkAccessManager(context);
	tick = new QTimer(context);
	QObject::connect(tick, &QTimer::timeout, context, [this] { onTick(); });
	tick->start(100);
}

void Call::shutdown()
{
	dropPeer(false);
	disconnectServer();
	delete tick;
	tick = nullptr;
	delete net;
	net = nullptr;
}

void Call::onTick()
{
	bool changed = false, configured = false;
	{
		std::lock_guard<std::mutex> lock(mutex);
		changed = settingsChanged;
		settingsChanged = false;
		configured = !server.empty() && !room.empty() && !key.empty();
	}
	if (changed) {
		dropPeer(false);
		waiting.clear();
		guestId.clear();
		disconnectServer();
		reconnectAt = 0;
	}
	if (!events && configured && now() >= reconnectAt)
		connectServer();
	if (events && now() - lastServerData > ServerSilenceNs) {
		blog(LOG_WARNING, "[obsMix Call] '%s': the call server went silent", obs_source_get_name(source));
		events->abort(); // -> onServerLost
	}
	if (!pc && !guestId.empty() && retryPeerAt && now() >= retryPeerAt)
		startPeer();
	// ICE can hang for a minute before it gives up: a fresh offer is quicker.
	if (pc && connectDeadline && now() >= connectDeadline) {
		blog(LOG_WARNING, "[obsMix Call] '%s': %s not connected after %d s, trying again", obs_source_get_name(source),
		     guestName.c_str(), int(ConnectTimeoutNs / 1000000000));
		dropPeer(false);
		startPeer();
	}
	if (videoTrack && wantKeyframe && now() - lastKeyframeAsk > KeyframeIntervalNs) {
		lastKeyframeAsk = now();
		keyframeAsks++;
		if (videoTrack->isOpen() && videoTrack->requestKeyframe())
			keyframeAsksSent++;
	}
	if (now() - lastStats >= 1000000000ULL) {
		updateStats();
		// Tell the guest's browser every second how much we can take (REMB). Without it, a moment of
		// packet loss (a busy second here) can bring its estimate so low that it pauses the camera
		// for us (its own preview goes on) and, getting no feedback for a stream it no longer sends,
		// never brings it back: the picture stopped while the sound went on.
		if (videoTrack && videoTrack->isOpen()) {
			int kbps = 0;
			{
				std::lock_guard<std::mutex> lock(mutex);
				kbps = guestConfig.value(QStringLiteral("kbps")).toInt(0);
			}
			videoTrack->requestBitrate(unsigned(kbps > 0 ? kbps : GuestMaxKbps) * 1000u);
		}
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
	if (guestConnected) {
		char text[96];
		snprintf(text, sizeof(text), "%dx%d %d kbps %d fps", int(videoWidth), int(videoHeight),
			 int(double(vb - prev[0]) * 8 / 1000 / seconds), int(double(vf - prev[2]) / seconds + 0.5));
		video = text;
		snprintf(text, sizeof(text), "48000 Hz %d kbps", int(double(ab - prev[1]) * 8 / 1000 / seconds));
		audio = text;
	}
	// Picture stuck while the sound goes on (the guest's camera still on): ask for a fresh picture,
	// and if none comes, connect to the guest again.
	bool camOn = true;
	{
		std::lock_guard<std::mutex> lock(mutex);
		camOn = guestConfig.value(QStringLiteral("cam")).toBool(true);
	}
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
		     "picture delay %d ms",
		     obs_source_get_name(source), (unsigned long long)videoRtp->packets.load(), (unsigned long long)videoRtp->lost.load(),
		     (unsigned long long)videoRtp->padded.load(), (unsigned long long)videoRtp->paddingOnly.load(),
		     (unsigned long long)videoRtp->otherType.load(), (unsigned long long)videoRtp->broken.load(),
		     (unsigned long long)vf, (unsigned long long)emptyPictures.load(), (unsigned long long)decodeErrors.load(),
		     (unsigned long long)keyframeAsks.load(),
		     (unsigned long long)audioInserts.load(), (unsigned long long)audioTrims.load(),
		     (unsigned long long)(audioLostSamples.load() / 48), (unsigned long long)audioGrows.load(),
		     (unsigned long long)picturesSynced.load(), (unsigned long long)picturesLate.load(), pictureNeedMs.load());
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

void Call::connectServer()
{
	QUrl url = endpoint("/host/events");
	QUrlQuery query;
	{
		std::lock_guard<std::mutex> lock(mutex);
		query.addQueryItem(QStringLiteral("room"), QString::fromStdString(room));
		query.addQueryItem(QStringLiteral("key"), QString::fromStdString(key));
	}
	url.setQuery(query);
	QNetworkRequest request(url);
	request.setRawHeader("Accept", "text/event-stream");
	{
		std::lock_guard<std::mutex> lock(mutex);
		request.setRawHeader("X-Access-Key", QByteArray::fromStdString(access));
	}
	request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
	setState("Connecting to the call server");
	eventBuffer.clear();
	lastServerData = now();
	events = net->get(request);
	QNetworkReply *reply = events;
	QObject::connect(reply, &QNetworkReply::readyRead, context, [this, reply] {
		if (reply == events)
			onServerData();
	});
	QObject::connect(reply, &QNetworkReply::finished, context, [this, reply] {
		reply->deleteLater();
		if (reply != events)
			return;
		const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
		if (reply->error() != QNetworkReply::NoError && reply->error() != QNetworkReply::OperationCanceledError)
			blog(LOG_WARNING, "[obsMix Call] '%s': call server: %s", obs_source_get_name(source),
			     reply->errorString().toUtf8().constData());
		events = nullptr;
		onServerLost(status == 401   ? "Call server: wrong access key (Add Input > Video Call)"
			     : status == 403 ? "Call server: this room belongs to another obsMix"
					     : nullptr);
	});
}

void Call::disconnectServer()
{
	if (events) {
		QNetworkReply *reply = events;
		events = nullptr; // its finished signal is ignored
		reply->abort();
	}
	hosting = false;
	outbox = QJsonArray();
}

void Call::onServerData()
{
	lastServerData = now();
	eventBuffer += events->readAll();
	// Server-Sent Events: blocks separated by a blank line; "data: <json>" lines, ":" comments.
	for (qsizetype end; (end = eventBuffer.indexOf("\n\n")) >= 0;) {
		const QByteArray block = eventBuffer.left(end);
		eventBuffer.remove(0, end + 2);
		for (const QByteArray &line : block.split('\n'))
			if (line.startsWith("data:"))
				handleMessage(QJsonDocument::fromJson(line.mid(5).trimmed()).object());
	}
}

void Call::onServerLost(const char *why)
{
	// The guests' own connections may well survive; the server sends them again on reconnect.
	dropPeer(false);
	waiting.clear();
	guestId.clear();
	hosting = false;
	outbox = QJsonArray();
	reconnectAt = now() + ReconnectDelayNs;
	setState(why ? why : "Call server unreachable, trying again");
}

void Call::send(const QJsonObject &m)
{
	outbox.append(m);
	flush();
}

// One POST at a time, so the guest gets offer and candidates in order.
void Call::flush()
{
	if (sending || outbox.isEmpty() || !hosting)
		return;
	QJsonObject body;
	QByteArray accessKey;
	{
		std::lock_guard<std::mutex> lock(mutex);
		body["room"] = QString::fromStdString(room);
		body["key"] = QString::fromStdString(key);
		accessKey = QByteArray::fromStdString(access);
	}
	body["messages"] = outbox;
	outbox = QJsonArray();
	QNetworkRequest request(endpoint("/host/send"));
	request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
	request.setRawHeader("X-Access-Key", accessKey);
	sending = true;
	QNetworkReply *reply = net->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
	QObject::connect(reply, &QNetworkReply::finished, context, [this, reply] {
		reply->deleteLater();
		sending = false;
		if (reply->error() != QNetworkReply::NoError)
			blog(LOG_WARNING, "[obsMix Call] '%s': send: %s", obs_source_get_name(source),
			     reply->errorString().toUtf8().constData());
		flush();
	});
}

void Call::handleMessage(const QJsonObject &m)
{
	const QString type = m["type"].toString();
	if (type == QLatin1String("hosting")) {
		hosting = true;
		iceServers = parseIceServers(m["iceServers"].toArray());
		blog(LOG_INFO, "[obsMix Call] '%s': room open, guest link %s (%d ICE server(s))", obs_source_get_name(source),
		     VideoCall::guestLink(QString::fromStdString(server), QString::fromStdString(room)).toUtf8().constData(),
		     int(iceServers.size()));
		if (guestId.empty())
			setState("Waiting for a guest");
		flush();
	} else if (type == QLatin1String("guest-joined")) {
		const std::string id = m["id"].toString().toStdString();
		const std::string name = m["name"].toString().toStdString();
		if (guestId.empty()) {
			guestId = id;
			guestName = name.empty() ? "Guest" : name;
			startPeer();
		} else if (id != guestId) {
			waiting.emplace_back(id, name); // one guest per input: the next one waits
		}
	} else if (type == QLatin1String("guest-left")) {
		const std::string id = m["id"].toString().toStdString();
		if (id == guestId)
			dropPeer(true);
		else
			waiting.erase(std::remove_if(waiting.begin(), waiting.end(), [&](const auto &w) { return w.first == id; }),
				      waiting.end());
	} else if (type == QLatin1String("signal")) {
		if (m["from"].toString().toStdString() != guestId || !pc)
			return;
		const QJsonObject data = m["data"].toObject();
		try {
			if (data.contains("sdp")) {
				const QJsonObject sdp = data["sdp"].toObject();
				if (sdp["type"].toString() == QLatin1String("answer")) {
					pc->setRemoteDescription(rtc::Description(sdp["sdp"].toString().toStdString(), "answer"));
					haveAnswer = true;
					for (const auto &[candidate, mid] : earlyCandidates)
						pc->addRemoteCandidate(rtc::Candidate(candidate, mid));
					earlyCandidates.clear();
				}
			} else if (data.contains("candidate")) {
				const std::string candidate = data["candidate"].toString().toStdString();
				const std::string mid = data["mid"].toString().toStdString();
				if (!haveAnswer)
					earlyCandidates.emplace_back(candidate, mid); // a candidate that overtook the answer
				else
					pc->addRemoteCandidate(rtc::Candidate(candidate, mid));
			}
		} catch (const std::exception &e) {
			blog(LOG_WARNING, "[obsMix Call] '%s': signaling: %s", obs_source_get_name(source), e.what());
		}
	}
}

// ---------------------------------------------------------------------------
// Control thread: the guest's WebRTC connection

// Reads the guest's RTCP sender reports (SR: this RTP time is that NTP time on the sender's clock)
// and passes everything on untouched. Last in the chain, so it sees the packets first (libdatachannel
// runs the incoming chain from its end).
class SenderReportWatch : public rtc::MediaHandler {
public:
	SenderReportWatch(std::weak_ptr<Call> call, bool video) : call(std::move(call)), video(video) {}
	void incoming(rtc::message_vector &messages, const rtc::message_callback &) override
	{
		for (const auto &m : messages) {
			if (!m || m->type != rtc::Message::Control)
				continue;
			// A compound RTCP packet: header (4 bytes, length in 32-bit words minus one) after header.
			const auto *b = reinterpret_cast<const uint8_t *>(m->data());
			size_t at = 0;
			while (at + 20 <= m->size()) {
				const size_t length = (size_t(b[at + 2]) << 8 | b[at + 3]) * 4 + 4;
				if (b[at + 1] == 200 && length >= 28) { // SR
					uint64_t ntp = 0;
					for (int i = 0; i < 8; i++)
						ntp = ntp << 8 | b[at + 8 + i];
					const uint32_t rtp = uint32_t(b[at + 16]) << 24 | uint32_t(b[at + 17]) << 16 | uint32_t(b[at + 18]) << 8 | b[at + 19];
					if (auto c = call.lock())
						c->onSenderReport(video, ntp, rtp);
				}
				at += length;
			}
		}
	}

private:
	std::weak_ptr<Call> call;
	bool video;
};

void Call::onSenderReport(bool isVideo, uint64_t ntp, uint32_t rtp)
{
	std::lock_guard<std::mutex> lock(reportMutex);
	reports[isVideo ? 1 : 0] = {true, ntp, rtp};
}

void Call::startPeer()
{
	peerStarts++;
	retryPeerAt = 0;
	haveAnswer = false;
	earlyCandidates.clear();
	connectDeadline = now() + ConnectTimeoutNs;
	guestConnected = false;
	{
		std::lock_guard<std::mutex> lock(reportMutex);
		reports[0] = reports[1] = {};
	}
	resetDecoders = true;
	wantKeyframe = true;
	bool p2p = false;
	{
		std::lock_guard<std::mutex> lock(mutex);
		p2p = p2pOnly;
		guestNameShown = guestName;
		guestState = QJsonObject();
		guestReport = QJsonObject();
	}
	rtc::Configuration config;
	for (const rtc::IceServer &s : iceServers)
		if (!p2p || s.type == rtc::IceServer::Type::Stun)
			config.iceServers.push_back(s);
	if (config.iceServers.empty())
		config.iceServers.emplace_back("stun:stun.l.google.com:19302");
	config.disableAutoNegotiation = true; // one offer, once everything below is added
	pc = std::make_shared<rtc::PeerConnection>(config);
	const std::string guest = guestId;
	std::weak_ptr<Call> weak = weak_from_this();

	// Guest -> obsMix. Only H.264 (decoded on any machine) and Opus.
	rtc::Description::Video video("video", rtc::Description::Direction::RecvOnly);
	video.addH264Codec(VideoPayloadType);
	videoTrack = pc->addTrack(video);
	auto videoChain = std::make_shared<rtc::H264RtpDepacketizer>(rtc::NalUnit::Separator::StartSequence);
	videoChain->addToChain(std::make_shared<rtc::RtcpReceivingSession>()); // receiver reports, keyframe requests
	videoChain->addToChain(std::make_shared<SenderReportWatch>(weak, true)); // lip sync
	videoChain->addToChain(std::make_shared<RtpGuard>(videoRtp, VideoPayloadType)); // runs first: padding off
	videoTrack->setMediaHandler(videoChain);
	videoTrack->onFrame([weak](rtc::binary data, rtc::FrameInfo info) {
		if (auto c = weak.lock())
			c->push(Packet{true, std::move(data), info.timestamp, now()});
	});

	rtc::Description::Audio audio("audio", rtc::Description::Direction::RecvOnly);
	audio.addOpusCodec(AudioPayloadType);
	audioTrack = pc->addTrack(audio);
	// (rtc::OpusRtpDepacketizer is a template the DLL does not export; its base does the same.)
	auto audioChain = std::make_shared<rtc::RtpDepacketizer>(48000);
	audioChain->addToChain(std::make_shared<rtc::RtcpReceivingSession>());
	audioChain->addToChain(std::make_shared<SenderReportWatch>(weak, false));
	audioTrack->setMediaHandler(audioChain);
	audioTrack->onFrame([weak](rtc::binary data, rtc::FrameInfo info) {
		if (auto c = weak.lock())
			c->push(Packet{false, std::move(data), info.timestamp, now()});
	});

	// obsMix -> guest: the return feed (one stream, so the page plays picture and sound together).
	const uint32_t returnVideoSsrc = randomSsrc(), returnAudioSsrc = randomSsrc();
	rtc::Description::Video rv("rvideo", rtc::Description::Direction::SendOnly);
	rv.addH264Codec(ReturnVideoPayloadType);
	rv.addSSRC(returnVideoSsrc, "obsmix", "obsmix", "rvideo");
	auto rvTrack = pc->addTrack(rv);
	auto rvConfig = std::make_shared<rtc::RtpPacketizationConfig>(returnVideoSsrc, "obsmix", ReturnVideoPayloadType,
								      rtc::H264RtpPacketizer::ClockRate);
	auto rvChain = std::make_shared<rtc::H264RtpPacketizer>(rtc::NalUnit::Separator::StartSequence, rvConfig);
	rvChain->addToChain(std::make_shared<rtc::RtcpSrReporter>(rvConfig));
	rvChain->addToChain(std::make_shared<rtc::RtcpNackResponder>());
	// Paced: the packets of a big frame leave spread over a few ms instead of in one burst, which a
	// mobile network loses (the guest's return stuttered at each cut / List change).
	rvChain->addToChain(std::make_shared<rtc::PacingHandler>(ReturnPacingBitsPerSecond, std::chrono::milliseconds(5)));
	rvTrack->setMediaHandler(rvChain);

	rtc::Description::Audio ra("raudio", rtc::Description::Direction::SendOnly);
	ra.addOpusCodec(ReturnAudioPayloadType);
	ra.addSSRC(returnAudioSsrc, "obsmix", "obsmix", "raudio");
	auto raTrack = pc->addTrack(ra);
	auto raConfig = std::make_shared<rtc::RtpPacketizationConfig>(returnAudioSsrc, "obsmix", ReturnAudioPayloadType, 48000);
	auto raChain = std::make_shared<rtc::RtpPacketizer>(raConfig);
	raChain->addToChain(std::make_shared<rtc::RtcpSrReporter>(raConfig));
	raTrack->setMediaHandler(raChain);
	{
		std::lock_guard<std::mutex> lock(returnMutex);
		returnVideo = rvTrack;
		returnAudio = raTrack;
		returnVideoNeedsKeyframe = true;
	}

	// The control channel with the guest page (settings, state, tally, chat).
	control = pc->createDataChannel("control");
	control->onOpen([weak] {
		if (auto c = weak.lock())
			c->post([](Call *call) {
				call->sendConfig();
				call->sendControl({{"t", "tally"}, {"state", call->tally == 1 ? "program" : call->tally == 2 ? "preview" : "off"}});
			});
	});
	control->onMessage([weak](rtc::message_variant data) {
		if (auto *text = std::get_if<std::string>(&data))
			if (auto c = weak.lock())
				c->post([text = *text](Call *call) { call->onControl(text); });
	});

	pc->onStateChange([weak, guest](rtc::PeerConnection::State state) {
		if (auto c = weak.lock())
			c->post([guest, state](Call *call) { call->onPeerState(guest, state); });
	});
	pc->onLocalDescription([weak, guest, p2p](rtc::Description d) {
		if (auto c = weak.lock())
			c->post([guest, p2p, type = d.typeString(), sdp = std::string(d)](Call *call) {
				if (guest != call->guestId)
					return;
				const QJsonObject desc{{"type", QString::fromStdString(type)}, {"sdp", QString::fromStdString(sdp)}};
				call->send({{"type", "signal"},
					    {"to", QString::fromStdString(guest)},
					    {"data", QJsonObject{{"sdp", desc}, {"p2pOnly", p2p}}}});
			});
	});
	pc->onLocalCandidate([weak, guest](rtc::Candidate cand) {
		if (auto c = weak.lock())
			c->post([guest, candidate = cand.candidate(), mid = cand.mid()](Call *call) {
				if (guest != call->guestId)
					return;
				call->send({{"type", "signal"},
					    {"to", QString::fromStdString(guest)},
					    {"data", QJsonObject{{"candidate", QString::fromStdString(candidate)},
								  {"mid", QString::fromStdString(mid)}}}});
			});
	});
	setState(guestName + " - connecting");
	try {
		pc->setLocalDescription(rtc::Description::Type::Offer);
	} catch (const std::exception &e) {
		blog(LOG_WARNING, "[obsMix Call] '%s': offer: %s", obs_source_get_name(source), e.what());
	}
}

void Call::onPeerState(const std::string &guest, rtc::PeerConnection::State state)
{
	if (guest != guestId || !pc)
		return;
	using State = rtc::PeerConnection::State;
	if (state == State::Connected) {
		connectDeadline = 0;
		guestConnected = true;
		setState(guestName + " - connected");
	} else if (state == State::Disconnected) {
		setState(guestName + " - reconnecting");
	} else if (state == State::Failed || state == State::Closed) {
		// The guest is still in the room: offer again in a moment.
		dropPeer(false);
		retryPeerAt = now() + ReconnectDelayNs;
		setState(guestName + " - connection lost, trying again");
	}
}

void Call::dropPeer(bool takeNext)
{
	{
		std::lock_guard<std::mutex> lock(returnMutex);
		returnVideo.reset();
		returnAudio.reset();
	}
	if (control) {
		control->resetCallbacks();
		control->close();
		control.reset();
	}
	if (pc) {
		pc->resetCallbacks();
		if (videoTrack)
			videoTrack->resetCallbacks();
		if (audioTrack)
			audioTrack->resetCallbacks();
		pc->close();
	}
	videoTrack.reset();
	audioTrack.reset();
	pc.reset();
	retryPeerAt = 0;
	connectDeadline = 0;
	if ((guestConnected || takeNext) && !stop) {
		guestConnected = false;
		// No frozen picture of someone who left: the decode thread drops the pictures waiting for
		// their time, then clears the input.
		clearPicture = true;
		resetDecoders = true;
		packetWake.notify_one();
	}
	if (!takeNext)
		return;
	guestId.clear();
	guestName.clear();
	{
		std::lock_guard<std::mutex> lock(mutex);
		guestNameShown.clear();
		guestState = QJsonObject();
	}
	if (!waiting.empty()) {
		guestId = waiting.front().first;
		guestName = waiting.front().second.empty() ? "Guest" : waiting.front().second;
		waiting.pop_front();
		startPeer();
	} else {
		setState(hosting ? "Waiting for a guest" : "Call server unreachable");
	}
}

// ---------------------------------------------------------------------------
// Control thread: the control channel with the guest page
//   obsMix -> page: {t:"config", mic, cam, micId, camId, height, fps, kbps, agc, ns, ec, locked, camera:{...}}
//                   {t:"tally", state:"program"|"preview"|"off"}, {t:"chat", from, text}, {t:"hangup"}
//   page -> obsMix: {t:"state", mic, cam, micId, camId, mics:[{id,label}], cams:[...], width,
//                    height, fps, agc, ns, ec, camCaps:{key:{min,max,step}|{modes}}, camNow:{key:value}},
//                    {t:"chat", text}, {t:"report", ...} (test page)

void Call::sendControl(const QJsonObject &m)
{
	if (control && control->isOpen()) {
		try {
			control->send(QJsonDocument(m).toJson(QJsonDocument::Compact).toStdString());
		} catch (const std::exception &) {
		}
	}
}

void Call::sendConfig()
{
	QJsonObject m;
	{
		std::lock_guard<std::mutex> lock(mutex);
		m = guestConfig;
	}
	m["t"] = QStringLiteral("config");
	sendControl(m);
}

void Call::onControl(const std::string &text)
{
	const QJsonObject m = QJsonDocument::fromJson(QByteArray::fromStdString(text)).object();
	const QString type = m["t"].toString();
	std::lock_guard<std::mutex> lock(mutex);
	if (type == QLatin1String("state")) {
		// A value that changed between two reports was changed on the page (by the guest, or by
		// the page following obsMix: then it is what the settings say already). The first report
		// of a connection is the page's defaults, before it got the config: not a change.
		if (!guestState.isEmpty())
			for (const char *k : {"mic", "cam", "micId", "camId", "selfView", "selfCorner"}) {
				const QString key = QLatin1String(k);
				if (m.contains(key) && m[key] != guestState[key]) {
					guestChanges[key] = m[key];
					guestPending[key] = m[key];
					guestConfig[key] = m[key]; // a config sent before the settings catch up keeps it
				}
			}
		guestState = m;
	} else if (type == QLatin1String("report")) {
		guestReport = m;
	} else if (type == QLatin1String("chat")) {
		chat << QString::fromStdString(guestName) + QStringLiteral(": ") + m["text"].toString().left(500);
		guestMessages++;
		lastGuestMessage = chat.last();
		while (chat.size() > 200)
			chat.removeFirst();
	}
}

// ---------------------------------------------------------------------------
// The OBS source

struct Holder {
	std::shared_ptr<Call> call;
};

const char *callName(void *)
{
	return "obsMix Video Call";
}

QJsonObject guestConfigOf(obs_data_t *s)
{
	return {
		{"mic", obs_data_get_bool(s, "call_mic")},
		{"cam", obs_data_get_bool(s, "call_cam")},
		{"micId", obs_data_get_string(s, "call_mic_id")},
		{"camId", obs_data_get_string(s, "call_cam_id")},
		{"height", int(obs_data_get_int(s, "call_height"))},
		{"fps", int(obs_data_get_int(s, "call_fps"))},
		{"kbps", int(obs_data_get_int(s, "call_guest_kbps"))},
		{"agc", obs_data_get_bool(s, "call_agc")},
		{"ns", obs_data_get_bool(s, "call_ns")},
		{"ec", obs_data_get_bool(s, "call_ec")},
		{"locked", obs_data_get_bool(s, "call_locked")},
		{"selfView", obs_data_get_bool(s, "call_self_view")},
		{"selfCorner", int(obs_data_get_int(s, "call_self_corner"))},
		// The webcam's picture controls (Call Manager > Guest Camera): {whiteBalanceMode, colorTemperature, ...}
		{"camera", QJsonDocument::fromJson(QByteArray(obs_data_get_string(s, "call_camera"))).object()},
	};
}

void callUpdate(void *data, obs_data_t *settings)
{
	Call *c = static_cast<Holder *>(data)->call.get();
	{
		std::lock_guard<std::mutex> lock(c->mutex);
		const std::string server = obs_data_get_string(settings, "call_server");
		const std::string room = obs_data_get_string(settings, "call_room");
		const std::string key = obs_data_get_string(settings, "call_key");
		// Inputs made before access keys existed: the key last typed in Add Input > Video Call.
		std::string access = obs_data_get_string(settings, "call_access");
		if (access.empty())
			access = QSettings().value(QStringLiteral("call/accessKey")).toString().toStdString();
		if (server != c->server || room != c->room || key != c->key || access != c->access) {
			c->server = server;
			c->room = room;
			c->key = key;
			c->access = access;
			c->settingsChanged = true;
		}
		c->p2pOnly = obs_data_get_bool(settings, "call_p2p_only");
		c->autoReconnect = obs_data_get_bool(settings, "call_auto_reconnect");
		c->guestConfig = guestConfigOf(settings);
		// What the guest changed and the settings do not have yet (libobs applies the settings of a
		// video source a frame later, and the Engine writes them twice a second) stays: a config
		// sent meanwhile must not undo it. Dropped once the settings say the same.
		for (const QString &key : c->guestPending.keys()) {
			if (c->guestConfig[key] == c->guestPending[key])
				c->guestPending.remove(key);
			else
				c->guestConfig[key] = c->guestPending[key];
		}
	}
	if (c->context)
		c->post([](Call *call) { call->sendConfig(); }); // the operator changed something: tell the page
}

void *callCreate(obs_data_t *settings, obs_source_t *source)
{
	auto *holder = new Holder{std::make_shared<Call>()};
	Call *c = holder->call.get();
	c->source = source;
	callUpdate(holder, settings);
	// Each picture is handed over at its time (with its sound, decodeLoop): libobs shows it as it comes.
	obs_source_set_async_unbuffered(source, true);
	c->decoder = std::thread(&Call::decodeLoop, c);
	c->returnAudioThread = std::thread(&Call::returnAudioLoop, c);
	c->thread = new QThread;
	c->thread->setObjectName(QStringLiteral("obsmix-call"));
	c->context = new QObject;
	c->context->moveToThread(c->thread);
	c->thread->start();
	QMetaObject::invokeMethod(c->context, [c] { c->start(); }, Qt::QueuedConnection);
	return holder;
}

void callDestroy(void *data)
{
	auto *holder = static_cast<Holder *>(data);
	Call *c = holder->call.get();
	// The source is going away: nothing may be output to it any more. First the media threads stop
	// (the decoder may be handing over a frame), then the connections close on the control thread
	// (with `stop` set, dropPeer outputs no black frame either), then that thread stops.
	c->stop = true;
	c->packetWake.notify_all();
	if (c->decoder.joinable())
		c->decoder.join();
	if (c->returnAudioThread.joinable())
		c->returnAudioThread.join();
	QMetaObject::invokeMethod(c->context, [c] { c->shutdown(); }, Qt::BlockingQueuedConnection);
	c->thread->quit();
	c->thread->wait();
	delete c->thread;
	c->thread = nullptr;
	delete holder; // a late libdatachannel callback only holds a weak pointer
}

void callDefaults(obs_data_t *settings)
{
	obs_data_set_default_string(settings, "call_server", "");
	obs_data_set_default_string(settings, "call_room", "");
	obs_data_set_default_string(settings, "call_key", "");
	obs_data_set_default_int(settings, "call_video_source", 1);   // Output 1
	obs_data_set_default_int(settings, "call_audio_source", 0);   // Master
	obs_data_set_default_int(settings, "call_return_quality", 3); // Default 720p 1200 Kbps
	obs_data_set_default_bool(settings, "call_mic", true);
	obs_data_set_default_bool(settings, "call_cam", true);
	obs_data_set_default_int(settings, "call_height", 720);
	obs_data_set_default_int(settings, "call_fps", 30);
	obs_data_set_default_int(settings, "call_guest_kbps", 0); // auto
	obs_data_set_default_bool(settings, "call_agc", false);   // no automatic gain: it pumps on air
	obs_data_set_default_bool(settings, "call_ns", false); // off unless asked: it can eat the voice
	obs_data_set_default_bool(settings, "call_ec", true);
	obs_data_set_default_bool(settings, "call_self_view", true); // the guest sees their own picture
	obs_data_set_default_int(settings, "call_self_corner", 3);  // bottom right
}

Call *callOf(obs_source_t *source)
{
	if (!source || qstrcmp(obs_source_get_unversioned_id(source), VideoCall::SourceId) != 0)
		return nullptr;
	auto *holder = static_cast<Holder *>(obs_obj_get_data(source));
	return holder ? holder->call.get() : nullptr;
}

std::shared_ptr<Call> sharedCallOf(obs_source_t *source)
{
	if (!callOf(source))
		return nullptr;
	return static_cast<Holder *>(obs_obj_get_data(source))->call;
}

QString randomText(int length)
{
	static const char alphabet[] = "abcdefghijkmnpqrstuvwxyzABCDEFGHJKLMNPQRSTUVWXYZ23456789"; // no look-alikes
	QString text;
	for (int i = 0; i < length; i++)
		text += QLatin1Char(alphabet[QRandomGenerator::system()->bounded(int(sizeof(alphabet) - 1))]);
	return text;
}

} // namespace VideoCallImpl

using namespace VideoCallImpl;

void VideoCall::registerSource()
{
	// libdatachannel's warnings and errors go to the obsMix log.
	rtc::InitLogger(rtc::LogLevel::Warning, [](rtc::LogLevel level, std::string message) {
		if (message.find("ICE-TCP is disabled") != std::string::npos)
			return; // every browser offers TCP candidates too: not a problem
		blog(level <= rtc::LogLevel::Error ? LOG_ERROR : LOG_WARNING, "[obsMix Call] webrtc: %s", message.c_str());
	});
	obs_source_info info = {};
	info.id = SourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_ASYNC_VIDEO | OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE;
	info.get_name = callName;
	info.create = callCreate;
	info.destroy = callDestroy;
	info.update = callUpdate;
	info.get_defaults = callDefaults;
	obs_register_source(&info);
}

QString VideoCall::newRoomId()
{
	return randomText(10);
}

QString VideoCall::newKey()
{
	return randomText(24);
}

QString VideoCall::guestLink(const QString &server, const QString &room)
{
	QString base = server.trimmed();
	while (base.endsWith(QLatin1Char('/')))
		base.chop(1);
	return base + QStringLiteral("/call/") + room;
}

QString VideoCall::guestLink(obs_source_t *source)
{
	Call *c = callOf(source);
	if (!c)
		return QString();
	std::lock_guard<std::mutex> lock(c->mutex);
	return guestLink(QString::fromStdString(c->server), QString::fromStdString(c->room));
}

QString VideoCall::state(obs_source_t *source)
{
	Call *c = callOf(source);
	if (!c)
		return QString();
	std::lock_guard<std::mutex> lock(c->mutex);
	return QString::fromStdString(c->stateText);
}

bool VideoCall::guestConnected(obs_source_t *source)
{
	Call *c = callOf(source);
	return c && c->guestConnected;
}

quint64 VideoCall::videoFrames(obs_source_t *source)
{
	Call *c = callOf(source);
	return c ? c->videoFrames.load() : 0;
}

quint64 VideoCall::audioFrames(obs_source_t *source)
{
	Call *c = callOf(source);
	return c ? c->audioFrames.load() : 0;
}

int VideoCall::guestMessages(obs_source_t *source, QString *last)
{
	Call *c = callOf(source);
	if (!c)
		return 0;
	std::lock_guard<std::mutex> lock(c->mutex);
	if (last)
		*last = c->lastGuestMessage;
	return c->guestMessages;
}

VideoCall::Guest VideoCall::guest(obs_source_t *source)
{
	Guest g;
	Call *c = callOf(source);
	if (!c)
		return g;
	g.connected = c->guestConnected;
	std::lock_guard<std::mutex> lock(c->mutex);
	g.name = QString::fromStdString(c->guestNameShown);
	g.state = c->guestState;
	g.report = c->guestReport;
	g.chat = c->chat;
	g.videoStats = QString::fromStdString(c->videoStats);
	g.audioStats = QString::fromStdString(c->audioStats);
	return g;
}

VideoCall::Recovery VideoCall::recovery(obs_source_t *source)
{
	Recovery r;
	if (Call *c = callOf(source)) {
		r.decoderReopens = c->decoderResets;
		r.senderRestarts = c->senderRestarts;
		r.peerStarts = c->peerStarts;
	}
	return r;
}

void VideoCall::testBreakPicture(obs_source_t *source)
{
	if (Call *c = callOf(source))
		c->testBrokenUntilRestart = c->senderRestarts + 1;
}

void VideoCall::testNetwork(obs_source_t *source, int jitterMs)
{
	if (Call *c = callOf(source))
		c->testJitterMs = jitterMs;
}

VideoCall::Sync VideoCall::sync(obs_source_t *source)
{
	Sync out;
	if (Call *c = callOf(source)) {
		out.picturesSynced = c->picturesSynced;
		out.picturesLate = c->picturesLate;
		out.soundLengthened = c->audioGrows;
		out.soundLate = c->audioInserts;
		out.pictureNeedMs = c->pictureNeedMs;
	}
	return out;
}

void VideoCall::testEmptyPicture(obs_source_t *source)
{
	if (Call *c = callOf(source))
		c->push(Packet{true, {}, 0, now()});
}

bool VideoCall::pictureStopped(obs_source_t *source)
{
	Call *c = callOf(source);
	return c && c->stallReported.load();
}

void VideoCall::reconnect(obs_source_t *source)
{
	if (Call *c = callOf(source))
		c->post([](Call *call) {
			if (call->guestId.empty())
				return;
			blog(LOG_INFO, "[obsMix Call] '%s': reset by the operator: connecting to %s again",
			     obs_source_get_name(call->source), call->guestName.c_str());
			call->videoStalledSince = 0;
			call->stallReported = false;
			call->dropPeer(false);
			call->startPeer();
		});
}

QJsonObject VideoCall::takeGuestChanges(obs_source_t *source)
{
	Call *c = callOf(source);
	if (!c)
		return {};
	std::lock_guard<std::mutex> lock(c->mutex);
	QJsonObject changes;
	changes.swap(c->guestChanges);
	return changes;
}

VideoCall::VideoSink VideoCall::videoSink(obs_source_t *source)
{
	std::weak_ptr<Call> weak = sharedCallOf(source);
	return [weak](const uint8_t *data, size_t size, double seconds, bool keyframe) {
		if (auto c = weak.lock(); c && !c->stop)
			c->sendReturnVideo(data, size, seconds, keyframe);
	};
}

void VideoCall::setReturnAudio(obs_source_t *source, std::shared_ptr<AudioTap> tap)
{
	Call *c = callOf(source);
	if (!c)
		return;
	std::lock_guard<std::mutex> lock(c->returnMutex);
	c->returnTap = std::move(tap);
}

void VideoCall::setTally(obs_source_t *source, bool program, bool preview)
{
	Call *c = callOf(source);
	if (!c)
		return;
	const int tally = program ? 1 : preview ? 2 : 0;
	c->post([tally](Call *call) {
		if (call->tally == tally)
			return;
		call->tally = tally;
		call->sendControl({{"t", "tally"}, {"state", tally == 1 ? "program" : tally == 2 ? "preview" : "off"}});
	});
}

void VideoCall::sendChat(obs_source_t *source, const QString &text)
{
	Call *c = callOf(source);
	if (!c || text.trimmed().isEmpty())
		return;
	{
		std::lock_guard<std::mutex> lock(c->mutex);
		c->chat << QStringLiteral("obsMix: ") + text.trimmed();
	}
	c->post([text = text.trimmed()](Call *call) { call->sendControl({{"t", "chat"}, {"from", "Studio"}, {"text", text}}); });
}

void VideoCall::disconnect(obs_source_t *source)
{
	Call *c = callOf(source);
	if (!c)
		return;
	c->post([](Call *call) {
		if (call->guestId.empty())
			return;
		call->sendControl({{"t", "hangup"}});
		const std::string guest = call->guestId;
		// A moment for the message to leave before the connection closes.
		QTimer::singleShot(300, call->context, [call, guest] {
			if (call->guestId == guest)
				call->dropPeer(true);
		});
	});
}
