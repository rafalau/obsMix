#pragma once

#include <obs.hpp>

#include <QFrame>
#include <QPushButton>
#include <QWidget>

#include <atomic>
#include <functional>
#include <map>
#include <utility>
#include <vector>

class AudioEngine;
class Engine;
class FlowLayout;
class QDial;
class QLabel;
class QSlider;
struct Input;

using LevelSource = std::function<std::pair<float, float>()>; // peak dBFS left/right

// Channel fader: dB scale, stereo peak meter with hold, and a draggable cap. A double click does nothing more
// than a click (it used to go to 100 %: done by accident on air, it was very loud).
// With the cap hidden it is just a meter (used in the audio settings dialog).
class FaderMeter : public QWidget {
	Q_OBJECT

public:
	explicit FaderMeter(QWidget *parent = nullptr, bool withHandle = true);

	float value() const { return val; }
	void setValue(float deflection);
	void setLevelSource(LevelSource source) { levels = std::move(source); }
	void setWheelEnabled(bool on) { wheel = on; }

	static float dbToDeflection(float db);

signals:
	void valueChanged(float deflection);

protected:
	void paintEvent(QPaintEvent *event) override;
	void mousePressEvent(QMouseEvent *event) override;
	void mouseMoveEvent(QMouseEvent *event) override;
	void wheelEvent(QWheelEvent *event) override;

private:
	QRect track() const;
	int yFor(float deflection) const;
	void setFromY(int y);
	void tick();

	float val = 1.0f;
	bool handle = true;
	bool wheel = true;
	LevelSource levels;
	float shownL = -100.0f, shownR = -100.0f;
	float holdL = -100.0f, holdR = -100.0f;
	qint64 holdTimeL = 0, holdTimeR = 0;
	qint64 lastTick = 0;
};

// Peak levels of one source, from an obs_volmeter (post-fader).
class VolMeterTap {
public:
	explicit VolMeterTap(obs_source_t *source);
	~VolMeterTap();
	std::pair<float, float> levels() const;

private:
	static void updated(void *param, const float magnitude[MAX_AUDIO_CHANNELS], const float peak[MAX_AUDIO_CHANNELS],
			    const float inputPeak[MAX_AUDIO_CHANNELS]);
	OBSVolMeter meter;
	std::atomic<float> left{-100.0f};
	std::atomic<float> right{-100.0f};
	std::atomic<int64_t> lastUpdateMs{0};
};

// Blue vertical "OUTPUTS" / "INPUTS" tab that folds its section.
class SectionTab : public QPushButton {
	Q_OBJECT

public:
	SectionTab(const QString &text, QWidget *parent = nullptr);
	QSize sizeHint() const override;

protected:
	void paintEvent(QPaintEvent *event) override;
};

// One input's channel. A right-click on its name minimizes it to a narrow strip (number and name, as
// the input bar does); a right-click on the strip restores it.
class InputStrip : public QFrame {
	Q_OBJECT

public:
	InputStrip(Engine *engine, Input *input, QWidget *parent = nullptr);
	// The input is going away now, the strip a moment later: its meter must not read the input in between.
	void inputGone();
	~InputStrip() override;

	Input *input() const { return in; }
	void refresh();
	void rebuildBusButtons();

signals:
	void settingsRequested(Input *input);

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	Engine *engine;
	AudioEngine *audio;
	Input *in;
	VolMeterTap *tap = nullptr;
	QLabel *title = nullptr;
	QWidget *body = nullptr;  // buttons and fader
	QWidget *mini = nullptr;  // the minimized channel: number and name going up
	bool miniShown = false;
	FaderMeter *fader = nullptr;
	QPushButton *solo = nullptr;
	QPushButton *follow = nullptr;
	QPushButton *mute = nullptr;
	QWidget *busArea = nullptr;
	std::vector<std::pair<uint32_t, QPushButton *>> busButtons;
};

// Master (bus == -1) or bus A-G.
class OutputStrip : public QFrame {
	Q_OBJECT

public:
	OutputStrip(AudioEngine *audio, int bus, QWidget *parent = nullptr);
	void refresh();

signals:
	void settingsRequested();
	void statsRequested();

private:
	AudioEngine *audio;
	int busIndex;
	QLabel *title = nullptr;
	FaderMeter *fader = nullptr;
	QPushButton *solo = nullptr;
	QPushButton *mute = nullptr;
	QPushButton *toMaster = nullptr;
	QDial *phones = nullptr;
};

class AudioMixer : public QWidget {
	Q_OBJECT

public:
	explicit AudioMixer(Engine *engine, QWidget *parent = nullptr);

	void addInput(Input *input);
	void removeInput(Input *input);
	void refresh();

signals:
	void inputSettingsRequested(Input *input); // a strip's cog
	void outputSettingsRequested();            // an output strip's cog

private:
	void rebuildOutputs();
	void relayout();
	void onConfigChanged();
	void applyVisibility();
	void showStats();

	Engine *engine;
	AudioEngine *audio;
	QWidget *content = nullptr;
	FlowLayout *flow = nullptr;
	SectionTab *outputsTab = nullptr;
	SectionTab *inputsTab = nullptr;
	std::vector<OutputStrip *> outputStrips;
	std::map<Input *, InputStrip *> inputStrips;
	std::vector<Input *> order;
	QString busSignature;
};
