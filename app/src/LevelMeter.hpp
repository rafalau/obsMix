#pragma once

// A thin stereo level meter (VU) without scale or fader, as the program of reference shows it: beside the
// picture of each input that has sound and beside the transition buttons for the Master. Reads its levels
// (peak dBFS, left / right) from a function; all meters are redrawn by one shared timer (50 ms), and only
// when what they show changed.

#include <QWidget>

#include <functional>
#include <utility>

class LevelMeter : public QWidget {
	Q_OBJECT

public:
	using Source = std::function<std::pair<float, float>()>;

	explicit LevelMeter(QWidget *parent = nullptr);
	~LevelMeter() override;

	void setSource(Source source);
	void setDimmed(bool on); // muted: grey bars

protected:
	void paintEvent(QPaintEvent *event) override;

private:
	void tick();

	Source source;
	float shown[2] = {-100.0f, -100.0f}; // what is drawn (falls back slowly)
	bool dimmed = false;
};
