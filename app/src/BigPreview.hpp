#pragma once

#include <QWidget>

class ObsDisplay;
struct Input;

// The input's big preview (the monitor button of an input): one preview inside the
// main window, over everything between the top bar and the bottom bar, in the output's aspect,
// centred, with a thin white border. A click closes it; another input's button shows that input
// instead. Hidden, it draws nothing.
class BigPreview : public QWidget {
	Q_OBJECT

public:
	// `area` is the widget it covers (the central widget); `top` / `bottom` are the bars it stays
	// between.
	BigPreview(QWidget *area, QWidget *top, QWidget *bottom);

	void showInput(Input *input, uint32_t outputWidth, uint32_t outputHeight);
	void close(); // hides it and stops drawing
	Input *input() const { return shown; }

protected:
	bool eventFilter(QObject *watched, QEvent *event) override;

private:
	void place();

	QWidget *area;
	QWidget *top;
	QWidget *bottom;
	ObsDisplay *display = nullptr;
	Input *shown = nullptr;
	double aspect = 16.0 / 9.0;
};
