#include "RtspServer.hpp"

#include <QHostAddress>
#include <QNetworkInterface>
#include <QMap>
#include <QNetworkDatagram>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QThread>
#include <QUdpSocket>

#include <obs-module.h>

#include <algorithm>
#include <cstring>
#include <deque>
#include <vector>

namespace {

constexpr int MaxPayload = 1400;             // RTP payload per packet (fits a 1500-byte network)
constexpr qint64 MaxBehind = 6 * 1024 * 1024; // TCP: bytes waiting to go out before a receiver skips
constexpr int VideoPt = 96, AudioPt = 97;

struct Packet {
	QString path;
	bool video = true;
	QByteArray data;
	int64_t ptsUs = 0;
	bool keyframe = false;
};

std::mutex currentMutex;
std::weak_ptr<RtspServer> currentServer;

void put16(QByteArray &b, int v)
{
	b.append(char((v >> 8) & 0xFF));
	b.append(char(v & 0xFF));
}

void put32(QByteArray &b, uint32_t v)
{
	put16(b, int(v >> 16));
	put16(b, int(v & 0xFFFF));
}

// NAL units of an Annex B buffer (start codes removed).
std::vector<std::pair<const uint8_t *, size_t>> nalUnits(const uint8_t *data, size_t size)
{
	std::vector<std::pair<const uint8_t *, size_t>> out;
	size_t i = 0, start = SIZE_MAX;
	while (i + 3 <= size) {
		if (data[i] == 0 && data[i + 1] == 0 && data[i + 2] == 1) {
			if (start != SIZE_MAX) {
				size_t end = i;
				while (end > start && data[end - 1] == 0)
					end--;
				out.emplace_back(data + start, end - start);
			}
			i += 3;
			start = i;
		} else {
			i++;
		}
	}
	if (start != SIZE_MAX && start < size)
		out.emplace_back(data + start, size - start);
	return out;
}

struct Track {
	bool setup = false;
	bool tcp = false;
	int channel = 0; // interleaved RTP channel (RTCP: +1)
	QHostAddress address;
	quint16 rtpPort = 0, rtcpPort = 0;
};

struct Session {
	QTcpSocket *socket = nullptr;
	QByteArray input;
	QString id;
	QString path;
	Track tracks[2];
	bool playing = false;
	bool waitKey = true; // starts (again) at the next keyframe
};

struct Stream {
	RtspServer::StreamInfo info;
	uint32_t ssrc[2] = {};
	uint32_t tsBase[2] = {};
	uint16_t seq[2] = {};
	uint32_t packets[2] = {}, octets[2] = {};
	int64_t lastReportUs[2] = {INT64_MIN, INT64_MIN};
	int64_t lastPtsUs[2] = {};
	uint32_t lastTs[2] = {};
};

} // namespace

class RtspServerWorker : public QObject {
public:
	explicit RtspServerWorker(RtspServer *owner) : owner(owner) {}
	~RtspServerWorker() override
	{
		for (auto &s : sessions) {
			s->socket->disconnect(this);
			s->socket->abort();
			delete s->socket;
		}
	}

	QString listen(quint16 port)
	{
		server = new QTcpServer(this);
		if (!server->listen(QHostAddress::Any, port))
			return server->errorString();
		connect(server, &QTcpServer::newConnection, this, &RtspServerWorker::accept);
		// RTP and RTCP from a pair of ports next to each other (what server_port announces).
		rtp = new QUdpSocket(this);
		rtcp = new QUdpSocket(this);
		for (quint16 p = 6970; p < 7970; p += 2) {
			if (rtp->bind(QHostAddress::Any, p) && rtcp->bind(QHostAddress::Any, quint16(p + 1)))
				break;
			rtp->close();
			rtcp->close();
		}
		// A keyframe goes out as a burst of a hundred packets or more: room for it in the system.
		rtp->setSocketOption(QAbstractSocket::SendBufferSizeSocketOption, 8 * 1024 * 1024);
		connect(rtcp, &QUdpSocket::readyRead, this, [this] {
			while (rtcp->hasPendingDatagrams()) // receiver reports: not used
				rtcp->receiveDatagram();
		});
		return QString();
	}

	void addStream(const QString &path, const RtspServer::StreamInfo &info)
	{
		Stream s;
		s.info = info;
		auto *rnd = QRandomGenerator::global();
		for (int t = 0; t < 2; t++) {
			s.ssrc[t] = rnd->generate();
			s.tsBase[t] = rnd->generate();
			s.seq[t] = quint16(rnd->generate());
		}
		streams[path] = s;
	}

	void removeStream(const QString &path)
	{
		streams.erase(path);
		for (auto &s : sessions)
			if (s->path == path)
				s->socket->disconnectFromHost(); // the receiver connects again when it comes back
	}

	void queue(Packet &&p)
	{
		bool first;
		{
			std::lock_guard<std::mutex> lock(queueMutex);
			first = pending.empty();
			if (pending.size() > 2000) // the thread is stuck: drop the oldest
				pending.pop_front();
			pending.push_back(std::move(p));
		}
		if (first)
			QMetaObject::invokeMethod(this, [this] { drain(); }, Qt::QueuedConnection);
	}

private:
	void drain()
	{
		std::deque<Packet> work;
		{
			std::lock_guard<std::mutex> lock(queueMutex);
			work.swap(pending);
		}
		for (Packet &p : work) {
			auto it = streams.find(p.path);
			if (it == streams.end())
				continue;
			if (p.video)
				sendVideo(p.path, it->second, p);
			else
				sendAudio(p.path, it->second, p);
		}
	}

	uint32_t rtpTime(Stream &s, int track, int64_t ptsUs) const
	{
		const int64_t rate = track == 0 ? 90000 : s.info.sampleRate;
		return s.tsBase[track] + uint32_t(ptsUs * rate / 1000000);
	}

	QByteArray rtpHeader(Stream &s, int track, uint32_t ts, bool marker)
	{
		QByteArray b;
		b.reserve(MaxPayload + 16);
		b.append(char(0x80));
		b.append(char((marker ? 0x80 : 0) | (track == 0 ? VideoPt : AudioPt)));
		put16(b, s.seq[track]++);
		put32(b, ts);
		put32(b, s.ssrc[track]);
		return b;
	}

	// RTCP sender report: the RTP time of a moment of the common clock, so the receiver lines
	// sound and picture up.
	QByteArray senderReport(Stream &s, int track) const
	{
		const int64_t us = s.lastPtsUs[track];
		const uint64_t sec = uint64_t(us / 1000000) + 2208988800ull;
		const uint64_t frac = (uint64_t(us % 1000000) << 32) / 1000000;
		QByteArray b;
		b.append(char(0x80));
		b.append(char(200));
		put16(b, 6);
		put32(b, s.ssrc[track]);
		put32(b, uint32_t(sec));
		put32(b, uint32_t(frac));
		put32(b, s.lastTs[track]);
		put32(b, s.packets[track]);
		put32(b, s.octets[track]);
		return b;
	}

	void deliver(Session &se, int track, const QByteArray &packet, bool isRtcp)
	{
		const Track &t = se.tracks[track];
		if (t.tcp) {
			QByteArray frame;
			frame.reserve(packet.size() + 4);
			frame.append('$');
			frame.append(char(t.channel + (isRtcp ? 1 : 0)));
			put16(frame, int(packet.size()));
			frame.append(packet);
			se.socket->write(frame);
		} else if (rtp && rtcp) {
			if ((isRtcp ? rtcp : rtp)->writeDatagram(packet, t.address, isRtcp ? t.rtcpPort : t.rtpPort) < 0 &&
			    ++udpFailed % 100 == 1)
				blog(LOG_WARNING, "[obsMix RTSP] UDP packets not sent (%d so far): %s", udpFailed,
				     (isRtcp ? rtcp : rtp)->errorString().toUtf8().constData());
		}
	}

	// The receivers of `path` that get this packet. A keyframe starts the ones waiting for it
	// (after a sender report of each track), a receiver too far behind waits for the next one.
	std::vector<Session *> receivers(const QString &path, Stream &s, bool video, bool keyframe)
	{
		std::vector<Session *> out;
		for (auto &se : sessions) {
			if (se->path != path || !se->playing)
				continue;
			if (se->tracks[0].tcp && se->socket->bytesToWrite() > MaxBehind && !se->waitKey) {
				blog(LOG_INFO, "[obsMix RTSP] a receiver of %s cannot keep up: skipping to the next keyframe",
				     path.toUtf8().constData());
				se->waitKey = true;
			}
			if (se->waitKey) {
				if (!video || !keyframe || !se->tracks[0].setup)
					continue;
				if (se->tracks[0].tcp && se->socket->bytesToWrite() > MaxBehind / 2)
					continue;
				se->waitKey = false;
				for (int t = 0; t < 2; t++)
					if (se->tracks[t].setup && s.lastReportUs[t] != INT64_MIN)
						deliver(*se, t, senderReport(s, t), true);
			}
			if (se->tracks[video ? 0 : 1].setup)
				out.push_back(se.get());
		}
		return out;
	}

	void report(Stream &s, int track, int64_t ptsUs, const std::vector<Session *> &to)
	{
		if (s.lastReportUs[track] != INT64_MIN && ptsUs - s.lastReportUs[track] < 1000000)
			return;
		s.lastReportUs[track] = ptsUs;
		const QByteArray sr = senderReport(s, track);
		for (Session *se : to)
			deliver(*se, track, sr, true);
	}

	void sendVideo(const QString &path, Stream &s, const Packet &p)
	{
		const uint32_t ts = rtpTime(s, 0, p.ptsUs);
		s.lastPtsUs[0] = p.ptsUs;
		s.lastTs[0] = ts;
		const std::vector<Session *> to = receivers(path, s, true, p.keyframe);
		report(s, 0, p.ptsUs, to);
		if (to.empty())
			return;
		auto nals = nalUnits(reinterpret_cast<const uint8_t *>(p.data.constData()), size_t(p.data.size()));
		std::vector<std::pair<const uint8_t *, size_t>> keep;
		for (auto &n : nals)
			if (n.second > 0 && (n.first[0] & 0x1F) != 9) // access unit delimiters: not needed
				keep.push_back(n);
		for (size_t i = 0; i < keep.size(); i++) {
			const uint8_t *nal = keep[i].first;
			const size_t size = keep[i].second;
			const bool lastNal = i + 1 == keep.size();
			if (size <= size_t(MaxPayload)) {
				QByteArray pkt = rtpHeader(s, 0, ts, lastNal);
				pkt.append(reinterpret_cast<const char *>(nal), qsizetype(size));
				send(s, 0, to, pkt);
				continue;
			}
			// FU-A: the NAL in pieces, its header split between the FU indicator and FU header.
			const uint8_t indicator = (nal[0] & 0xE0) | 28;
			const uint8_t type = nal[0] & 0x1F;
			size_t offset = 1;
			while (offset < size) {
				const size_t chunk = std::min(size_t(MaxPayload - 2), size - offset);
				const bool first = offset == 1, end = offset + chunk == size;
				QByteArray pkt = rtpHeader(s, 0, ts, end && lastNal);
				pkt.append(char(indicator));
				pkt.append(char((first ? 0x80 : 0) | (end ? 0x40 : 0) | type));
				pkt.append(reinterpret_cast<const char *>(nal + offset), qsizetype(chunk));
				send(s, 0, to, pkt);
				offset += chunk;
			}
		}
	}

	void sendAudio(const QString &path, Stream &s, const Packet &p)
	{
		const uint32_t ts = rtpTime(s, 1, p.ptsUs);
		s.lastPtsUs[1] = p.ptsUs;
		s.lastTs[1] = ts;
		const std::vector<Session *> to = receivers(path, s, false, false);
		report(s, 1, p.ptsUs, to);
		if (to.empty())
			return;
		// RFC 3640 (AAC-hbr): one access unit, a 16-bit AU header (13 bits size, 3 bits index).
		QByteArray pkt = rtpHeader(s, 1, ts, true);
		put16(pkt, 16);
		put16(pkt, int(p.data.size() << 3));
		pkt.append(p.data);
		send(s, 1, to, pkt);
	}

	void send(Stream &s, int track, const std::vector<Session *> &to, const QByteArray &pkt)
	{
		s.packets[track]++;
		s.octets[track] += uint32_t(pkt.size() - 12);
		for (Session *se : to)
			deliver(*se, track, pkt, false);
	}

	void accept()
	{
		while (QTcpSocket *socket = server->nextPendingConnection()) {
			socket->setSocketOption(QAbstractSocket::LowDelayOption, 1);
			auto session = std::make_unique<Session>();
			session->socket = socket;
			session->id = QString::number(QRandomGenerator::global()->generate64() & 0xFFFFFFFFFFFFull, 16).toUpper();
			Session *raw = session.get();
			sessions.push_back(std::move(session));
			connect(socket, &QTcpSocket::readyRead, this, [this, raw] { read(raw); });
			connect(socket, &QTcpSocket::disconnected, this, [this, raw] { drop(raw); });
		}
	}

	void drop(Session *se)
	{
		for (auto it = sessions.begin(); it != sessions.end(); ++it)
			if (it->get() == se) {
				const QString path = se->path;
				se->socket->deleteLater();
				sessions.erase(it);
				count(path);
				return;
			}
	}

	void count(const QString &path)
	{
		if (path.isEmpty())
			return;
		int n = 0;
		for (auto &s : sessions)
			if (s->path == path && s->playing)
				n++;
		owner->setReceivers(path, n);
	}

	static QString pathOf(const QString &url, int *track = nullptr)
	{
		QString p = url;
		if (p.startsWith(QLatin1String("rtsp://"), Qt::CaseInsensitive)) {
			const qsizetype slash = p.indexOf(QLatin1Char('/'), 7);
			p = slash < 0 ? QString() : p.mid(slash);
		}
		const qsizetype q = p.indexOf(QLatin1Char('?'));
		if (q >= 0)
			p = p.left(q);
		QStringList parts = p.split(QLatin1Char('/'), Qt::SkipEmptyParts);
		if (track)
			*track = -1;
		if (!parts.isEmpty()) {
			const QString last = parts.last().toLower();
			for (const char *prefix : {"trackid=", "streamid="})
				if (last.startsWith(QLatin1String(prefix))) {
					if (track)
						*track = last.mid(qsizetype(strlen(prefix))).toInt();
					parts.removeLast();
					break;
				}
		}
		const QString path = parts.join(QLatin1Char('/')).toLower();
		return path.isEmpty() ? QStringLiteral("output1") : path; // rtsp://host:port/ = Output 1
	}

	void read(Session *se)
	{
		se->input += se->socket->readAll();
		for (;;) {
			if (se->input.startsWith('$')) { // interleaved RTCP from the receiver: skipped
				if (se->input.size() < 4)
					return;
				const int len = (uchar(se->input[2]) << 8) | uchar(se->input[3]);
				if (se->input.size() < 4 + len)
					return;
				se->input.remove(0, 4 + len);
				continue;
			}
			const qsizetype end = se->input.indexOf("\r\n\r\n");
			if (end < 0) {
				if (se->input.size() > 65536)
					se->socket->abort();
				return;
			}
			const QString head = QString::fromUtf8(se->input.left(end));
			int length = 0;
			const QStringList lines = head.split(QStringLiteral("\r\n"));
			QMap<QString, QString> headers;
			for (int i = 1; i < lines.size(); i++) {
				const qsizetype colon = lines[i].indexOf(QLatin1Char(':'));
				if (colon > 0)
					headers[lines[i].left(colon).trimmed().toLower()] = lines[i].mid(colon + 1).trimmed();
			}
			length = headers.value(QStringLiteral("content-length")).toInt();
			if (se->input.size() < end + 4 + length)
				return;
			se->input.remove(0, end + 4 + length);
			const QStringList request = lines.value(0).split(QLatin1Char(' '));
			if (!handle(se, request.value(0).toUpper(), request.value(1), headers))
				return; // the session is gone
		}
	}

	void reply(Session *se, const QString &cseq, int code, const QString &status, const QString &extra = QString(),
		   const QByteArray &body = QByteArray())
	{
		QString text = QStringLiteral("RTSP/1.0 %1 %2\r\nCSeq: %3\r\nServer: obsMix\r\n").arg(code).arg(status, cseq);
		text += extra;
		if (!body.isEmpty())
			text += QStringLiteral("Content-Length: %1\r\n").arg(body.size());
		text += QStringLiteral("\r\n");
		se->socket->write(text.toUtf8() + body);
	}

	QByteArray sdp(const QString &path, const Stream &s, const QString &local) const
	{
		const auto &i = s.info;
		QString profile = QStringLiteral("42e01f");
		if (i.sps.size() >= 4)
			profile = QString::fromLatin1(i.sps.mid(1, 3).toHex());
		QString text = QStringLiteral("v=0\r\no=- %1 1 IN IP4 %2\r\ns=%3\r\nc=IN IP4 0.0.0.0\r\nt=0 0\r\n"
					      "a=tool:obsMix\r\na=control:*\r\na=range:npt=0-\r\n")
				       .arg(QString::number(qHash(path)), local, i.title.isEmpty() ? path : i.title);
		text += QStringLiteral("m=video 0 RTP/AVP %1\r\na=rtpmap:%1 H264/90000\r\n"
				       "a=fmtp:%1 packetization-mode=1;profile-level-id=%2;sprop-parameter-sets=%3,%4\r\n"
				       "a=control:trackID=0\r\n")
				.arg(VideoPt)
				.arg(profile, QString::fromLatin1(i.sps.toBase64()), QString::fromLatin1(i.pps.toBase64()));
		text += QStringLiteral("m=audio 0 RTP/AVP %1\r\na=rtpmap:%1 MPEG4-GENERIC/%2/%3\r\n"
				       "a=fmtp:%1 streamtype=5;profile-level-id=1;mode=AAC-hbr;sizelength=13;indexlength=3;"
				       "indexdeltalength=3;config=%4\r\na=control:trackID=1\r\n")
				.arg(AudioPt)
				.arg(i.sampleRate)
				.arg(i.channels)
				.arg(QString::fromLatin1(i.aacConfig.toHex()));
		return text.toUtf8();
	}

	// One request. False when the session was closed.
	bool handle(Session *se, const QString &method, const QString &url, const QMap<QString, QString> &h)
	{
		const QString cseq = h.value(QStringLiteral("cseq"));
		if (method == QLatin1String("OPTIONS")) {
			reply(se, cseq, 200, QStringLiteral("OK"),
			      QStringLiteral("Public: OPTIONS, DESCRIBE, SETUP, PLAY, PAUSE, TEARDOWN, GET_PARAMETER, SET_PARAMETER\r\n"));
		} else if (method == QLatin1String("DESCRIBE")) {
			const QString path = pathOf(url);
			auto it = streams.find(path);
			if (it == streams.end()) {
				reply(se, cseq, 404, QStringLiteral("Not Found"));
				return true;
			}
			const QString local = se->socket->localAddress().toString();
			QString base = url;
			if (!base.endsWith(QLatin1Char('/')))
				base += QLatin1Char('/');
			reply(se, cseq, 200, QStringLiteral("OK"),
			      QStringLiteral("Content-Base: %1\r\nContent-Type: application/sdp\r\n").arg(base),
			      sdp(path, it->second, local));
		} else if (method == QLatin1String("SETUP")) {
			int track = -1;
			const QString path = pathOf(url, &track);
			if (streams.find(path) == streams.end() || track < 0 || track > 1 ||
			    (!se->path.isEmpty() && se->path != path)) {
				reply(se, cseq, 404, QStringLiteral("Not Found"));
				return true;
			}
			const QString transport = h.value(QStringLiteral("transport"));
			Track &t = se->tracks[track];
			QString answer;
			if (transport.contains(QLatin1String("RTP/AVP/TCP"), Qt::CaseInsensitive)) {
				t.tcp = true;
				const QRegularExpressionMatch m =
					QRegularExpression(QStringLiteral("interleaved=(\\d+)")).match(transport);
				t.channel = m.hasMatch() ? m.captured(1).toInt() : track * 2;
				answer = QStringLiteral("RTP/AVP/TCP;unicast;interleaved=%1-%2").arg(t.channel).arg(t.channel + 1);
			} else {
				const QRegularExpressionMatch m =
					QRegularExpression(QStringLiteral("client_port=(\\d+)(?:-(\\d+))?")).match(transport);
				if (!m.hasMatch() || !rtp || rtp->state() != QAbstractSocket::BoundState) {
					reply(se, cseq, 461, QStringLiteral("Unsupported Transport"));
					return true;
				}
				t.tcp = false;
				t.address = se->socket->peerAddress();
				t.rtpPort = quint16(m.captured(1).toUInt());
				t.rtcpPort = m.captured(2).isEmpty() ? quint16(t.rtpPort + 1) : quint16(m.captured(2).toUInt());
				answer = QStringLiteral("RTP/AVP;unicast;client_port=%1-%2;server_port=%3-%4")
						 .arg(t.rtpPort)
						 .arg(t.rtcpPort)
						 .arg(rtp->localPort())
						 .arg(rtcp->localPort());
			}
			answer += QStringLiteral(";ssrc=%1").arg(streams[path].ssrc[track], 8, 16, QLatin1Char('0'));
			t.setup = true;
			se->path = path;
			reply(se, cseq, 200, QStringLiteral("OK"),
			      QStringLiteral("Transport: %1\r\nSession: %2;timeout=60\r\n").arg(answer, se->id));
		} else if (method == QLatin1String("PLAY")) {
			auto it = streams.find(se->path);
			if (it == streams.end() || !se->tracks[0].setup) {
				reply(se, cseq, 455, QStringLiteral("Method Not Valid in This State"));
				return true;
			}
			QString base = url;
			if (base.endsWith(QLatin1Char('/')))
				base.chop(1);
			QStringList info;
			for (int t = 0; t < 2; t++)
				if (se->tracks[t].setup)
					info << QStringLiteral("url=%1/trackID=%2;seq=%3;rtptime=%4")
							.arg(base)
							.arg(t)
							.arg(it->second.seq[t])
							.arg(it->second.lastTs[t]);
			reply(se, cseq, 200, QStringLiteral("OK"),
			      QStringLiteral("Session: %1;timeout=60\r\nRange: npt=0.000-\r\nRTP-Info: %2\r\n")
				      .arg(se->id, info.join(QLatin1Char(','))));
			se->playing = true;
			se->waitKey = true;
			count(se->path);
		} else if (method == QLatin1String("PAUSE")) {
			se->playing = false;
			reply(se, cseq, 200, QStringLiteral("OK"), QStringLiteral("Session: %1\r\n").arg(se->id));
			count(se->path);
		} else if (method == QLatin1String("GET_PARAMETER") || method == QLatin1String("SET_PARAMETER")) {
			reply(se, cseq, 200, QStringLiteral("OK"), QStringLiteral("Session: %1\r\n").arg(se->id));
		} else if (method == QLatin1String("TEARDOWN")) {
			reply(se, cseq, 200, QStringLiteral("OK"), QStringLiteral("Session: %1\r\n").arg(se->id));
			se->socket->disconnectFromHost();
			return false;
		} else {
			reply(se, cseq, 501, QStringLiteral("Not Implemented"));
		}
		return true;
	}

	RtspServer *owner;
	QTcpServer *server = nullptr;
	QUdpSocket *rtp = nullptr, *rtcp = nullptr;
	std::vector<std::unique_ptr<Session>> sessions;
	int udpFailed = 0;
	std::map<QString, Stream> streams;
	std::mutex queueMutex;
	std::deque<Packet> pending;
};

RtspServer::RtspServer(quint16 port) : listenPort(port)
{
	thread = new QThread;
	thread->setObjectName(QStringLiteral("obsMix RTSP"));
	worker = new RtspServerWorker(this);
	worker->moveToThread(thread);
	thread->start();
	QString error;
	QMetaObject::invokeMethod(worker, [this, port, &error] { error = worker->listen(port); },
				  Qt::BlockingQueuedConnection);
	ok = error.isEmpty();
	errorText = error;
	if (ok)
		blog(LOG_INFO, "[obsMix RTSP] server on port %d", int(port));
	else
		blog(LOG_WARNING, "[obsMix RTSP] port %d: %s", int(port), error.toUtf8().constData());
}

RtspServer::~RtspServer()
{
	RtspServerWorker *w = worker;
	QMetaObject::invokeMethod(w, [w] { delete w; }, Qt::BlockingQueuedConnection);
	thread->quit();
	thread->wait(3000);
	delete thread;
}

void RtspServer::addStream(const QString &path, const StreamInfo &info)
{
	RtspServerWorker *w = worker;
	QMetaObject::invokeMethod(w, [w, path, info] { w->addStream(path, info); }, Qt::QueuedConnection);
}

void RtspServer::removeStream(const QString &path)
{
	RtspServerWorker *w = worker;
	QMetaObject::invokeMethod(w, [w, path] { w->removeStream(path); }, Qt::QueuedConnection);
	setReceivers(path, 0);
}

void RtspServer::sendVideo(const QString &path, const uint8_t *data, size_t size, int64_t ptsUs, bool keyframe)
{
	Packet p;
	p.path = path;
	p.video = true;
	p.data = QByteArray(reinterpret_cast<const char *>(data), qsizetype(size));
	p.ptsUs = ptsUs;
	p.keyframe = keyframe;
	worker->queue(std::move(p));
}

void RtspServer::sendAudio(const QString &path, const uint8_t *data, size_t size, int64_t ptsUs)
{
	Packet p;
	p.path = path;
	p.video = false;
	p.data = QByteArray(reinterpret_cast<const char *>(data), qsizetype(size));
	p.ptsUs = ptsUs;
	worker->queue(std::move(p));
}

int RtspServer::receivers(const QString &path) const
{
	std::lock_guard<std::mutex> lock(countMutex);
	auto it = counts.find(path);
	return it == counts.end() ? 0 : it->second;
}

void RtspServer::setReceivers(const QString &path, int count)
{
	std::lock_guard<std::mutex> lock(countMutex);
	counts[path] = count;
}

QString RtspServer::urlFor(const QString &path) const
{
	QString host = QStringLiteral("127.0.0.1");
	for (const QNetworkInterface &nif : QNetworkInterface::allInterfaces()) {
		if (!(nif.flags() & QNetworkInterface::IsUp) || (nif.flags() & QNetworkInterface::IsLoopBack) ||
		    nif.type() == QNetworkInterface::Virtual)
			continue;
		bool found = false;
		for (const QNetworkAddressEntry &e : nif.addressEntries())
			if (e.ip().protocol() == QAbstractSocket::IPv4Protocol && !e.ip().isLoopback()) {
				host = e.ip().toString();
				found = true;
				break;
			}
		if (found)
			break;
	}
	return QStringLiteral("rtsp://%1:%2/%3").arg(host).arg(listenPort).arg(path);
}

std::shared_ptr<RtspServer> RtspServer::current()
{
	std::lock_guard<std::mutex> lock(currentMutex);
	return currentServer.lock();
}

void RtspServer::setCurrent(const std::shared_ptr<RtspServer> &server)
{
	std::lock_guard<std::mutex> lock(currentMutex);
	currentServer = server;
}
