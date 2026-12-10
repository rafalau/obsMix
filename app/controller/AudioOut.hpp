#pragma once

#include <QIODevice>

#include <memory>
#include <mutex>
#include <vector>

class QAudioSink;

// The sound of a Return to the computer's speaker / headphones (off unless the operator turns it on).
// push() comes from the receive thread; the sink pulls on its own: a small ring between them, kept short
// (a monitor must not lag the picture), silence when it runs dry.
class AudioOut : public QIODevice {
	Q_OBJECT
public:
	explicit AudioOut(QObject *parent = nullptr);
	~AudioOut() override;
	bool start(); // false: no output device
	void stop();
	void push(const float *samples, int frames); // 48 kHz stereo float, interleaved (any thread)

protected:
	qint64 readData(char *data, qint64 maxSize) override;
	qint64 writeData(const char *, qint64) override { return -1; }
	qint64 bytesAvailable() const override;

private:
	std::unique_ptr<QAudioSink> sink;
	mutable std::mutex lock;
	std::vector<float> ring;    // interleaved stereo
	size_t head = 0, count = 0; // in samples (frames * 2)
};
