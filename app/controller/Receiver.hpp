#pragma once

#include <QImage>
#include <QSize>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

// A return (obsMix's Output seen from here, docs/44): NDI, SRT or RTSP, received and decoded on a thread
// of its own, the picture scaled down to what the widget shows. Reconnects by itself when the feed drops.
// Reuses obsMix's own pieces: SrtLink (SRT inputs), the RTSP source's low-delay FFmpeg options, NdiLoad.
class Receiver {
public:
	enum class Kind { Ndi, Srt, Rtsp };
	struct Config {
		Kind kind = Kind::Ndi;
		QString ndiName;    // NDI: the source ("MACHINE (obsMix Output 1)")
		QString url;        // RTSP: rtsp://host:8554/output1
		QString host;       // SRT caller: obsMix's machine
		int port = 9001;    // SRT
		bool listener = false; // SRT: wait for obsMix to call
		int latencyMs = 200;
		QString passphrase;
		bool lowQuality = false; // NDI: the preview stream (less network and CPU)
	};
	// Called on the receive thread: a new picture, or the state in words ("Connecting...", "No signal").
	using PictureFn = std::function<void(const QImage &picture)>;
	using StatusFn = std::function<void(const QString &status)>;
	// Called on the receive thread while the sound is on: 48 kHz stereo float, interleaved.
	using AudioFn = std::function<void(const float *samples, int frames)>;

	Receiver(PictureFn onPicture, StatusFn onStatus, AudioFn onAudio);
	~Receiver();
	void start(const Config &config);
	void stop();
	void setSize(const QSize &size); // the size pictures are scaled to (any thread)
	void setAudio(bool on) { audioOn = on; } // off by default: only decoded while someone listens

	// NDI sources on the network now (found on a thread of its own; empty at first).
	static QStringList ndiSources();
	static bool ndiAvailable(QString *error);

private:
	void run(Config config);
	void runFfmpeg(const Config &config);
	void runNdi(const Config &config);
	QSize wanted() const;

	PictureFn onPicture;
	StatusFn onStatus;
	AudioFn onAudio;
	std::atomic<bool> audioOn{false};
	std::thread worker;
	std::atomic<bool> stopping{false};
	mutable std::mutex sizeMutex;
	QSize size{640, 360};
	QString failure; // why the last connection did not work (receive thread only)
};
