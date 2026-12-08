#pragma once

#include "VideoCall.hpp"

#include <QWidget>

class QLabel;

// Call Manager: the connection with the guest (docs/25) - what comes and goes, round trip, loss, what
// the guest may send, the route - and the last 2 minutes drawn (a bad moment stays in sight after it).
class CallStatsPanel : public QWidget {
public:
	explicit CallStatsPanel(QWidget *parent);
	void show(const VideoCall::Health &health);

private:
	QLabel *cell(class QGridLayout *grid, int column, int row, const QString &name);
	QLabel *verdict, *video, *audio, *sent, *roundTrip, *loss, *allowed, *route;
	class CallGraph *graph;
};
