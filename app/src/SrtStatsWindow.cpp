#include "SrtStatsWindow.hpp"
#include "AppWindow.hpp"
#include "SrtLink.hpp"

#include <QGridLayout>
#include <QLabel>
#include <QPainter>
#include <QScrollArea>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace {

const char *Style = R"(
SrtStatsWindow { background: #23262E; }
QLabel { color: #FFFFFF; }
QLabel#stats { color: #9AA4AE; }
QLabel#title { font-size: 15px; font-weight: 600; }
QFrame#card { background: #1B1F26; border: 1px solid #4A5163; border-radius: 6px; }
QFrame#card QLabel { background: transparent; border: none; }
QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; border: none; }
)";

QColor levelColor(int level)
{
	return level == 0 ? QColor(0x4C, 0xD9, 0x64) : level == 1 ? QColor(0xFF, 0xB0, 0x20) : QColor(0xFF, 0x4D, 0x4D);
}

int levelOf(const SrtLink::Report &r)
{
	return r.tooLateRecent > 0 ? 2 : SrtLink::Report::manyLost(r.lostRecent, r.packetsRecent) ? 1 : 0;
}

// Mbps of each second (bars, in the colour of how that second went), the last 2 minutes.
class SrtGraph : public QWidget {
public:
	explicit SrtGraph(QWidget *parent) : QWidget(parent) { setMinimumSize(300, 90); }
	std::vector<SrtLink::Report::Second> seconds;

protected:
	void paintEvent(QPaintEvent *) override
	{
		QPainter p(this);
		p.fillRect(rect(), QColor(0x16, 0x1B, 0x21));
		double top = 1;
		for (const auto &s : seconds)
			top = std::max(top, double(s.mbps));
		top = std::ceil(top);
		const double step = width() / 120.0, h = height() - 18.0;
		const double first = width() - step * double(seconds.size());
		for (size_t i = 0; i < seconds.size(); i++) {
			QColor c = levelColor(seconds[i].level);
			c.setAlpha(170);
			const double bar = h * seconds[i].mbps / top;
			p.fillRect(QRectF(first + step * double(i), 18.0 + h - bar, std::max(1.0, step - 0.6), bar), c);
		}
		QFont f = font();
		f.setPixelSize(11);
		p.setFont(f);
		p.setPen(QColor(0x9A, 0xA4, 0xAE));
		p.drawText(QRectF(6, 2, width() - 12, 14), Qt::AlignLeft, SrtStatsWindow::tr("%1 Mbps").arg(top));
		p.drawText(QRectF(6, 2, width() - 12, 14), Qt::AlignRight, SrtStatsWindow::tr("Last 2 min"));
	}
};

// One connection.
class Card : public QFrame {
public:
	explicit Card(QWidget *parent) : QFrame(parent)
	{
		setObjectName("card");
		auto *grid = new QGridLayout(this);
		grid->setHorizontalSpacing(18);
		grid->setVerticalSpacing(1);
		title = new QLabel(this);
		title->setObjectName("title");
		grid->addWidget(title, 0, 0, 1, 4);
		verdict = cell(grid, 0, 1, SrtStatsWindow::tr("Connection"));
		rate = cell(grid, 1, 1, SrtStatsWindow::tr("Bitrate"));
		roundTrip = cell(grid, 2, 1, SrtStatsWindow::tr("Round trip / latency"));
		packets = cell(grid, 0, 2, SrtStatsWindow::tr("Packets"));
		lost = cell(grid, 1, 2, SrtStatsWindow::tr("Lost / resent"));
		late = cell(grid, 2, 2, SrtStatsWindow::tr("Too late (broken picture)"));
		order = cell(grid, 0, 3, SrtStatsWindow::tr("Out of order (a later packet came first)"), 3);
		graph = new SrtGraph(this);
		grid->addWidget(graph, 1, 3, 4, 1);
		grid->setColumnStretch(3, 1);
	}

	void fill(const SrtLink::Report &r)
	{
		const int level = levelOf(r);
		title->setText(QStringLiteral("%1  ·  %2").arg(QString::fromStdString(r.label), r.sending ? SrtStatsWindow::tr("sending")
													    : SrtStatsWindow::tr("receiving")));
		verdict->setText(level == 0 ? SrtStatsWindow::tr("Good") : level == 1 ? SrtStatsWindow::tr("Unsteady") : SrtStatsWindow::tr("Bad"));
		verdict->setStyleSheet(QStringLiteral("font-weight: 600; color: %1;").arg(levelColor(level).name()));
		rate->setText(SrtStatsWindow::tr("%1 Mbps").arg(r.mbps, 0, 'f', 1));
		roundTrip->setText(SrtStatsWindow::tr("%1 ms / %2 ms").arg(std::lround(r.rttMs)).arg(r.latencyMs));
		const qint64 up = r.seconds;
		packets->setText(SrtStatsWindow::tr("%1 in %2:%3").arg(r.packets).arg(up / 60).arg(up % 60, 2, 10, QLatin1Char('0')));
		lost->setText(SrtStatsWindow::tr("%1 / %2  (last 10 s: %3)").arg(r.lost).arg(r.resent).arg(r.lostRecent));
		late->setText(SrtStatsWindow::tr("%1  (last 10 s: %2)").arg(r.tooLate).arg(r.tooLateRecent));
		late->setStyleSheet(QStringLiteral("font-weight: 600; color: %1;").arg(r.tooLateRecent ? QStringLiteral("#FF4D4D") : QStringLiteral("#FFFFFF")));
		// Receiving: how much the network reorders (packets a gap waits for before asking again).
		order->setText(r.sending ? QStringLiteral("-")
					 : SrtStatsWindow::tr("up to %1 packets apart, waits for %2  ·  %3 came after being asked again")
						   .arg(r.reorderDistance)
						   .arg(r.reorderTolerance)
						   .arg(r.belated));
		graph->seconds = r.history;
		graph->update();
	}

private:
	QLabel *order = nullptr;
	QLabel *cell(QGridLayout *grid, int column, int row, const QString &name, int columns = 1)
	{
		auto *box = new QVBoxLayout;
		box->setSpacing(0);
		auto *caption = new QLabel(name, this);
		caption->setObjectName("stats");
		auto *value = new QLabel(this);
		value->setMinimumWidth(150);
		value->setStyleSheet("font-weight: 600;");
		box->addWidget(caption);
		box->addWidget(value);
		grid->addLayout(box, row, column, 1, columns);
		return value;
	}

	QLabel *title, *verdict, *rate, *roundTrip, *packets, *lost, *late;
	SrtGraph *graph;
};

} // namespace

void SrtStatsWindow::showWindow(QWidget *parent)
{
	auto *w = parent->findChild<SrtStatsWindow *>();
	if (!w)
		w = new SrtStatsWindow(parent);
	AppWindow::show(w);
}

int SrtStatsWindow::level(const QStringList &names)
{
	int worst = 0;
	for (const SrtLink::Report &r : SrtLink::reports()) {
		const QString label = QString::fromStdString(r.label);
		if (!names.isEmpty() && std::none_of(names.begin(), names.end(), [&](const QString &n) { return label.startsWith(n); }))
			continue;
		worst = std::max(worst, levelOf(r));
	}
	return worst;
}

SrtStatsWindow::SrtStatsWindow(QWidget *parent) : QWidget(parent, Qt::Window)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(tr("SRT Connections"));
	setStyleSheet(QString::fromLatin1(Style));
	resize(1000, 560);
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(12, 10, 12, 10);
	auto *info = new QLabel(tr("Every SRT connection open now. Lost packets are sent again; only the ones too late break the "
				   "picture. Many too late: raise the Latency on both sides or lower the bitrate."),
				this);
	info->setObjectName("stats");
	info->setWordWrap(true);
	l->addWidget(info);
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	auto *inner = new QWidget(scroll);
	list = new QVBoxLayout(inner);
	list->setContentsMargins(0, 0, 0, 0);
	list->setSpacing(8);
	empty = new QLabel(tr("No SRT connection now."), inner);
	empty->setObjectName("stats");
	list->addWidget(empty);
	list->addStretch(1);
	scroll->setWidget(inner);
	l->addWidget(scroll, 1);
	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &SrtStatsWindow::refresh);
	timer->start(1000);
	refresh();
}

void SrtStatsWindow::refresh()
{
	const std::vector<SrtLink::Report> reports = SrtLink::reports();
	// One card per connection, in the order they are listed; extra cards go.
	QList<Card *> cards;
	for (int i = 0; i < list->count(); i++)
		if (auto *c = dynamic_cast<Card *>(list->itemAt(i)->widget()))
			cards << c;
	while (cards.size() > int(reports.size()))
		delete cards.takeLast();
	while (cards.size() < int(reports.size())) {
		auto *c = new Card(list->parentWidget());
		list->insertWidget(list->count() - 1, c);
		cards << c;
	}
	for (size_t i = 0; i < reports.size(); i++)
		cards[int(i)]->fill(reports[i]);
	empty->setVisible(reports.empty());
}
