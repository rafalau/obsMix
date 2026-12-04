#pragma once

// Live pictures of inputs for Stream Deck keys (Shortcut > "Key shows: Picture of the input", docs/27), as
// the program of reference does. The graphics thread renders each wanted input into a small texture about
// 4 times a second, right after the main picture, and reads it back on the next pass (never waiting for
// the GPU); a worker thread draws the tally border and makes the JPEG the plugins put on the key.

#include <obs.hpp>

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVector>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class DeckPictures {
public:
	static constexpr int Size = 144; // the largest Stream Deck key; smaller keys scale it down

	enum Tally { Idle, Preview, Program };
	struct Wanted {
		QString key; // the input's key (UUID)
		OBSWeakSource source; // what its tile shows (the input's scene)
		Tally tally = Idle;
	};

	DeckPictures();
	~DeckPictures();

	// UI thread: the inputs to show and their tally (cheap; call whenever it may have changed).
	void setWanted(const QVector<Wanted> &wanted);
	// UI thread: the newest JPEG of an input (base64) and a number that changes with each new one; empty
	// before the first.
	QByteArray picture(const QString &key, quint64 *serial = nullptr) const;
	// For the selftest: pictures made so far.
	quint64 made() const;

private:
	struct Slot; // one input on the graphics thread
	static void rendered(void *param);
	void capture();
	void work();

	mutable std::mutex mutex; // wanted, pending, pictures
	QVector<Wanted> wanted;
	bool wantedChanged = false;
	uint64_t lastCapture = 0;
	mutable std::atomic<uint64_t> lastAsked{0}; // the plugin's last read (os_gettime_ns)
	std::vector<std::unique_ptr<Slot>> items; // graphics thread only
	struct Frame {
		QString key;
		Tally tally;
		std::vector<uint8_t> rgba;
	};
	std::vector<Frame> pending; // for the worker
	struct Picture {
		QByteArray jpeg;
		quint64 serial = 0;
	};
	QHash<QString, Picture> pictures;
	quint64 count = 0;
	std::condition_variable wake;
	bool quit = false;
	std::thread worker;
	bool registered = false;
};
