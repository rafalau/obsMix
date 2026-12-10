#include "AudioOut.hpp"

#include <QAudioFormat>
#include <QAudioSink>
#include <QMediaDevices>

#include <algorithm>
#include <cstring>

namespace {
constexpr int Rate = 48000;
constexpr size_t RingSamples = size_t(Rate) * 2 / 2;   // 0.5 s of room
constexpr size_t MaxQueued = size_t(Rate) * 2 * 15 / 100; // over 150 ms queued: drop the oldest (stay with the picture)
} // namespace

AudioOut::AudioOut(QObject *parent) : QIODevice(parent), ring(RingSamples, 0.0f) {}

AudioOut::~AudioOut()
{
	stop();
}

bool AudioOut::start()
{
	QAudioFormat format;
	format.setSampleRate(Rate);
	format.setChannelCount(2);
	format.setSampleFormat(QAudioFormat::Float);
	const QAudioDevice device = QMediaDevices::defaultAudioOutput();
	if (device.isNull())
		return false;
	{
		std::lock_guard<std::mutex> l(lock);
		head = count = 0;
	}
	open(QIODevice::ReadOnly);
	sink = std::make_unique<QAudioSink>(device, format);
	sink->setBufferSize(Rate * 2 * int(sizeof(float)) / 20); // 50 ms
	sink->start(this);
	return true;
}

void AudioOut::stop()
{
	if (sink) {
		sink->stop();
		sink.reset();
	}
	close();
}

void AudioOut::push(const float *samples, int frames)
{
	std::lock_guard<std::mutex> l(lock);
	size_t n = size_t(frames) * 2;
	if (n > ring.size()) {
		samples += n - ring.size();
		n = ring.size();
	}
	for (size_t i = 0; i < n; i++)
		ring[(head + count + i) % ring.size()] = samples[i];
	count += n;
	if (count > MaxQueued) {
		const size_t drop = count - MaxQueued;
		head = (head + drop) % ring.size();
		count -= drop;
	}
}

qint64 AudioOut::readData(char *data, qint64 maxSize)
{
	auto *out = reinterpret_cast<float *>(data);
	const size_t want = size_t(maxSize) / sizeof(float) / 2 * 2;
	std::lock_guard<std::mutex> l(lock);
	const size_t have = std::min(want, count);
	for (size_t i = 0; i < have; i++)
		out[i] = ring[(head + i) % ring.size()];
	head = (head + have) % ring.size();
	count -= have;
	std::fill(out + have, out + want, 0.0f); // dry: silence, the sink keeps running
	return qint64(want * sizeof(float));
}

qint64 AudioOut::bytesAvailable() const
{
	return qint64(Rate) * 2 * qint64(sizeof(float)) + QIODevice::bytesAvailable(); // always something (silence when dry)
}
