// --selftest: what the Program really shows while a List on air is moved by the operator: Next (the
// item open ahead), Previous and a jump to any item (opened at that moment). Read on the Program
// output itself, every frame, on the video thread (a small copy): per switch, black frames, how long
// the old picture stays, and the longest still picture once the new video shows (a video that
// "starts paused"). The test videos move on every frame and each has its own tint, so a repeated
// frame is a stall and the tint says which video is on air. The Master is captured for the gap in
// the sound. As the reference program does: never black, the new video runs as soon as it shows.
// OBSMIX_SELFTEST_ONLY=listmotion runs only these.

#include "SelfTest.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"

#include <obs.h>
#include <util/platform.h>

#include <QFile>
#include <QTimer>

#include <atomic>
#include <cmath>

namespace {

constexpr uint32_t ProbeW = 192, ProbeH = 108;

struct Sample {
	uint64_t ts;   // output frame time (os_gettime_ns clock)
	uint64_t hash; // of the luma
	float luma;    // mean, 0-255
	float u, v;    // mean chroma: which video (each test video has its own tint)
	uint64_t seen; // os_gettime_ns when the frame reached here
};

struct Probe {
	std::vector<Sample> samples = std::vector<Sample>(30 * 120); // 2 minutes at 30 fps
	std::atomic<size_t> count{0};
};

Probe *probe = nullptr;

void onFrame(void *, struct video_data *frame)
{
	Probe *p = probe;
	if (!p)
		return;
	const size_t i = p->count.load(std::memory_order_relaxed);
	if (i >= p->samples.size())
		return;
	uint64_t h = 1469598103934665603ULL;
	uint64_t sum = 0;
	for (uint32_t y = 0; y < ProbeH; y++) {
		const uint8_t *row = frame->data[0] + size_t(y) * frame->linesize[0];
		for (uint32_t x = 0; x < ProbeW; x++) {
			h = (h ^ row[x]) * 1099511628211ULL;
			sum += row[x];
		}
	}
	uint64_t su = 0, sv = 0;
	for (uint32_t y = 0; y < ProbeH / 2; y++) {
		const uint8_t *ru = frame->data[1] + size_t(y) * frame->linesize[1];
		const uint8_t *rv = frame->data[2] + size_t(y) * frame->linesize[2];
		for (uint32_t x = 0; x < ProbeW / 2; x++) {
			su += ru[x];
			sv += rv[x];
		}
	}
	const double chroma = double(ProbeW / 2) * double(ProbeH / 2);
	p->samples[i] = {frame->timestamp, h, float(double(sum) / (ProbeW * ProbeH)), float(double(su) / chroma),
			 float(double(sv) / chroma), os_gettime_ns()};
	p->count.store(i + 1, std::memory_order_release);
}

struct Switch {
	uint64_t at;   // os_gettime_ns when the operator acted
	int target;    // item index
	QString kind;  // Next / Previous / Jump
};

} // namespace

void SelfTest::addListMotionChecks()
{
	// Three videos (each its own tint): the two test videos and a third one given after them
	// (--selftest <video1> <video2> [photo] [video3]).
	QString third;
	for (int i = 2; i < files.size() && third.isEmpty(); i++)
		if (!Engine::isImageFile(files[i]))
			third = files[i];
	if (files.size() < 2 || third.isEmpty())
		return;
	auto switches = std::make_shared<std::vector<Switch>>();
	auto audioStart = std::make_shared<uint64_t>(0);
	add(0, [this, third] {
		motionList = engine->addListInput(QStringLiteral("selftest list motion"), {files[0], files[1], third});
		if (motionList)
			engine->cutDirect(motionList);
	});
	add(1000, [this] {
		if (motionList && !engine->isPlaying(motionList))
			engine->togglePlay(motionList);
	});
	add(1500, [this, audioStart] {
		probe = new Probe;
		struct video_scale_info conv = {VIDEO_FORMAT_I420, ProbeW, ProbeH, VIDEO_RANGE_PARTIAL, VIDEO_CS_709};
		obs_add_raw_video_callback(&conv, onFrame, nullptr);
		engine->audio()->startCapture(40);
		*audioStart = engine->audio()->mixNow(); // the capture starts at this mix time
	});
	// What an operator does: forward, back, back again, jumps, the same item again.
	struct Move {
		const char *kind;
		int target; // -1: Next, -2: Previous
	};
	static const Move moves[] = {{"Next", -1},     {"Previous", -2}, {"Next", -1},     {"Next", -1},
				     {"Previous", -2}, {"Previous", -2}, {"Jump", 2},      {"Jump", 0},
				     {"Jump", 1},      {"Previous", -2}, {"Jump", 2},      {"Previous", -2}};
	for (const Move &m : moves) {
		add(2500, [this, switches, m] {
			if (!motionList)
				return;
			const int from = motionList->listIndex;
			int target = m.target;
			if (target == -1)
				target = (from + 1) % 3;
			else if (target == -2)
				target = (from + 2) % 3;
			switches->push_back({os_gettime_ns(), target, QString::fromLatin1(m.kind)});
			if (m.target == -1)
				engine->listNext(motionList);
			else if (m.target == -2)
				engine->listPrevious(motionList);
			else
				engine->listGoTo(motionList, target, true);
		});
	}
	add(2500, [this, switches, audioStart] {
		obs_remove_raw_video_callback(onFrame, nullptr);
		const std::vector<float> audio = engine->audio()->stopCapture();
		Probe *p = probe;
		probe = nullptr;
		const size_t n = p ? p->count.load(std::memory_order_acquire) : 0;
		std::vector<Sample> s;
		if (p)
			s.assign(p->samples.begin(), p->samples.begin() + ptrdiff_t(n));
		delete p;

		// Each item's tint: the frames 1.2-2.2 s after a switch to it (surely that video by then).
		double refU[3] = {}, refV[3] = {};
		int refN[3] = {};
		for (const Switch &w : *switches)
			for (const Sample &x : s)
				if (x.ts >= w.at + 1200000000ULL && x.ts < w.at + 2200000000ULL) {
					refU[w.target] += x.u;
					refV[w.target] += x.v;
					refN[w.target]++;
				}
		auto which = [&](const Sample &x) {
			int best = -1;
			double bestD = 1e9;
			for (int k = 0; k < 3; k++) {
				if (!refN[k])
					continue;
				const double du = x.u - refU[k] / refN[k], dv = x.v - refV[k] / refN[k];
				const double d = du * du + dv * dv;
				if (d < bestD) {
					bestD = d;
					best = k;
				}
			}
			return best;
		};

		QStringList lines;
		int totalBlack = 0;
		double worstStill = 0, worstTake = 0, worstGap = 0;
		const double frameMs = 1001.0 / 30.0;
		for (const Switch &w : *switches) {
			int black = 0;
			double takeMs = -1, stillMs = 0;
			uint64_t lastHash = 0;
			int run = 0;
			for (const Sample &x : s) {
				if (x.ts < w.at || x.ts >= w.at + 1500000000ULL)
					continue;
				if (x.luma < 20.0f)
					black++;
				if (takeMs < 0) {
					if (x.luma >= 20.0f && which(x) == w.target)
						takeMs = double(x.ts - w.at) / 1e6;
					else
						continue;
				}
				// From the new video's first frame: the longest run of the same frame (a stall).
				run = x.hash == lastHash ? run + 1 : 0;
				lastHash = x.hash;
				if (x.ts < w.at + 1000000000ULL)
					stillMs = std::max(stillMs, (run + 1) * frameMs);
			}
			// The longest silence (2 ms blocks under 0.01 RMS) in the 700 ms after the switch.
			double gap = 0, srun = 0;
			if (w.at > *audioStart) {
				const size_t from = size_t((w.at - *audioStart) / 1000000ULL) * 48;
				const size_t to = std::min(audio.size(), from + 700 * 48);
				for (size_t i = from; i + 96 <= to; i += 96) {
					double sum = 0.0;
					for (size_t k = i; k < i + 96; k++)
						sum += double(audio[k]) * double(audio[k]);
					srun = std::sqrt(sum / 96.0) < 0.01 ? srun + 2.0 : 0.0;
					gap = std::max(gap, srun);
				}
			}
			totalBlack += black;
			worstStill = std::max(worstStill, stillMs);
			worstTake = std::max(worstTake, takeMs < 0 ? 9999.0 : takeMs);
			worstGap = std::max(worstGap, gap);
			const double atS = w.at > *audioStart ? double(w.at - *audioStart) / 1e9 : -1.0;
			lines << QStringLiteral("at %7 s %1 -> %2: black %3, new picture after %4 ms, longest still %5 ms, silence %6 ms")
					 .arg(w.kind)
					 .arg(w.target + 1)
					 .arg(black)
					 .arg(takeMs, 0, 'f', 0)
					 .arg(stillMs, 0, 'f', 0)
					 .arg(gap, 0, 'f', 0)
					 .arg(atS, 0, 'f', 2);
		}
		if (!s.empty())
			blog(LOG_INFO, "[selftest listmotion] output frame time - arrival: first %lld ms, last %lld ms",
			     ((long long)s.front().ts - (long long)s.front().seen) / 1000000, ((long long)s.back().ts - (long long)s.back().seen) / 1000000);
		for (const QString &l : lines)
			blog(LOG_INFO, "[selftest listmotion] %s", l.toUtf8().constData());
		QString where;
		const int clicks = SelfTest::clickCount(audio, &where);
		if (const QString dump = qEnvironmentVariable("OBSMIX_SELFTEST_DUMP_AUDIO"); !dump.isEmpty()) {
			QFile f(dump); // the Master, float 48 kHz mono-of-what-was-captured, for a closer look
			if (f.open(QIODevice::WriteOnly))
				f.write(reinterpret_cast<const char *>(audio.data()), qint64(audio.size() * sizeof(float)));
		}
		check(QStringLiteral("List no ar: Next/Previous/pulo sem tela preta"), motionList && totalBlack == 0 && !lines.isEmpty(),
		      QStringLiteral("%1 black frames in %2 switches, %3 frames read").arg(totalBlack).arg(lines.size()).arg(n));
		check(QStringLiteral("List no ar: video novo entra rapido e ja andando"), motionList && worstTake <= 250 && worstStill <= 100,
		      QStringLiteral("slowest new picture %1 ms, longest still picture after it %2 ms (a frame is 33 ms)")
			      .arg(worstTake, 0, 'f', 0)
			      .arg(worstStill, 0, 'f', 0));
		check(QStringLiteral("List no ar: som do video novo na hora, sem estalos"), motionList && worstGap <= 200 && clicks == 0,
		      QStringLiteral("longest silence after a switch %1 ms; clicks %2%3").arg(worstGap, 0, 'f', 0).arg(clicks).arg(where));
		if (motionList)
			engine->removeInput(motionList);
		motionList = nullptr;
	});
}
