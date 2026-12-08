#include "CallStatsPanel.hpp"

#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>

namespace {

QColor levelColor(VideoCall::Health::Level level)
{
	switch (level) {
	case VideoCall::Health::Good:
		return QColor(0x4C, 0xD9, 0x64);
	case VideoCall::Health::Fair:
		return QColor(0xFF, 0xB0, 0x20);
	case VideoCall::Health::Bad:
		return QColor(0xFF, 0x4D, 0x4D);
	default:
		return QColor(0x9A, 0xA4, 0xAE);
	}
}

} // namespace

// Received (bars, in the colour of how that second was) and sent (line), one second each.
class CallGraph : public QWidget {
public:
	explicit CallGraph(QWidget *parent) : QWidget(parent) { setMinimumSize(300, 96); }
	std::vector<VideoCall::Health::Second> seconds;

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), QColor(0x16, 0x1B, 0x21));
		int top = 500;
		for (const auto &s : seconds)
			top = std::max({top, s.receivedKbps, s.sentKbps});
		top = (top + 499) / 500 * 500;
		const double step = width() / 120.0, h = height() - 18.0;
		auto y = [&](int kbps) { return 18.0 + h - h * kbps / top; };
		const double first = width() - step * double(seconds.size());
		QPainterPath line;
		for (size_t i = 0; i < seconds.size(); i++) {
			const auto &s = seconds[i];
			const double x = first + step * double(i);
			QColor c = levelColor(s.level);
			// A second with nothing received still shows: a full-height mark.
			if (s.receivedKbps == 0) {
				c.setAlpha(60);
				p.fillRect(QRectF(x, 18, step, h), c);
			} else {
				c.setAlpha(170);
				p.fillRect(QRectF(x, y(s.receivedKbps), std::max(1.0, step - 0.6), height() - y(s.receivedKbps)), c);
			}
			const QPointF point(x + step / 2, y(s.sentKbps));
			if (i)
				line.lineTo(point);
			else
				line.moveTo(point);
		}
		p.setRenderHint(QPainter::Antialiasing);
		p.setPen(QPen(QColor(0x6C, 0xB8, 0xFF), 1.5));
		p.drawPath(line);
		QFont f = font();
		f.setPixelSize(11);
		p.setFont(f);
		p.setPen(QColor(0x9A, 0xA4, 0xAE));
		p.drawText(QRectF(6, 2, width() - 12, 14), Qt::AlignLeft, tr("%1 kbps").arg(top));
		p.drawText(QRectF(6, 2, width() - 12, 14), Qt::AlignRight, tr("Last 2 min - bars: received, line: sent"));
	}
};

QLabel *CallStatsPanel::cell(QGridLayout *grid, int column, int row, const QString &name)
{
	auto *title = new QLabel(name, this);
	title->setObjectName("stats");
	auto *value = new QLabel(this);
	value->setMinimumWidth(130);
	value->setStyleSheet("font-weight: 600;");
	grid->addWidget(title, row * 2, column);
	grid->addWidget(value, row * 2 + 1, column);
	return value;
}

CallStatsPanel::CallStatsPanel(QWidget *parent) : QWidget(parent)
{
	auto *grid = new QGridLayout(this);
	grid->setContentsMargins(0, 4, 0, 4);
	grid->setHorizontalSpacing(16);
	grid->setVerticalSpacing(1);
	verdict = cell(grid, 0, 0, tr("Connection"));
	route = cell(grid, 0, 1, tr("Route"));
	video = cell(grid, 1, 0, tr("Receiving picture"));
	audio = cell(grid, 1, 1, tr("Receiving sound"));
	sent = cell(grid, 2, 0, tr("Sending"));
	allowed = cell(grid, 2, 1, tr("Guest may send"));
	loss = cell(grid, 3, 0, tr("Packets missed / lost"));
	roundTrip = cell(grid, 3, 1, tr("Round trip / piling up"));
	graph = new CallGraph(this);
	grid->addWidget(graph, 0, 4, 4, 1);
	grid->setColumnStretch(4, 1);
}

void CallStatsPanel::show(const VideoCall::Health &h)
{
	using Health = VideoCall::Health;
	const bool on = h.level != Health::None;
	const QString none = QStringLiteral("-");
	const bool nothing = on && h.videoKbps == 0 && h.audioKbps == 0;
	verdict->setText(!on ? none : nothing ? tr("Nothing arriving") : h.level == Health::Good ? tr("Good")
								      : h.level == Health::Fair ? tr("Unsteady")
												: tr("Bad"));
	verdict->setStyleSheet(QStringLiteral("font-weight: 600; color: %1;").arg(levelColor(h.level).name()));
	route->setText(!on || h.route.isEmpty() ? none : h.route == QLatin1String("Direct") ? tr("Direct") : tr("Via server"));
	video->setText(on ? tr("%1 kbps  %2x%3  %4 fps").arg(h.videoKbps).arg(h.width).arg(h.height).arg(h.fps) : none);
	audio->setText(on ? tr("%1 kbps").arg(h.audioKbps) : none);
	sent->setText(on ? h.returnLossPercent >= 0 ? tr("%1 kbps (%2 % lost)").arg(h.sentKbps).arg(h.returnLossPercent, 0, 'f', 1)
						    : tr("%1 kbps").arg(h.sentKbps)
			 : none);
	allowed->setText(on ? tr("%1 kbps").arg(h.allowedKbps) : none);
	loss->setText(on ? tr("%1 % / %2 %").arg(h.missedPercent, 0, 'f', 1).arg(h.lostPercent, 0, 'f', 1) : none);
	roundTrip->setText(!on ? none
			       : tr("%1 / %2 ms").arg(h.roundTripMs >= 0 ? tr("%1 ms").arg(h.roundTripMs) : none).arg(h.queueMs));
	graph->seconds = h.history;
	graph->update();
}
