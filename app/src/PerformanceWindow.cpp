#include "PerformanceWindow.hpp"
#include "AppWindow.hpp"

#include "Engine.hpp"
#include "SrtLink.hpp"
#include "SystemStats.hpp"

#include <obs.h>
#include <util/platform.h>

#include <QCoreApplication>
#include <QDateTime>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>

namespace {

QPointer<PerformanceWindow> openWindow;
const QDateTime startedAt = QDateTime::currentDateTime();

QString bytesText(qint64 bytes)
{
	if (bytes < 0)
		return QStringLiteral("—");
	const double mb = double(bytes) / (1024.0 * 1024.0);
	return mb < 1024 ? QStringLiteral("%1 MB").arg(std::lround(mb)) : QStringLiteral("%1 GB").arg(mb / 1024.0, 0, 'f', 1);
}

QString percent(double v)
{
	return v < 0 ? QStringLiteral("—") : QStringLiteral("%1 %").arg(v, 0, 'f', 1);
}

// A bar from 0 to 100 %: green, then yellow from 70 %, red from 90 %.
QString bar(double v)
{
	if (v < 0)
		return QString();
	const int w = int(std::clamp(v, 0.0, 100.0) * 1.6);
	const char *colour = v >= 90 ? "#E03030" : v >= 70 ? "#E0B000" : "#2EA043";
	return QStringLiteral("<table cellspacing=0 cellpadding=0><tr><td width=%1 height=8 bgcolor='%2'></td>"
			      "<td width=%3 bgcolor='#3A3F47'></td></tr></table>")
		.arg(std::max(w, 1))
		.arg(QLatin1String(colour))
		.arg(std::max(160 - w, 1));
}

QString row(const QString &name, const QString &value, const QString &extra = QString())
{
	return QStringLiteral("<tr><td style='color:#A8B0BA; padding-right:18px'>%1</td><td><b>%2</b></td><td style='padding-left:14px'>%3</td></tr>")
		.arg(name, value, extra);
}

QString section(const QString &title)
{
	return QStringLiteral("<tr><td colspan=3 style='padding-top:14px; color:#A994FF; font-size:15px'><b>%1</b></td></tr>").arg(title);
}

QString lost(quint64 lostFrames, quint64 total)
{
	if (!total)
		return QString::number(lostFrames);
	const double p = 100.0 * double(lostFrames) / double(total);
	const QString text = QStringLiteral("%1 of %2 (%3 %)").arg(lostFrames).arg(total).arg(p, 0, 'f', 2);
	return lostFrames ? QStringLiteral("<span style='color:#FF5050'>%1</span>").arg(text) : text;
}

} // namespace

void PerformanceWindow::showWindow(Engine *engine, const SystemStats *stats, QWidget *parent)
{
	if (!openWindow)
		openWindow = new PerformanceWindow(engine, stats, parent);
	AppWindow::show(openWindow);
}

PerformanceWindow::PerformanceWindow(Engine *engine_, const SystemStats *stats_, QWidget *parent)
	: QDialog(parent), engine(engine_), stats(stats_)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(tr("Performance"));
	resize(720, 760);
	setStyleSheet(QStringLiteral("QDialog { background: #1E2227; } QLabel { color: #E6E9ED; font-size: 13px; }"));
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 10);
	auto *scroll = new QScrollArea(this);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	body = new QLabel(scroll);
	body->setTextFormat(Qt::RichText);
	body->setAlignment(Qt::AlignTop | Qt::AlignLeft);
	body->setContentsMargins(18, 8, 18, 8);
	body->setTextInteractionFlags(Qt::TextSelectableByMouse);
	scroll->setWidget(body);
	l->addWidget(scroll, 1);
	auto *close = new QPushButton(tr("Close"), this);
	close->setFixedWidth(110);
	connect(close, &QPushButton::clicked, this, &QDialog::close);
	// Frames lost count again from now (the status bar's Drops too).
	auto *reset = new QPushButton(tr("Reset Statistics"), this);
	connect(reset, &QPushButton::clicked, this, [this] {
		engine->resetFrameStats();
		refresh();
	});
	auto *buttons = new QHBoxLayout;
	buttons->addSpacing(12);
	buttons->addWidget(reset);
	buttons->addStretch();
	buttons->addWidget(close);
	buttons->addSpacing(12);
	l->addLayout(buttons);

	auto *timer = new QTimer(this);
	timer->setInterval(1000);
	connect(timer, &QTimer::timeout, this, &PerformanceWindow::refresh);
	timer->start();
	sinceLast.start();
	refresh();
}

PerformanceWindow::~PerformanceWindow()
{
	if (diskThread.joinable())
		diskThread.join();
}

void PerformanceWindow::refresh()
{
	// Free space where recordings go: read off the UI thread (it may be a network drive).
	if (!diskBusy.exchange(true)) {
		if (diskThread.joinable())
			diskThread.join();
		const QString folder = engine->recordingSettings().folder;
		diskThread = std::thread([this, folder] {
			const QStorageInfo info(folder);
			diskFree = info.isValid() ? info.bytesAvailable() : -1;
			diskTotal = info.isValid() ? info.bytesTotal() : -1;
			diskBusy = false;
		});
	}

	const SystemStats::Values sys = stats ? stats->latest() : SystemStats::Values{};
	const double seconds = std::max(0.001, double(sinceLast.restart()) / 1000.0);
	QString html = QStringLiteral("<table cellspacing=0 cellpadding=3>");

	// The computer.
	html += section(tr("System"));
	html += row(tr("Computer"), QSysInfo::prettyProductName() + QStringLiteral(" · ") + QSysInfo::currentCpuArchitecture());
	html += row(tr("Graphics card"), engine->gpuName());
	html += row(tr("CPU obsMix"), percent(sys.cpuProcess), bar(sys.cpuProcess));
	html += row(tr("CPU total"), percent(sys.cpuTotal), bar(sys.cpuTotal));
	if (sys.gpus.empty()) {
		html += row(tr("GPU obsMix"), percent(-1), bar(-1));
		html += row(tr("GPU total"), percent(-1), bar(-1));
	}
	for (const SystemStats::Values::Gpu &g : sys.gpus) {
		const QString card = sys.gpus.size() > 1 ? g.name.toHtmlEscaped() + QLatin1Char(' ') : QString();
		html += row(tr("GPU %1obsMix").arg(card), percent(g.process), bar(g.process));
		html += row(tr("GPU %1total").arg(card), percent(g.total), bar(g.total));
	}
	html += row(tr("Video memory obsMix"), bytesText(sys.gpuMemory));
	const qint64 total = qint64(os_get_sys_total_size());
	const qint64 free = sys.ramAvailable >= 0 ? sys.ramAvailable : qint64(os_get_sys_free_size());
	const double usedRam = total > 0 ? 100.0 * double(total - free) / double(total) : -1;
	html += row(tr("RAM obsMix"), bytesText(sys.ram));
	html += row(tr("RAM system"), QStringLiteral("%1 of %2 (%3 free)").arg(bytesText(total - free), bytesText(total), bytesText(free)), bar(usedRam));
	if (free >= 0 && free < 1024LL * 1024 * 1024)
		html += row(QString(), QStringLiteral("<span style='color:#FF5050'>%1</span>").arg(tr("Less than 1 GB of RAM free: close other programs")));
	const qint64 up = startedAt.secsTo(QDateTime::currentDateTime());
	html += row(tr("obsMix running for"), QStringLiteral("%1:%2:%3").arg(up / 3600).arg((up / 60) % 60, 2, 10, QLatin1Char('0')).arg(up % 60, 2, 10, QLatin1Char('0')));

	// Video.
	const Engine::FrameStats st = engine->shownFrameStats();
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	const double target = ovi.fps_den ? double(ovi.fps_num) / double(ovi.fps_den) : 0;
	const double frameMs = double(obs_get_average_frame_time_ns()) / 1e6;
	const double budget = target > 0 ? 1000.0 / target : 0;
	html += section(tr("Video"));
	html += row(tr("Format"), QStringLiteral("%1 (%2x%3)").arg(engine->formatLabel()).arg(engine->baseWidth()).arg(engine->baseHeight()));
	html += row(tr("Frame rate"), QStringLiteral("%1 / %2").arg(obs_get_active_fps(), 0, 'f', 2).arg(target, 0, 'f', 2));
	html += row(tr("Render time"), QStringLiteral("%1 ms of %2 ms").arg(frameMs, 0, 'f', 2).arg(budget, 0, 'f', 1),
		    bar(budget > 0 ? 100.0 * frameMs / budget : -1));
	html += row(tr("Frames lost: render"), lost(st.renderLagged, st.rendered));
	html += row(QString(), QStringLiteral("<span style='color:#A8B0BA'>%1</span>").arg(tr("the graphics card did not finish in time")));
	html += row(tr("Frames lost: encoding"), lost(st.encodeSkipped, st.encoded));
	html += row(QString(), QStringLiteral("<span style='color:#A8B0BA'>%1</span>").arg(tr("the encoder (CPU / NVENC) did not keep up")));
	html += row(tr("Frames lost: outputs"), QString::number(st.outputDropped));
	html += row(QString(), QStringLiteral("<span style='color:#A8B0BA'>%1</span>").arg(tr("network or disk too slow")));

	// Outputs.
	html += section(tr("Outputs"));
	bool any = false;
	for (const Engine::OutputReport &o : engine->outputReport()) {
		if (!o.active) {
			lastBytes.erase(o.name);
			continue;
		}
		any = true;
		QString value = tr("on");
		if (o.bytes) {
			const auto it = lastBytes.find(o.name);
			if (it != lastBytes.end() && o.bytes >= it->second)
				value = QStringLiteral("%1 kb/s").arg(std::lround(double(o.bytes - it->second) * 8.0 / 1000.0 / seconds));
			lastBytes[o.name] = o.bytes;
			value += QStringLiteral(" · ") + bytesText(qint64(o.bytes));
		}
		QString extra = tr("lost: %1").arg(lost(quint64(o.dropped), quint64(o.total)));
		if (o.congestion > 0.05f)
			extra += QStringLiteral(" · <span style='color:#FF5050'>%1</span>").arg(tr("network congested %1 %").arg(std::lround(o.congestion * 100)));
		html += row(o.name, value, extra);
		if (!o.detail.isEmpty())
			html += row(QString(), QStringLiteral("<span style='color:#A8B0BA'>%1</span>").arg(o.detail.toHtmlEscaped()));
	}
	if (!any)
		html += row(tr("None running"), QString());
	const qint64 dFree = diskFree, dTotal = diskTotal;
	html += row(tr("Recording disk"), dFree < 0 ? QStringLiteral("—") : tr("%1 free of %2").arg(bytesText(dFree), bytesText(dTotal)),
		    bar(dTotal > 0 ? 100.0 * double(dTotal - dFree) / double(dTotal) : -1));
	html += row(QString(), QStringLiteral("<span style='color:#A8B0BA'>%1</span>").arg(engine->recordingSettings().folder.toHtmlEscaped()));

	// SRT: each connection, as libsrt sees it (SrtLink::Report). Lost packets that were resent in time do no harm;
	// "too late" ones are a broken picture on the other side (sending) or here (receiving).
	const std::vector<SrtLink::Report> links = SrtLink::reports();
	if (!links.empty()) {
		html += section(tr("SRT network"));
		const QString grey = QStringLiteral("<span style='color:#A8B0BA'>%1</span>");
		for (const SrtLink::Report &l : links) {
			const QString who = QString::fromStdString(l.label).toHtmlEscaped() + QStringLiteral(" · ") +
					    (l.sending ? tr("sending") : tr("receiving"));
			html += row(who, QStringLiteral("%1 Mbps · %2").arg(l.mbps, 0, 'f', 1).arg(l.sending ? tr("%n packets sent", "", int(std::min<int64_t>(l.packets, INT32_MAX)))
														 : tr("%n packets received", "", int(std::min<int64_t>(l.packets, INT32_MAX)))),
				    tr("round trip %1 ms · latency %2 ms").arg(std::lround(l.rttMs)).arg(l.latencyMs));
			const QString lostText = tr("%1 lost, %2 resent").arg(l.lost).arg(l.resent);
			const QString lateText = l.tooLateRecent > 0
							 ? QStringLiteral("<span style='color:#FF5050; font-weight:600'>%1</span>")
								   .arg(tr("%1 too late in the last 10 s: the picture breaks").arg(l.tooLateRecent))
						 : l.tooLate > 0 ? QStringLiteral("<span style='color:#FFB020'>%1</span>").arg(tr("%1 too late since it connected").arg(l.tooLate))
								 : QStringLiteral("<span style='color:#4ADE80'>%1</span>").arg(tr("nothing arrived too late"));
			html += row(QString(), lostText + (l.lostRecent ? tr(" (%1 in the last 10 s)").arg(l.lostRecent) : QString()), lateText);
		}
		html += row(QString(), grey.arg(tr("Lost packets are resent; only the ones too late break the picture. Many too late: raise the "
						   "Latency (both sides) or lower the bitrate.")));
	}

	// Inputs.
	html += section(tr("Inputs"));
	const auto &inputs = engine->inputs();
	int offline = 0;
	for (const auto &in : inputs)
		if (in->source && !obs_source_get_width(in->source) && obs_source_get_output_flags(in->source) & OBS_SOURCE_VIDEO)
			offline++;
	html += row(tr("Inputs"), QString::number(inputs.size()));
	html += row(tr("Without picture"), QString::number(offline), offline ? tr("(offline, not started or audio only)") : QString());
	html += QStringLiteral("</table>");
	body->setText(html);
}
