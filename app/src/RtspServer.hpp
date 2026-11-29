#pragma once

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <map>
#include <memory>
#include <mutex>

class QThread;
class RtspServerWorker;

// obsMix's own RTSP server (docs/34): other programs pull an output from
// rtsp://<this computer>:<port>/output1 ... /output4, as many receivers at a time as the network
// takes. H.264 (from the encoder, packets as they come: no remuxing) + AAC over RTP, by UDP or
// interleaved in the RTSP connection (TCP), with RTCP sender reports so a receiver keeps sound and
// picture together. A receiver starts at the next keyframe; one that cannot keep up (TCP) skips to
// the next keyframe instead of piling up. Network on a thread of its own; the send* calls only copy
// and queue (called from the encoders' threads).
class RtspServer {
public:
	struct StreamInfo {
		QByteArray sps, pps;   // H.264 parameter sets (no start code)
		QByteArray aacConfig;  // AudioSpecificConfig
		int sampleRate = 48000;
		int channels = 2;
		QString title;
	};

	explicit RtspServer(quint16 port);
	~RtspServer(); // closes every connection and waits for the thread

	bool listening() const { return ok; }
	quint16 port() const { return listenPort; }
	QString error() const { return errorText; }

	// Thread-safe. `path` is the name after the port ("output1").
	void addStream(const QString &path, const StreamInfo &info);
	void removeStream(const QString &path);
	void sendVideo(const QString &path, const uint8_t *data, size_t size, int64_t ptsUs, bool keyframe);
	void sendAudio(const QString &path, const uint8_t *data, size_t size, int64_t ptsUs);
	int receivers(const QString &path) const;

	// rtsp://<first LAN IPv4 address>:<port>/<path>
	QString urlFor(const QString &path) const;

	// The server the RTSP outputs send to (NetOutputs owns it; null when no output uses RTSP).
	static std::shared_ptr<RtspServer> current();
	static void setCurrent(const std::shared_ptr<RtspServer> &server);

private:
	friend class RtspServerWorker;
	void setReceivers(const QString &path, int count);

	quint16 listenPort;
	bool ok = false;
	QString errorText;
	QThread *thread = nullptr;
	RtspServerWorker *worker = nullptr;
	mutable std::mutex countMutex;
	std::map<QString, int> counts;
};
