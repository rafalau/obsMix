#pragma once

#include <QDialog>
#include <QElapsedTimer>

#include <atomic>
#include <map>
#include <memory>
#include <thread>

class Engine;
class QLabel;
class SystemStats;

// The full report of what obsMix and the computer use (the coloured bars button): CPU, GPU and
// memory (obsMix and the whole system), video (frame rate, render time, frames lost and why),
// every recording / stream / network output with its bitrate and losses, free disk space for the
// recording, and the inputs. Refreshed once a second; reading the disk runs on a worker thread.
class PerformanceWindow : public QDialog {
	Q_OBJECT

public:
	static void showWindow(Engine *engine, const SystemStats *stats, QWidget *parent);
	~PerformanceWindow() override;

private:
	PerformanceWindow(Engine *engine, const SystemStats *stats, QWidget *parent);
	void refresh();

	Engine *engine;
	const SystemStats *stats;
	QLabel *body = nullptr;
	QElapsedTimer sinceLast;
	std::map<QString, quint64> lastBytes; // per output, for the bitrate
	std::atomic<qint64> diskFree{-1}, diskTotal{-1};
	std::atomic<bool> diskBusy{false};
	std::thread diskThread;
};
