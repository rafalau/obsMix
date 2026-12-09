#pragma once

#include <QWidget>

class QVBoxLayout;
class QLabel;

// SRT connections (the LINK / SRT buttons on top, docs/42): every SRT open now - the obsMix Link inputs and feeds,
// the SRT inputs and outputs - as the Call Manager shows a call: how it is going (Good / Unsteady / Bad), Mbps,
// round trip, latency, packets lost / resent / too late, and the last 2 minutes drawn. Once a second, from what
// each connection measured on its own thread (SrtLink::reports).
class SrtStatsWindow : public QWidget {
	Q_OBJECT

public:
	static void showWindow(QWidget *parent);

	// How the connections are going, for the top bar: 0 all fine, 1 losing packets (resent in time), 2 a picture
	// broke (too late) in the last 10 s. `names`: only the connections whose label starts with one of them.
	static int level(const QStringList &names = {});

private:
	explicit SrtStatsWindow(QWidget *parent);
	void refresh();

	QVBoxLayout *list = nullptr;
	QLabel *empty = nullptr;
};
