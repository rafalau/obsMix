#include "FrameWindow.hpp"
#include "MainWindow.hpp"
#include "SupportWindow.hpp"
#include "InputTriggers.hpp"
#include "Omt.hpp"
#include "PtzPositions.hpp"
#include "SafeAreas.hpp"
#include "Toast.hpp"
#include "Scopes.hpp"
#include "Link.hpp"
#include "SrtLink.hpp"
#include "SrtStatsWindow.hpp"
#include "UpdateWindow.hpp"
#include "Updater.hpp"
#include "WipeDeckWindow.hpp"

#include "AddInputDialog.hpp"
#include "AssetsWindow.hpp"
#include "DataSourcesWindow.hpp"
#include "Shortcuts.hpp"
#include "TitleDesigner.hpp"
#include "Scripts.hpp"
#include "SettingsDialog.hpp"
#include "AudioMixer.hpp"
#include "BigPreview.hpp"
#include "Engine.hpp"
#include "FlowLayout.hpp"
#include "Icons.hpp"
#include "LevelMeter.hpp"
#include "AudioEngine.hpp"
#include "Placeholder.hpp"
#include "InputTile.hpp"
#include "SplitterMemory.hpp"
#include "SystemStats.hpp"
#include "ListPanel.hpp"
#include "MonitorPtz.hpp"
#include "ProjectStore.hpp"
#include "ObsDisplay.hpp"
#include "Theme.hpp"
#include "Version.hpp"
#include "Widgets.hpp"
#include <QEvent>
#include <functional>

#include <QCloseEvent>
#include <QDateTime>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QDesktopServices>
#include <QSettings>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QStyle>
#include <QScreen>
#include <QSettings>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QElapsedTimer>
#include <QSpinBox>
#include <QStandardPaths>
#include <QWindow>
#include <QScrollArea>
#include <QSlider>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {


// The top bar mirrors the monitor row (Preview | transitions | Output) with these values.
constexpr int TransitionColumnWidth = 115; // as wide as Fullscreen (with its arrow) above them
constexpr int MasterMeterWidth = 12; // the Master's level, right of the transition buttons
constexpr int MasterMeterGap = 3;
constexpr int MonitorRowMargin = 6;
constexpr int MonitorRowSpacing = 4;

QPushButton *barButton(const QString &text, QWidget *parent, bool enabled = true)
{
	auto *b = new QPushButton(text, parent);
	b->setObjectName("barButton");
	b->setFocusPolicy(Qt::NoFocus);
	b->setMinimumWidth(70);
	b->setEnabled(enabled);
	return b;
}

// Transport buttons under the monitors (⏮ ⏭ ▶): white glyph on the standard button.
QPushButton *transportButton(Icons::Glyph glyph, QWidget *parent)
{
	auto *b = new QPushButton(parent);
	b->setIcon(Icons::icon(glyph));
	b->setIconSize(QSize(18, 18));
	b->setFixedSize(46, 30);
	b->setFocusPolicy(Qt::NoFocus);
	return b;
}

// Small flat icon in a coloured header (monitor and input headers).
QPushButton *headerIcon(Icons::Glyph glyph, QWidget *parent)
{
	auto *b = new QPushButton(parent);
	b->setIcon(Icons::icon(glyph));
	b->setIconSize(QSize(18, 18));
	b->setFixedSize(26, 24);
	b->setFocusPolicy(Qt::NoFocus);
	b->setStyleSheet("QPushButton { background: transparent; border: none; padding: 0; }"
			 "QPushButton:hover { background: rgba(255,255,255,40); }");
	return b;
}

QWidget *barWidget(QWidget *parent, int height)
{
	auto *w = new QWidget(parent);
	w->setObjectName("bar");
	w->setAttribute(Qt::WA_StyledBackground);
	w->setFixedHeight(height);
	return w;
}

QString timecode(int64_t ms)
{
	if (ms < 0)
		ms = 0;
	int64_t s = ms / 1000;
	return QStringLiteral("%1:%2:%3")
		.arg(s / 3600, 2, 10, QChar('0'))
		.arg((s / 60) % 60, 2, 10, QChar('0'))
		.arg(s % 60, 2, 10, QChar('0'));
}

// Monitor time line: position (white), duration (grey), time left (amber, counting down).
// Time / duration / time left. The time left is yellow; in its last 10 s before a real end (no
// Loop: the end of a video, or of a List) it turns red, blinking while it plays.
QString timeText(int64_t time, int64_t duration, int64_t left, bool ending = false, bool playing = false)
{
	QString colour = QStringLiteral("#FFB347");
	if (ending && left <= 10000) {
		const bool dim = playing && (QDateTime::currentMSecsSinceEpoch() / 400) % 2;
		colour = dim ? QStringLiteral("#5A1414") : QStringLiteral("#FF3030");
	}
	return QStringLiteral("%1<span style=\"color:#6B7681\">&nbsp;&nbsp;|&nbsp;&nbsp;%2&nbsp;&nbsp;|&nbsp;&nbsp;</span>"
			      "<span style=\"color:%4\">&minus;%3</span>")
		.arg(timecode(time), timecode(duration), timecode(left), colour);
}

} // namespace

MainWindow::MainWindow(Engine *engine_, QWidget *parent)
	: QMainWindow(parent), engine(engine_), systemStats(std::make_unique<SystemStats>())
{
	updateTitle();
	connect(engine, &Engine::videoFormatChanged, this, &MainWindow::updateTitle);
	shortcuts = new Shortcuts(engine, this);
	scripts = new Scripts(engine, this);
	new InputTriggers(engine, this); // Input Settings > Triggers (docs/35)
	resize(1600, 950);
	setAcceptDrops(true);

	for (int i = 0; i < 6; i++)
		categoryNames << QString();

	auto *central = new QWidget(this);
	auto *root = new QVBoxLayout(central);
	root->setContentsMargins(0, 0, 0, 0);
	root->setSpacing(0);

	QWidget *topBar = buildTopBar();
	root->addWidget(topBar);

	auto *splitter = new QSplitter(Qt::Vertical, central);
	splitter->setHandleWidth(4);
	splitter->setStyleSheet("QSplitter::handle { background: #1B1D23; border: none; image: none; }"
			       "QSplitter::handle:hover { background: #8B6CFF; }");
	splitter->setChildrenCollapsible(false);

	auto *monitors = new QWidget(splitter);
	auto *monitorsLayout = new QHBoxLayout(monitors);
	monitorsLayout->setContentsMargins(MonitorRowMargin, 4, MonitorRowMargin, 4);
	monitorsLayout->setSpacing(MonitorRowSpacing);
	loadProgramView(); // what the PGM window shows (its gear)
	monitorsLayout->addWidget(buildMonitor(false, previewMonitor), 1);
	monitorsLayout->addWidget(buildTransitionColumn());
	monitorsLayout->addWidget(buildMonitor(true, programMonitor), 1);

	auto *lower = new QWidget(splitter);
	auto *lowerLayout = new QVBoxLayout(lower);
	lowerLayout->setContentsMargins(0, 0, 0, 0);
	lowerLayout->setSpacing(0);
	lowerLayout->addWidget(buildCategoryBar());
	lowerLayout->addWidget(buildInputArea(), 1);
	// Always room for at least one full row of input blocks.
	lower->setMinimumHeight(250);

	splitter->addWidget(monitors);
	splitter->addWidget(lower);
	splitter->setStretchFactor(0, 55);
	splitter->setStretchFactor(1, 45);
	SplitterMemory::keep(splitter, QStringLiteral("window/monitorsShare")); // the height the operator left
	root->addWidget(splitter, 1);

	// A thin, subtle line separates the bottom bar from the inputs above (marks the areas).
	auto *rule = new QWidget(central);
	rule->setFixedHeight(1);
	rule->setAttribute(Qt::WA_StyledBackground);
	rule->setStyleSheet("background: #3A4050;");
	root->addWidget(rule);
	root->addWidget(buildBottomBar());
	setInputsLocked(QSettings().value("inputsLocked", false).toBool());

	status = new QLabel(central);
	status->setObjectName("status");
	status->setFixedHeight(22);
	// "Drops" is a link: a click resets the counters (and the Performance window's).
	status->setTextInteractionFlags(Qt::LinksAccessibleByMouse);
	connect(status, &QLabel::linkActivated, this, [this](const QString &link) {
		if (link == QLatin1String("reset-drops"))
			engine->resetFrameStats();
	});
	connect(engine, &Engine::frameStatsReset, this, [this] {
		lostFramesAt.invalidate(); // no red for losses from before the reset
		lastLostFrames = 0;
		updateStatus();
	});
	root->addWidget(status);

	setCentralWidget(central);
	bigPreview = new BigPreview(central, topBar, rule);

	connect(engine, &Engine::inputsChanged, this, &MainWindow::onInputsChanged);
	connect(engine, &Engine::inputAboutToBeRemoved, this, &MainWindow::onInputRemoved);
	connect(engine, &Engine::stateChanged, this, &MainWindow::refreshState);

	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &MainWindow::refreshTick);
	timer->start(200);

	refreshState();
	updateStatus();
	restoreMixerLayout();
}

// ---------------------------------------------------------------------------
// Layout

QWidget *MainWindow::buildTopBar()
{
	auto *bar = barWidget(this, 40);
	auto *l = new QHBoxLayout(bar);
	// Same side margins and spacing as the monitor row, so the middle section sits exactly
	// above the transition column (Fullscreen over Quick Play).
	l->setContentsMargins(MonitorRowMargin, 3, MonitorRowMargin, 3);
	l->setSpacing(MonitorRowSpacing);

	// Left and right halves ignore their contents' width so both always match the monitors below.
	auto section = [bar] {
		auto *w = new QWidget(bar);
		w->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
		auto *layout = new QHBoxLayout(w);
		layout->setContentsMargins(0, 0, 0, 0);
		layout->setSpacing(6);
		return std::make_pair(w, layout);
	};

	auto [left, ll] = section();
	auto *brand = new QLabel(QStringLiteral("<span style='color:#8B6CFF'>obs</span><span style='color:#FFFFFF'>Mix</span>"), left);
	brand->setStyleSheet("background: transparent; padding: 0 6px 0 10px; font-size: 13pt; font-weight: 800;");
	ll->addWidget(brand);
	auto *preset = new QLabel(tr("PRESET"), left);
	preset->setStyleSheet("background: transparent; padding: 0 4px 0 10px; color: #7A8292; font-size: 8pt; font-weight: 700;");
	ll->addWidget(preset);
	for (const QString &name : {tr("New"), tr("Open"), tr("Save"), tr("Save As"), tr("Last")}) {
		presetButtons.push_back(barButton(name, left, false)); // enabled by setProjectStore()
		ll->addWidget(presetButtons.back());
	}
	ll->addStretch();

	auto *middle = new QWidget(bar);
	middle->setFixedWidth(TransitionColumnWidth + MasterMeterGap + MasterMeterWidth); // over the column below
	auto *ml = new QHBoxLayout(middle);
	ml->setContentsMargins(0, 0, 0, 0);
	ml->setSpacing(1);
	fullscreenButton = barButton(tr("Fullscreen"), middle);
	fullscreenButton->setMinimumWidth(0);
	fullscreenButton->setCheckable(true);
	connect(fullscreenButton, &QPushButton::clicked, this, &MainWindow::toggleFullscreen);
	connect(engine, &Engine::fullscreenRequested, this, [this](int on) {
		if (on < 0 || bool(on) != fullscreenOn())
			toggleFullscreen();
	});
	auto *screens = barButton(QString(), middle);
	screens->setIcon(Icons::icon(Icons::Glyph::CaretDown));
	screens->setIconSize(QSize(14, 14));
	screens->setMinimumWidth(0);
	screens->setFixedWidth(24);
	// Same height as the Fullscreen button (a push button keeps its own height otherwise).
	screens->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
	fullscreenButton->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Expanding);
	screens->setStyleSheet("padding: 0;");
	connect(screens, &QPushButton::clicked, this, [this, screens] { showFullscreenMenu(screens); });
	fullscreenArrow = screens;
	// While the Fullscreen is on, the whole button (and its arrow) is green.
	connect(fullscreenButton, &QPushButton::toggled, this, [this](bool on) {
		const QString lit = QStringLiteral("background: #8B6CFF; border-color: #A994FF; color: #FFFFFF;");
		fullscreenButton->setStyleSheet(on ? lit : QString());
		fullscreenArrow->setStyleSheet(on ? lit + QStringLiteral(" padding: 0;") : QStringLiteral("padding: 0;"));
	});
	ml->addWidget(fullscreenButton, 1);
	ml->addWidget(screens); // the two fill the whole space over the transitions and the Master's meter
	auto [right, rl] = section();
	rl->addStretch();
	// "SRT" while the Output is sent over SRT: orange waiting / connecting, green connected. On the
	// right, so the Fullscreen button keeps its size.
	srtIndicator = barButton(QStringLiteral("SRT"), right);
	srtIndicator->setMinimumWidth(0);
	srtIndicator->setVisible(false);
	connect(srtIndicator, &QPushButton::clicked, this, [this] { SrtStatsWindow::showWindow(this); });
	rl->addWidget(srtIndicator);
	// "LINK" while this obsMix receives another one or sends to one (obsMix Link, docs/42): green all well, orange
	// connecting or losing packets (resent in time), red down or a broken picture in the last 10 s.
	new LinkManager(engine, this);
	linkIndicator = barButton(QStringLiteral("LINK"), right);
	linkIndicator->setMinimumWidth(0);
	linkIndicator->setVisible(false);
	connect(linkIndicator, &QPushButton::clicked, this, [this] { SrtStatsWindow::showWindow(this); });
	rl->addWidget(linkIndicator);
	// "UPDATE" when a newer obsMix is out (docs/43): nothing happens until the operator chooses.
	auto *updater = new Updater(this);
	updateIndicator = barButton(tr("UPDATE"), right);
	updateIndicator->setMinimumWidth(0);
	updateIndicator->setVisible(false);
	updateIndicator->setStyleSheet(QStringLiteral("background: #1F6FEB; color: #FFFFFF; border: none; padding: 0 8px; font-weight: 600;"));
	connect(updateIndicator, &QPushButton::clicked, this, [this] { showUpdates(false); });
	connect(updater, &Updater::checked, this, [this, updater] { updateIndicator->setVisible(updater->available()); });
	rl->addWidget(updateIndicator);
	auto *pause = barButton(tr("Pause Inputs"), right);
	connect(pause, &QPushButton::clicked, engine, &Engine::pauseAll);
	rl->addWidget(pause);
	auto *settingsButton = barButton(tr("Settings"), right);
	connect(settingsButton, &QPushButton::clicked, this, [this] { showSettings(SettingsDialog::Display); });
	rl->addWidget(settingsButton);
	auto *help = barButton(QStringLiteral("?"), right);
	help->setMinimumWidth(30);
	connect(help, &QPushButton::clicked, this, [this, help] {
		QMenu menu(this);
		menu.addAction(tr("Check for Updates..."), this, [this] { showUpdates(true); });
		if (SupportWindow::available())
			menu.addAction(tr("Support obsMix..."), this, [this] { SupportWindow::show(this); });
		menu.addAction(tr("About obsMix"), this, [this] {
			QMessageBox::about(this, QStringLiteral("obsMix"),
					   tr("obsMix %1 — live production switcher built on libobs (OBS Studio).\n"
					      "Free software, GPL-2.0 licence.")
						   .arg(QStringLiteral(OBSMIX_VERSION)));
		});
		menu.exec(help->mapToGlobal(QPoint(0, help->height())));
	});
	rl->addWidget(help);

	l->addWidget(left, 1);
	l->addWidget(middle);
	l->addWidget(right, 1);
	return bar;
}

namespace {

// Runs `onResize` whenever `widget` changes size.
class ResizeWatcher : public QObject {
public:
	ResizeWatcher(QWidget *widget, std::function<void()> onResize) : QObject(widget), run(std::move(onResize))
	{
		widget->installEventFilter(this);
	}
	bool eventFilter(QObject *, QEvent *event) override
	{
		if (event->type() == QEvent::Resize)
			run();
		return false;
	}

private:
	std::function<void()> run;
};

void watchResize(QWidget *widget, std::function<void()> onResize)
{
	new ResizeWatcher(widget, std::move(onResize));
}

} // namespace

QWidget *MainWindow::buildMonitor(bool program, Monitor &m)
{
	auto *w = new QWidget(this);
	auto *l = new QVBoxLayout(w);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(0);

	m.header = new QWidget(w);
	m.header->setFixedHeight(32);
	m.header->setAttribute(Qt::WA_StyledBackground);
	auto *hl = new QHBoxLayout(m.header);
	hl->setContentsMargins(0, 0, 4, 0);
	m.title = new QLabel(m.header);
	m.title->setObjectName("monitorHeader");
	m.title->setStyleSheet("background: transparent;");
	hl->addWidget(m.title, 1);
	// Header icons: colour correction, layers/position, input settings.
	auto *colour = headerIcon(Icons::Glyph::ColourBars, m.header);
	auto *layout = headerIcon(Icons::Glyph::Layout, m.header);
	auto *gear = headerIcon(Icons::Glyph::Gear, m.header);
	// Waveform / vectorscope over this monitor (one mode at a time), remembered per monitor.
	{
		const QString key = program ? QStringLiteral("monitor/program/scope") : QStringLiteral("monitor/preview/scope");
		auto mode = std::make_shared<int>(std::clamp(QSettings().value(key, 0).toInt(), 0, int(Scopes::ModeCount) - 1));
		auto markIcon = [colour, mode] {
			colour->setStyleSheet(*mode ? "QPushButton { background: rgba(255,255,255,70); border: none; padding: 0; border-radius: 3px; }"
						    : "QPushButton { background: transparent; border: none; padding: 0; }"
						      "QPushButton:hover { background: rgba(255,255,255,40); }");
		};
		markIcon();
		m.scope = mode;
		connect(colour, &QPushButton::clicked, this, [this, colour, mode, key, markIcon, program] {
			QMenu menu(this);
			QAction *title = menu.addAction(tr("Waveform Monitor"));
			title->setEnabled(false);
			menu.addSeparator();
			for (int i = 0; i < int(Scopes::ModeCount); i++) {
				QAction *a = menu.addAction(Scopes::name(Scopes::Mode(i)));
				a->setCheckable(true);
				a->setChecked(*mode == i);
				a->setData(i);
			}
			QAction *chosen = menu.exec(colour->mapToGlobal(QPoint(0, colour->height())));
			if (!chosen || !chosen->data().isValid())
				return;
			*mode = chosen->data().toInt();
			QSettings().setValue(key, *mode);
			markIcon();
			(program ? programMonitor : previewMonitor).display->setScope(*mode);
		});
	}
	// Safe areas over this monitor (several at once), remembered per monitor.
	{
		const QString key = program ? QStringLiteral("monitor/program/safeAreas") : QStringLiteral("monitor/preview/safeAreas");
		auto flags = std::make_shared<uint32_t>(QSettings().value(key, 0u).toUInt());
		auto markIcon = [layout, flags] {
			layout->setStyleSheet(*flags ? "QPushButton { background: rgba(255,255,255,70); border: none; padding: 0; border-radius: 3px; }"
						     : "QPushButton { background: transparent; border: none; padding: 0; }"
						       "QPushButton:hover { background: rgba(255,255,255,40); }");
		};
		markIcon();
		m.safeAreas = flags;
		connect(layout, &QPushButton::clicked, this, [this, layout, flags, key, markIcon, program] {
			QMenu menu(this);
			QAction *none = menu.addAction(tr("None"));
			none->setCheckable(true);
			none->setChecked(*flags == 0);
			menu.addSeparator();
			for (SafeAreas::Flag f : SafeAreas::all()) {
				QAction *a = menu.addAction(SafeAreas::name(f));
				a->setCheckable(true);
				a->setChecked(*flags & f);
				a->setData(uint(f));
			}
			QAction *chosen = menu.exec(layout->mapToGlobal(QPoint(0, layout->height())));
			if (!chosen)
				return;
			*flags = chosen == none ? 0u : (*flags ^ chosen->data().toUInt());
			QSettings().setValue(key, *flags);
			markIcon();
			(program ? programMonitor : previewMonitor).display->setGuides(*flags);
		});
	}
	hl->addWidget(colour);
	hl->addWidget(layout);
	hl->addWidget(gear);
	l->addWidget(m.header);

	m.display = new ObsDisplay(program ? ObsDisplay::Mode::Program : ObsDisplay::Mode::Source, w);
	m.display->setMinimumSize(160, 90);
	if (m.safeAreas)
		m.display->setGuides(*m.safeAreas);
	if (m.scope && *m.scope)
		m.display->setScope(*m.scope);
	l->addWidget(m.display, 1);
	if (!program)
		connect(m.display, &ObsDisplay::doubleClicked, this, [this] { engine->transition(0); });
	// A PTZ camera in this monitor: drag to move it, wheel to zoom (MonitorPtz.cpp).
	new MonitorPtz(engine, m.display, [this, program] { return program ? engine->program() : engine->preview(); });
	connect(m.display, &ObsDisplay::contextMenuRequested, this, [this, program](const QPoint &pos) {
		if (Input *in = program ? engine->program() : engine->preview())
			showInputMenu(in, pos);
	});

	// Under the picture: the media transport, the PTZ actions or nothing, all the same height.
	m.bottom = new QStackedWidget(w);
	m.bottom->setFixedHeight(62);
	l->addWidget(m.bottom);
	auto *mediaPage = new QWidget(m.bottom);
	auto *ml = new QVBoxLayout(mediaPage);
	ml->setContentsMargins(0, 0, 0, 0);
	ml->setSpacing(0);
	m.bottom->addWidget(mediaPage);
	m.bottom->addWidget(buildPtzBar(program, m));
	m.bottom->addWidget(new QWidget(m.bottom)); // nothing to play

	m.timecode = new QLabel(timeText(0, 0, 0), w);
	m.timecode->setObjectName("timecode");
	m.timecode->setTextFormat(Qt::RichText);
	m.timecode->setFixedHeight(26);
	ml->addWidget(m.timecode);
	// A smaller monitor gets a smaller time line, so all three times stay readable.
	QLabel *time = m.timecode;
	watchResize(time, [time] {
		const int pt = std::clamp(time->width() * 12 / 520, 7, 12);
		if (time->property("pt").toInt() != pt) {
			time->setProperty("pt", pt);
			time->setStyleSheet(QStringLiteral("font-size: %1pt;").arg(pt));
		}
	});

	auto *transport = new QWidget(w);
	transport->setFixedHeight(36);
	auto *tl = new QHBoxLayout(transport);
	tl->setContentsMargins(4, 2, 4, 2);
	tl->setSpacing(4);
	m.position = new SeekBar(transport);
	tl->addWidget(m.position, 1);
	auto *restart = barButton(tr("Restart"), transport);
	// Previous / next item of a List input (disabled for other inputs).
	auto *prev = transportButton(Icons::Glyph::Previous, transport);
	auto *next = transportButton(Icons::Glyph::Next, transport);
	prev->setEnabled(false);
	next->setEnabled(false);
	m.previous = prev;
	m.next = next;
	m.play = transportButton(Icons::Glyph::Play, transport);
	tl->addWidget(restart);
	tl->addWidget(prev);
	tl->addWidget(next);
	tl->addWidget(m.play);
	ml->addWidget(transport);

	auto current = [this, program]() { return program ? engine->program() : engine->preview(); };
	SeekBar *seek = m.position;
	connect(restart, &QPushButton::clicked, this, [this, current, seek] {
		seek->clearPendingSeek();
		engine->restart(current());
	});
	connect(m.play, &QPushButton::clicked, this, [this, current] { engine->togglePlay(current()); });
	connect(prev, &QPushButton::clicked, this, [this, current, seek] {
		seek->clearPendingSeek();
		engine->listPrevious(current());
	});
	connect(next, &QPushButton::clicked, this, [this, current, seek] {
		seek->clearPendingSeek();
		engine->listNext(current());
	});
	// A click seeks and keeps playing; dragging holds the media paused until the release, then it
	// plays on from the new point.
	auto resumeAfterScrub = std::make_shared<int>(0); // id of the input to resume, 0 = none
	connect(m.position, &SeekBar::scrubStarted, this, [this, current, resumeAfterScrub] {
		Input *in = current();
		*resumeAfterScrub = engine->beginScrub(in) ? in->id : 0;
	});
	connect(m.position, &SeekBar::dragStarted, this, [this, resumeAfterScrub] {
		if (Input *in = engine->findInput(*resumeAfterScrub))
			engine->scrubDragging(in);
	});
	connect(m.position, &SeekBar::scrubFinished, this, [this, resumeAfterScrub] {
		Input *in = engine->findInput(*resumeAfterScrub);
		*resumeAfterScrub = 0;
		engine->endScrub(in, in != nullptr);
	});
	connect(m.position, &SeekBar::seekRequested, this, [this, current](double fraction) {
		Input *in = current();
		if (!in || !in->isMedia() || Engine::listOnImage(in))
			return;
		const int64_t duration = obs_source_media_get_duration(in->source);
		if (duration > 0)
			engine->scrubSeek(in, int64_t(fraction * double(duration)));
	});
	// Position the bar, then right click it for Mark In / Mark Out.
	connect(m.position, &SeekBar::marksMenuRequested, this, [this, current](const QPoint &pos) {
		Input *in = current();
		if (!Engine::supportsMarks(in))
			return;
		const qint64 now = obs_source_media_get_time(in->source);
		QMenu menu(this);
		QAction *markIn = menu.addAction(tr("Mark In (%1)").arg(timecode(now)));
		QAction *markOut = menu.addAction(tr("Mark Out (%1)").arg(timecode(now)));
		menu.addSeparator();
		QAction *clearIn = menu.addAction(tr("Clear Mark In"));
		QAction *clearOut = menu.addAction(tr("Clear Mark Out"));
		clearIn->setEnabled(Engine::markIn(in) > 0);
		clearOut->setEnabled(Engine::markOut(in) > 0);
		QAction *chosen = menu.exec(pos);
		if (chosen == markIn)
			engine->setMarkIn(in, now);
		else if (chosen == markOut)
			engine->setMarkOut(in, now);
		else if (chosen == clearIn)
			engine->setMarkIn(in, -1);
		else if (chosen == clearOut)
			engine->setMarkOut(in, -1);
	});
	connect(gear, &QPushButton::clicked, this, [this, current, gear, program] {
		if (program) {
			showProgramGearMenu(gear); // Input Settings, and what this window shows
			return;
		}
		if (Input *in = current())
			showInputSettings(in);
	});
	// The block is only as wide as the picture (no black side bars), centred in its half.
	auto *box = new AspectBox(w, 32 + 26 + 36, this); // header (novo visual: 32), time line, transport
	auto aspect = [this, box] { box->setAspect(double(engine->baseWidth()) / double(std::max(1u, engine->baseHeight()))); };
	aspect();
	connect(engine, &Engine::videoFormatChanged, box, aspect);
	return box;
}


QWidget *MainWindow::buildTransitionColumn()
{
	// The buttons (always TransitionColumnWidth wide) with the Master's level beside them, from Quick Play to
	// the overlays (as the program of reference shows it); the T-Bar under them.
	auto *w = new QWidget(this);
	w->setFixedWidth(TransitionColumnWidth + MasterMeterGap + MasterMeterWidth);
	auto *column = new QVBoxLayout(w);
	column->setContentsMargins(0, 0, 0, 0);
	column->setSpacing(6);
	auto *top = new QHBoxLayout;
	top->setContentsMargins(0, 0, 0, 0);
	top->setSpacing(MasterMeterGap);
	auto *buttons = new QWidget(w);
	buttons->setFixedWidth(TransitionColumnWidth);
	auto *l = new QVBoxLayout(buttons);
	l->setContentsMargins(0, 0, 0, 0);
	l->setSpacing(6);
	top->addWidget(buttons);
	masterMeter = new LevelMeter(w);
	masterMeter->setFixedWidth(MasterMeterWidth);
	AudioEngine *audio = engine->audio();
	masterMeter->setSource([audio] { return std::pair<float, float>{audio->masterPeak().left.load(), audio->masterPeak().right.load()}; });
	top->addWidget(masterMeter);
	column->addLayout(top);

	auto makeTransitionButton = [w](const QString &text) {
		auto *b = new QPushButton(text, w);
		b->setObjectName("transition");
		b->setFocusPolicy(Qt::NoFocus);
		b->setFixedHeight(34);
		return b;
	};

	auto *quick = makeTransitionButton(tr("Quick Play"));
	connect(quick, &QPushButton::clicked, this, [this] { engine->quickPlay(engine->preview()); });
	l->addWidget(quick);

	auto *cut = makeTransitionButton(tr("Cut"));
	cut->setObjectName("cutButton");
	connect(cut, &QPushButton::clicked, engine, &Engine::cut);
	l->addWidget(cut);

	std::vector<QWidget *> slotRows;
	for (int i = 0; i < Engine::TransitionSlotCount; i++) {
		auto *rowWidget = new QWidget(w);
		auto *row = new QHBoxLayout(rowWidget);
		row->setContentsMargins(0, 0, 0, 0);
		row->setSpacing(1);
		slotRows.push_back(rowWidget);
		auto *b = makeTransitionButton(QString());
		auto *arrow = makeTransitionButton(QString());
		arrow->setIcon(Icons::icon(Icons::Glyph::CaretDown));
		arrow->setIconSize(QSize(14, 14));
		arrow->setFixedWidth(16);
		arrow->setStyleSheet("padding: 0;");
		connect(b, &QPushButton::clicked, this, [this, i] { engine->transition(i); });
		connect(arrow, &QPushButton::clicked, this, [this, i, arrow] { showSlotMenu(i, arrow); });
		row->addWidget(b, 1);
		row->addWidget(arrow);
		l->addWidget(rowWidget);
		slotButtons[i] = b;
	}

	ftbButton = makeTransitionButton(tr("FTB"));
	ftbButton->setCheckable(true);
	ftbButton->setStyleSheet("QPushButton:checked { background: #DC2626; border-color: #F87171; }");
	connect(ftbButton, &QPushButton::clicked, engine, &Engine::toggleFTB);
	l->addWidget(ftbButton);

	// 4 x 2 square buttons as wide as the buttons above, with the same small gap both ways.
	constexpr int OverlayGap = 2;
	constexpr int OverlaySide = (TransitionColumnWidth - 3 * OverlayGap) / 4;
	auto *grid = new QGridLayout;
	grid->setContentsMargins(0, 2, 0, 2);
	grid->setHorizontalSpacing(OverlayGap);
	grid->setVerticalSpacing(OverlayGap);
	for (int i = 0; i < Engine::OverlayCount; i++) {
		auto *b = new QPushButton(QString::number(i + 1), w);
		b->setObjectName("overlayButton");
		b->setCheckable(true);
		b->setFixedSize(OverlaySide, OverlaySide);
		b->setFocusPolicy(Qt::NoFocus);
		connect(b, &QPushButton::clicked, this, [this, i] { engine->toggleOverlayLast(i); });
		grid->addWidget(b, i / 4, i % 4);
		overlayButtons[i] = b;
	}
	l->addLayout(grid);

	tbar = new QSlider(Qt::Horizontal, w);
	tbar->setObjectName("tbar");
	tbar->setRange(0, 100);
	tbar->setFixedHeight(50);
	connect(tbar, &QSlider::sliderMoved, this, &MainWindow::onTBarMoved);
	tbar->setFixedWidth(TransitionColumnWidth);
	column->addWidget(tbar, 0, Qt::AlignLeft);

	column->addStretch();
	// When the monitors are made smaller the transition buttons that do not fit are hidden,
	// last first (Quick Play, Cut, FTB, the overlays and the T-Bar always stay).
	const int fixed = 3 * 34 + 2 * OverlaySide + OverlayGap + 4 + 50 + 6 * 5; // Quick Play, Cut, FTB, overlays, T-Bar, gaps
	w->setMinimumHeight(fixed);
	watchResize(w, [w, slotRows, fixed] {
		const int fits = std::clamp((w->height() - fixed) / (34 + 6), 0, int(slotRows.size()));
		for (int i = 0; i < int(slotRows.size()); i++)
			slotRows[size_t(i)]->setVisible(i < fits);
	});
	return w;
}

namespace {

// A category tab that takes an input dragged by its title: the input goes to that
// category ("all": no category). The tab lights up while the input is over it.
class CategoryTab : public QPushButton {
public:
	CategoryTab(const QString &text, QWidget *parent, std::function<void(int inputId)> dropped)
		: QPushButton(text, parent), onDrop(std::move(dropped))
	{
		setAcceptDrops(true);
	}

protected:
	void dragEnterEvent(QDragEnterEvent *event) override
	{
		if (!event->mimeData()->hasFormat(InputTile::Mime))
			return;
		event->acceptProposedAction();
		setDown(true);
	}
	void dragLeaveEvent(QDragLeaveEvent *) override { setDown(false); }
	void dropEvent(QDropEvent *event) override
	{
		setDown(false);
		if (!event->mimeData()->hasFormat(InputTile::Mime))
			return;
		event->acceptProposedAction();
		onDrop(event->mimeData()->data(InputTile::Mime).toInt());
	}

private:
	std::function<void(int)> onDrop;
};

} // namespace

QWidget *MainWindow::buildCategoryBar()
{
	auto *bar = barWidget(this, 34);
	auto *l = new QHBoxLayout(bar);
	l->setContentsMargins(8, 4, 8, 0); // tabs sit on the line over the inputs
	bar->setStyleSheet(QStringLiteral("QWidget#bar { border-bottom: 2px solid #4A5163; }"));
	l->setSpacing(3);

	// Dropping an input on a tab puts it in that category (TODAS: none).
	auto toCategory = [this](int category) {
		return [this, category](int inputId) {
			if (Input *in = engine->findInput(inputId)) {
				in->category = category;
				engine->setHidden(in, false); // a hidden input dropped on a tab comes back
				applyFilter();
				const QString named = category >= 0 && category < categoryNames.size() ? categoryNames[category] : QString();
				showNotice(category < 0       ? tr("%1: no category").arg(in->name)
					   : named.isEmpty() ? tr("%1: category %2").arg(in->name).arg(category + 1)
							     : tr("%1: %2").arg(in->name, named));
			}
		};
	};
	auto *all = new CategoryTab(tr("ALL"), bar, toCategory(-1));
	all->setObjectName("category");
	all->setFocusPolicy(Qt::NoFocus);
	all->setCheckable(true);
	all->setChecked(true);
	connect(all, &QPushButton::clicked, this, [this] {
		activeCategory = -1;
		applyFilter();
	});
	l->addWidget(all);
	categoryButtons.push_back(all);

	for (int i = 0; i < 6; i++) {
		auto *b = new CategoryTab(QString(), bar, toCategory(i));
		b->setObjectName("category");
		b->setFocusPolicy(Qt::NoFocus);
		b->setCheckable(true);
		b->setMinimumWidth(30);
		b->setContextMenuPolicy(Qt::CustomContextMenu);
		b->setStyleSheet(QStringLiteral("QPushButton { background: %1; } QPushButton:checked { border: 2px solid white; border-bottom: none; }"
						" QPushButton:pressed { border: 2px solid #FFD54A; border-bottom: none; }")
					 .arg(Theme::CategoryColors[i].name()));
		connect(b, &QPushButton::clicked, this, [this, i] {
			activeCategory = i;
			applyFilter();
		});
		connect(b, &QPushButton::customContextMenuRequested, this, [this, i] { renameCategory(i); });
		l->addWidget(b);
		categoryButtons.push_back(b);
	}

	// Novo visual: a rounded search field level with the tabs (not on the line under them), lit while it
	// filters, with how many inputs it leaves; finds by name or number; Esc clears it.
	l->addSpacing(12);
	// Field and count in a box that keeps them off the line under the tabs.
	auto *searchBox = new QWidget(bar);
	searchBox->setAttribute(Qt::WA_TranslucentBackground);
	auto *sl = new QHBoxLayout(searchBox);
	sl->setContentsMargins(0, 0, 0, 5);
	sl->setSpacing(0);
	search = new QLineEdit(searchBox);
	search->setObjectName("inputSearch");
	search->addAction(Icons::icon(Icons::Glyph::Search), QLineEdit::LeadingPosition);
	search->setPlaceholderText(tr("Find an input by name or number"));
	search->setClearButtonEnabled(true);
	search->setFixedSize(280, 26);
	search->setStyleSheet(QStringLiteral(
		"QLineEdit#inputSearch { background: #343946; border: 1px solid #4A5163; border-radius: 13px; padding: 0 8px 0 4px;"
		" color: #FFFFFF; font-size: 10pt; }"
		"QLineEdit#inputSearch:hover { background: #3A4050; border-color: #6A7285; }"
		"QLineEdit#inputSearch:focus { background: #1B1D23; border-color: #8B6CFF; }"
		"QLineEdit#inputSearch[filtering=\"true\"] { border: 2px solid #8B6CFF; background: #2E2A45; }"));
	auto *clear = new QAction(search);
	clear->setShortcut(Qt::Key_Escape);
	clear->setShortcutContext(Qt::WidgetShortcut);
	connect(clear, &QAction::triggered, search, &QLineEdit::clear);
	search->addAction(clear);
	connect(search, &QLineEdit::textChanged, this, [this](const QString &text) {
		const bool filtering = !text.trimmed().isEmpty();
		if (search->property("filtering").toBool() != filtering) {
			search->setProperty("filtering", filtering);
			search->style()->unpolish(search);
			search->style()->polish(search);
		}
		applyFilter();
	});
	sl->addWidget(search);
	searchCount = new QLabel(searchBox);
	searchCount->setStyleSheet(QStringLiteral("background: transparent; color: #B9A8FF; font-weight: 600; padding-left: 8px;"));
	searchCount->setFixedWidth(150); // room kept, so the field never moves
	searchCount->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	searchBox->setFixedWidth(280 + 150);
	sl->addWidget(searchCount);
	l->addWidget(searchBox, 0, Qt::AlignBottom);
	l->addStretch();

	// Hidden Inputs (docs/38): the inputs taken out of the main ones (H1, H2...); an input dropped on it is hidden.
	hiddenTab = new CategoryTab(tr("Hidden Inputs"), bar, [this](int inputId) {
		if (Input *in = engine->findInput(inputId))
			setInputHidden(in, true);
	});
	hiddenTab->setObjectName("category");
	hiddenTab->setFocusPolicy(Qt::NoFocus);
	hiddenTab->setCheckable(true);
	connect(hiddenTab, &QPushButton::clicked, this, [this] {
		activeCategory = activeCategory == HiddenCategory ? -1 : HiddenCategory; // clicked again: back to all
		applyFilter();
	});
	l->addWidget(hiddenTab);
	l->addSpacing(4);

	// "List" and "Audio Mixer" are the tabs of the panel right of the inputs. Clicking
	// the tab that is showing hides the panel.
	listToggle = new QPushButton(tr("List"), bar);
	listToggle->setFocusPolicy(Qt::NoFocus);
	listToggle->setCheckable(true);
	connect(listToggle, &QPushButton::clicked, this, [this] { toggleSidePage(SideList); });
	l->addWidget(listToggle);

	mixerToggle = new QPushButton(tr("Audio Mixer"), bar);
	mixerToggle->setFocusPolicy(Qt::NoFocus);
	mixerToggle->setCheckable(true);
	connect(mixerToggle, &QPushButton::clicked, this, [this] { toggleSidePage(SideMixer); });
	l->addWidget(mixerToggle);

	// PTZ Positions: only while open (Manage under a monitor opens it; its X closes it).
	ptzToggle = new QPushButton(tr("PTZ"), bar);
	ptzToggle->setFocusPolicy(Qt::NoFocus);
	ptzToggle->setCheckable(true);
	connect(ptzToggle, &QPushButton::clicked, this, [this] { toggleSidePage(SidePtz); });
	l->addWidget(ptzToggle);
	sideTabs = l;
	return bar;
}

QWidget *MainWindow::buildInputArea()
{
	auto *w = new QWidget(this);
	auto *l = new QHBoxLayout(w);
	l->setContentsMargins(0, 2, 0, 0);
	l->setSpacing(0);

	// Inputs | audio mixer, with a draggable divider (the mixer can also float, see detachMixer).
	inputSplitter = new QSplitter(Qt::Horizontal, w);
	inputSplitter->setChildrenCollapsible(false);
	inputSplitter->setHandleWidth(5);
	inputSplitter->setStyleSheet("QSplitter::handle { background: #1B1D23; }"
				     "QSplitter::handle:hover { background: #8B6CFF; }");
	l->addWidget(inputSplitter);

	auto *scroll = new QScrollArea(inputSplitter);
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setMinimumWidth(240);
	inputContainer = new QWidget(scroll);
	flow = new FlowLayout(inputContainer, 4);
	scroll->setWidget(inputContainer);
	inputSplitter->addWidget(scroll);

	mixerPanel = new QWidget(inputSplitter);
	mixerPanel->setMinimumWidth(150);
	auto *pl = new QHBoxLayout(mixerPanel);
	pl->setContentsMargins(0, 0, 0, 0);
	pl->setSpacing(2);
	auto *side = new QVBoxLayout;
	side->setContentsMargins(0, 2, 0, 0);
	mixerPin = new QPushButton(mixerPanel);
	mixerPin->setFixedSize(24, 24);
	mixerPin->setIconSize(QSize(16, 16));
	mixerPin->setFocusPolicy(Qt::NoFocus);
	// Floats the panel showing (the other one stays docked, with its tab).
	connect(mixerPin, &QPushButton::clicked, this, [this] { detachPanel(sidePage); });
	side->addWidget(mixerPin);
	side->addStretch();
	pl->addLayout(side);
	sideStack = new QStackedWidget(mixerPanel);
	mixer = new AudioMixer(engine, sideStack);
	connect(mixer, &AudioMixer::inputSettingsRequested, this, &MainWindow::showInputAudio);
	connect(mixer, &AudioMixer::outputSettingsRequested, this, [this] { showSettings(SettingsDialog::AudioOutputs); });
	listPanel = new ListPanel(engine, sideStack);
	connect(listPanel, &ListPanel::transitionRequested, this, &MainWindow::editListTransition);
	connect(listPanel, &ListPanel::alwaysOnTopRequested, this, [this](bool on) {
		QSettings().setValue(QStringLiteral("list/alwaysOnTop"), on);
		if (on && !floating(SideList)) {
			detachPanel(SideList);
		}
		if (auto *window = floatWindows[size_t(SideList)].data()) {
			window->setWindowFlag(Qt::WindowStaysOnTopHint, on);
			window->show();
		}
	});
	sideStack->addWidget(mixer);     // SideMixer
	sideStack->addWidget(listPanel); // SideList
	ptzPanel = new PtzPositionsPanel(engine, sideStack);
	sideStack->addWidget(ptzPanel); // SidePtz
	connect(ptzPanel, &PtzPositionsPanel::closeRequested, this, &MainWindow::closePtzPanel);
	ptzOpen = QSettings().value("ptz/open", false).toBool();
	pl->addWidget(sideStack, 1);
	inputSplitter->addWidget(mixerPanel);
	inputSplitter->setStretchFactor(0, 1);
	inputSplitter->setStretchFactor(1, 0);
	updateMixerPin();
	updateSideTabs();
	return w;
}

QWidget *MainWindow::buildBottomBar()
{
	// Layout of the bottom bar: "Add Input ▴", then [⚙][Record] [⚙][External]
	// [⚙][Stream ▴] [⚙][MultiCorder] [⚙][PlayList], then Overlay and the tool icons on the right.
	auto *bar = barWidget(this, 40);
	bar->setStyleSheet("QPushButton { background: #3A4050; border: 1px solid #4A5163; border-radius: 7px; font-weight: 600; padding: 0 10px; }"
			   "QPushButton:hover { background: #464C5C; border-color: #8B6CFF; }"
			   "QPushButton:pressed { background: #2C3039; }"
			   "QPushButton#arrow { padding: 0; font-weight: 400; }"
			   "QPushButton#onAir:checked { background: #DC2626; border-color: #F87171; }"
			   "QPushButton[live=\"true\"] { background: #DC2626; border-color: #F87171; }"
			   "QPushButton#menuRed { background: #8B6CFF; border-color: #A994FF; }"
			   // A stream in trouble: orange (blinking while it reconnects; still once it stopped by an error).
			   "QPushButton[trouble=\"true\"] { background: #C26A00; border-color: #FF9A1F; color: white; }"
			   "QPushButton[trouble=\"true\"][blink=\"true\"] { background: #6E3C00; border-color: #C26A00; }"
			   // The Stream button itself: over its red "on air" look.
			   "QPushButton#onAir[trouble=\"true\"] { background: #C26A00; border-color: #FF9A1F; color: white; }"
			   "QPushButton#onAir[trouble=\"true\"][blink=\"true\"] { background: #6E3C00; border-color: #C26A00; }");
	auto *l = new QHBoxLayout(bar);
	l->setContentsMargins(8, 5, 8, 5);
	l->setSpacing(0);

	auto labelButton = [bar](const QString &text, int width) {
		auto *b = new QPushButton(text, bar);
		b->setFixedSize(width, 30);
		b->setFocusPolicy(Qt::NoFocus);
		return b;
	};
	auto arrowButton = [bar]() {
		auto *b = new QPushButton(bar);
		b->setIcon(Icons::icon(Icons::Glyph::CaretUp));
		b->setIconSize(QSize(14, 14));
		b->setObjectName("arrow");
		b->setFixedSize(17, 30);
		b->setFocusPolicy(Qt::NoFocus);
		return b;
	};
	auto iconButton = [bar](Icons::Glyph glyph) {
		auto *b = new QPushButton(bar);
		b->setIcon(Icons::icon(glyph));
		b->setIconSize(QSize(18, 18));
		b->setFixedSize(34, 30);
		b->setFocusPolicy(Qt::NoFocus);
		return b;
	};
	auto popupAbove = [](QMenu *menu, QWidget *anchor) {
		menu->exec(anchor->mapToGlobal(QPoint(0, -menu->sizeHint().height())));
	};

	// Add Input opens Input Select; ▴ jumps straight to one type.
	auto *addMenu = new QMenu(bar);
	// Blank: a transparent input added straight away, to build on with its Layers.
	addMenu->addAction(tr("Blank"), this, [this] { putInShownCategory(engine->addBlankInput()); });
	addMenu->addAction(tr("Output"), this, [this] { putInShownCategory(engine->addOutputInput()); }); // the Program (docs/39)
	addMenu->addSeparator();
	const std::pair<QString, int> addTypes[] = {
		{tr("Video"), AddInputDialog::Video},   {tr("List"), AddInputDialog::List},
		{tr("Camera"), AddInputDialog::Camera}, {Omt::Supported ? tr("NDI / OMT") : tr("NDI"), AddInputDialog::Ndi},
		{tr("Stream / SRT"), AddInputDialog::Stream},
		{tr("Desktop Capture"), AddInputDialog::Desktop},
		{tr("Image"), AddInputDialog::Image},   {tr("Photos"), AddInputDialog::Photos},
		{tr("Colour"), AddInputDialog::Colour}, {tr("Audio Input"), AddInputDialog::AudioInput},
		{tr("Title"), AddInputDialog::Title},
		{tr("Web Browser"), AddInputDialog::Browser},
	};
	for (const auto &[text, page] : addTypes)
		addMenu->addAction(text + QStringLiteral("..."), this, [this, page] { showAddInput(page); });
	auto *add = labelButton(tr("Add Input"), 104);
	auto *addArrow = arrowButton();
	connect(add, &QPushButton::clicked, this, [this] { showAddInput(-1); });
	connect(addArrow, &QPushButton::clicked, this, [popupAbove, addMenu, add] { popupAbove(addMenu, add); });
	addInputButtons = {add, addArrow};
	l->addWidget(add);
	l->addWidget(addArrow);

	// One [⚙][Name] pair per output.
	auto group = [&](QPushButton *name, QPushButton *arrow = nullptr) {
		l->addSpacing(22);
		auto *gear = iconButton(Icons::Glyph::Gear);
		l->addWidget(gear);
		l->addSpacing(3);
		l->addWidget(name);
		if (arrow)
			l->addWidget(arrow);
		return gear;
	};

	recordButton = labelButton(tr("Record"), 68);
	recordButton->setObjectName("onAir");
	recordButton->setCheckable(true);
	connect(recordButton, &QPushButton::clicked, this, &MainWindow::toggleRecord);
	auto *recordGear = group(recordButton);
	connect(recordGear, &QPushButton::clicked, this, &MainWindow::showRecordingSettings);
	recordParts = {recordGear};

	externalButton = labelButton(tr("External"), 68);
	externalButton->setObjectName("onAir");
	externalButton->setCheckable(true);
	connect(externalButton, &QPushButton::clicked, this, &MainWindow::toggleExternal);
	auto *externalGear = group(externalButton);
	connect(externalGear, &QPushButton::clicked, this, &MainWindow::showExternalSettings);
	externalParts = {externalGear};

	streamButton = labelButton(tr("Stream"), 66);
	streamButton->setObjectName("onAir");
	streamButton->setCheckable(true);
	connect(streamButton, &QPushButton::clicked, this, &MainWindow::toggleStream);
	auto *streamArrow = arrowButton();
	auto *streamGear = group(streamButton, streamArrow);
	connect(streamGear, &QPushButton::clicked, this, [this] { showStreamSettings(false); });
	streamParts = {streamGear, streamArrow};
	streamBlink = new QTimer(this);
	streamBlink->setInterval(500);
	connect(streamBlink, &QTimer::timeout, this, [this] {
		for (QPushButton *part : QList<QPushButton *>{streamButton} + streamParts) {
			part->setProperty("blink", !part->property("blink").toBool());
			part->style()->unpolish(part);
			part->style()->polish(part);
		}
	});
	// Lost, back, stopped by an error: said on the screen at once (and kept in the Stream Log).
	connect(engine, &Engine::streamEvent, this, [this](int, const QString &text, bool problem) {
		Toast::show(this, text, problem ? Toast::Kind::Error : Toast::Kind::Done, problem ? 5000 : 2500);
	});
	connect(engine, &Engine::deviceNotice, this,
		[this](const QString &text) { Toast::show(this, text, Toast::Kind::Error, 5000); });
	connect(engine, &Engine::progressNotice, this, [this](const QString &text, bool done) {
		Toast::show(this, text, done ? Toast::Kind::Done : Toast::Kind::Busy, 3000);
	});
	connect(streamArrow, &QPushButton::clicked, this, [this, popupAbove] {
		// Each channel on its own (the Stream button starts / stops the enabled ones).
		QMenu menu(this);
		for (int c = 0; c < StreamSettings::Count; c++) {
			const StreamSettings &st = engine->streamSettings(c);
			const QString name = st.name.isEmpty() ? tr("Stream %1").arg(c + 1) : st.name;
			const bool on = engine->streaming(c);
			// The state beside the name: live, reconnecting, or why it stopped.
			QString state;
			switch (engine->streamHealth(c)) {
			case Engine::StreamHealth::Live:
				state = tr("   (live)");
				break;
			case Engine::StreamHealth::Reconnecting:
				state = tr("   (reconnecting...)");
				break;
			case Engine::StreamHealth::Failed:
				state = tr("   (stopped: %1)").arg(engine->streamProblem(c));
				break;
			case Engine::StreamHealth::Off:
				break;
			}
			QAction *a = menu.addAction((on ? tr("Stop %1").arg(name) : tr("Start %1").arg(name)) + state, this, [this, c, on, name] {
				if (on) {
					if (confirmDestructive(this, tr("Streaming"), tr("Stop %1?").arg(name), tr("Stop")))
						engine->stopStream(c);
				} else {
					QString error;
					if (!engine->startStream(c, &error))
						showMessage(this, tr("Streaming"), error);
				}
				refreshState();
			});
			a->setEnabled(on || st.configured());
		}
		menu.addSeparator();
		menu.addAction(tr("Stream Log..."), this, [this] { showStreamLog(); });
		if (engine->streamTrouble() && !engine->streamReconnecting())
			menu.addAction(tr("Clear stream errors"), this, [this] { engine->clearStreamFailures(); });
		menu.addAction(tr("Streaming Settings..."), this, [this] { showStreamSettings(false); });
		popupAbove(&menu, streamButton);
	});

	// Assets (docs/17): videos and images for layers.
	auto *assets = labelButton(tr("Assets"), 68);
	l->addSpacing(22);
	l->addWidget(assets);
	connect(assets, &QPushButton::clicked, this, [this] { AssetsWindow::showWindow(engine, this); });

	// Wipe Deck (docs/45): pick 2 to 8 videos, get an input with them side by side.
	auto *wipeDeck = labelButton(tr("Wipe Deck"), 86);
	l->addSpacing(6);
	l->addWidget(wipeDeck);
	connect(wipeDeck, &QPushButton::clicked, this, [this] {
		connect(WipeDeckWindow::showWindow(engine, this), &WipeDeckWindow::created, this, &MainWindow::putInShownCategory,
			Qt::UniqueConnection);
	});

	l->addStretch();

	// Right side: the tool icons (no Overlay button: the user did not want it, 2026-11-19).
	const struct {
		Icons::Glyph glyph;
		const char *tip;
		bool red;
	} tools[] = {
		{Icons::Glyph::Menu, "Menu", true},
		{Icons::Glyph::Stats, "Performance", false},  // the full report (PerformanceWindow)
		{Icons::Glyph::Grid, "Shortcuts", false},     // Shortcuts window
		{Icons::Glyph::Camera, "Snapshot", false},    // Output picture as JPG
		{Icons::Glyph::Unlock, "Lock", false},        // lock the inputs
	};
	for (const auto &t : tools) {
		auto *b = iconButton(t.glyph);
		if (t.red)
			b->setObjectName("menuRed");
		if (t.glyph == Icons::Glyph::Stats) {
			connect(b, &QPushButton::clicked, this, &MainWindow::showPerformance);
		} else if (t.glyph == Icons::Glyph::Menu) {
			// The red menu in the bottom right holds Data Sources (and Shortcuts, Scripting...).
			connect(b, &QPushButton::clicked, this, [this, b, popupAbove] {
				QMenu menu(this);
				QAction *data = menu.addAction(tr("Data Sources..."));
				QAction *designer = menu.addAction(tr("Title Designer..."));
				QAction *controller = menu.addAction(tr("obsMix Controller..."));
				QAction *chosen = nullptr;
				menu.setActiveAction(data);
				connect(&menu, &QMenu::triggered, &menu, [&chosen](QAction *a) { chosen = a; });
				popupAbove(&menu, b);
				if (chosen == data)
					DataSourcesWindow::showWindow(engine->dataSources(), this);
				else if (chosen == designer)
					TitleDesigner::showWindow(this);
				else if (chosen == controller)
					openController();
			});
		} else if (t.glyph == Icons::Glyph::Grid) {
			connect(b, &QPushButton::clicked, this, [this] { showSettings(SettingsDialog::Shortcuts); });
		} else if (t.glyph == Icons::Glyph::Camera) {
			snapshotButton = b;
			connect(b, &QPushButton::clicked, this, &MainWindow::takeSnapshot);
			// Right click: the folder with the pictures.
			b->setContextMenuPolicy(Qt::CustomContextMenu);
			connect(b, &QPushButton::customContextMenuRequested, this, [] {
				QDir().mkpath(Engine::snapshotFolder());
				QDesktopServices::openUrl(QUrl::fromLocalFile(Engine::snapshotFolder()));
			});
		} else if (t.glyph == Icons::Glyph::Unlock) {
			lockButton = b;
			connect(b, &QPushButton::clicked, this, [this] { setInputsLocked(!inputsLocked); });
		}
		l->addWidget(b);
		l->addSpacing(3);
	}
	return bar;
}

// ---------------------------------------------------------------------------
// Refresh

// Novo visual: the monitor header's text, a coloured PREVIEW / PROGRAM tag, the number and the name (or what
// the PGM window shows instead, its gear).
QString MainWindow::monitorTitle(bool program, Input *input, const QString &programView) const
{
	const QColor c = input ? (program ? Theme::ProgramGreen : Theme::PreviewOrange) : Theme::InputBlue;
	const QString tag = QStringLiteral("<span style='background:%1; color:#FFFFFF; font-weight:800; font-size:8pt'>&nbsp;%2&nbsp;</span>")
				    .arg(c.darker(135).name(), program ? tr("PROGRAM") : tr("PREVIEW"));
	if (program && !programView.isEmpty())
		return tag + QStringLiteral("&nbsp;&nbsp;&nbsp;") + programView.toHtmlEscaped();
	if (!input)
		return tag;
	return QStringLiteral("%1&nbsp;&nbsp;&nbsp;<span style='color:#FFFFFF'>%2</span>&nbsp;&nbsp;%3")
		.arg(tag)
		.arg(engine->numberText(input))
		.arg(engine->inputLabel(input).toHtmlEscaped());
}

void MainWindow::refreshMonitor(Monitor &m, Input *input, const QColor &colour)
{
	// The application style sheet wins over palettes, so header colours are set as style sheets. Novo visual:
	// a dark header, a coloured line under it and a coloured tag (PREVIEW green, PROGRAM red).
	const bool program = &m == &programMonitor;
	const QColor c = input ? colour : Theme::InputBlue;
	m.header->setStyleSheet(QStringLiteral("background: %1;")
					.arg(c.name()));
	m.title->setTextFormat(Qt::RichText);
	m.title->setText(monitorTitle(program, input, programViewLabel()));
}

void MainWindow::updateTitle()
{
	QString title = QStringLiteral("obsMix " OBSMIX_VERSION " - %1 (%2x%3)")
				.arg(engine->formatLabel())
				.arg(engine->baseWidth())
				.arg(engine->baseHeight());
	const QString preset = projectStore ? projectStore->presetFile() : QString();
	if (!preset.isEmpty())
		title += QStringLiteral(" - ") + QFileInfo(preset).fileName();
	setWindowTitle(title);
}

void MainWindow::refreshState()
{
	refreshMonitor(previewMonitor, engine->preview(), Theme::PreviewOrange);
	refreshMonitor(programMonitor, engine->program(), Theme::ProgramGreen);
	previewMonitor.display->setSource(engine->preview() ? engine->preview()->sceneSource() : nullptr);
	programMonitor.display->setSource(programViewSource());
	previewMonitor.display->setPlaceholder(int(Placeholder::kindOf(engine->preview())));

	for (int i = 0; i < Engine::TransitionSlotCount; i++)
		slotButtons[i]->setText(engine->slot(i).label);
	for (int i = 0; i < Engine::OverlayCount; i++)
		overlayButtons[i]->setChecked(engine->overlay(i) != nullptr);
	ftbButton->setChecked(engine->ftbActive());

	for (auto &[input, tile] : tiles)
		tile->refresh();
	previewMonitor.display->setPlaceholder(int(Placeholder::kindOf(engine->preview()))); // a guest comes or goes
	mixer->refresh();

	syncOutputButtons();
}

void MainWindow::refreshTick()
{
	checkGuestMessages();
	auto setPlayIcon = [](Monitor &m, bool pause) {
		if (m.showsPause == pause && !m.play->icon().isNull())
			return;
		m.showsPause = pause;
		m.play->setIcon(Icons::icon(pause ? Icons::Glyph::Pause : Icons::Glyph::Play));
	};
	auto updateTransport = [this, setPlayIcon](Monitor &m, Input *in) {
		updateMonitorBar(m, in);
		if (m.shownInput != in) {
			m.shownInput = in;
			m.position->clearPendingSeek();
		}
		const bool list = in && (in->type == InputType::List || in->photos);
		m.previous->setEnabled(list);
		m.next->setEnabled(list);
		// The header also names the current List item, which changes as the list plays.
		if (in) {
			const QString title = monitorTitle(&m == &programMonitor, in, programViewLabel());
			if (m.title->text() != title)
				m.title->setText(title);
		}
		if (in && in->photos) {
			// Photos: which photo of how many ("3 / 12").
			const qsizetype count = in->photos->files.size();
			const QString text = count			  ? QStringLiteral("%1 / %2").arg(in->photos->index + 1).arg(count)
					     : in->photos->converting		  ? tr("Loading...")
					     : in->type == InputType::Slides ? tr("No slides")
										  : tr("No photos");
			if (m.timecode->text() != text)
				m.timecode->setText(text);
			m.position->setPosition(count > 1 ? double(in->photos->index) / double(count - 1) : 0.0);
			m.position->setMarks(-1.0, -1.0);
			setPlayIcon(m, engine->isPlaying(in));
			return;
		}
		if (!in || !in->isMedia()) {
			m.timecode->setText(timeText(0, 0, 0));
			m.position->setPosition(0.0);
			m.position->setMarks(-1.0, -1.0);
			setPlayIcon(m, false);
			return;
		}
		int64_t time = obs_source_media_get_time(in->source);
		int64_t duration = obs_source_media_get_duration(in->source);
		const bool playing = engine->isPlaying(in);
		if (Engine::listOnImage(in)) {
			// An image in a List: its time on screen, counted by the list timer.
			duration = int64_t(in->imageSeconds) * 1000;
			time = (in->listTimer && in->listTimer->isActive()) ? duration - in->listTimer->remainingTime() : 0;
		}
		if (duration > 0)
			m.position->setPosition(double(time) / double(duration), playing);
		// While a seek is pending (scrubbing, or paused after a click) show the requested time.
		double held = 0.0;
		if (duration > 0 && m.position->pendingSeek(&held))
			time = int64_t(held * double(duration));
		// Mark In / Out: shown on the bar; the time left counts down to Out.
		const bool marks = Engine::supportsMarks(in) && duration > 0;
		const qint64 markedIn = Engine::markIn(in), markedOut = Engine::markOut(in);
		m.position->setMarks(marks && markedIn > 0 ? double(markedIn) / double(duration) : -1.0,
				     marks && markedOut > 0 ? double(markedOut) / double(duration) : -1.0);
		const int64_t end = marks && markedOut > 0 ? markedOut : duration;
		// Without Loop the time left runs to a real end (of the video, or of the List: with Auto Next
		// the whole list, without it the item, which then stops): that end is warned in red.
		const bool ending = !in->looping;
		qint64 listElapsed = 0, listTotal = 0;
		if (in->type == InputType::List && in->listAutoNext && engine->listTimes(in, &listElapsed, &listTotal)) {
			// With Auto Next the time line counts the whole list (the bar stays the item's).
			m.timecode->setText(timeText(listElapsed, listTotal, std::max<qint64>(0, listTotal - listElapsed), ending, playing));
		} else {
			m.timecode->setText(timeText(time, duration, std::max<int64_t>(0, end - time), ending, playing));
		}
		setPlayIcon(m, playing);
	};
	updateTransport(previewMonitor, engine->preview());
	updateTransport(programMonitor, engine->program());
	// The Fullscreen follows its source (the Preview changes, an input is chosen in the arrow menu).
	for (int d = 0; d < int(fullscreenWindows.size()); d++)
		withFullscreenView(fullscreenWindows[size_t(d)], [&](auto *view) { view->setSource(engine->fullscreenSource(d)); });

	for (auto &[input, tile] : tiles)
		tile->refresh();

	// Outputs can stop on their own (network drop, disk full), so poll their state.
	syncOutputButtons();

	if (++tickCount % 5 == 0)
		updateStatus();
}

MainWindow::~MainWindow() = default;

void MainWindow::updateStatus()
{
	const Engine::SrtState srt = engine->srtState();
	srtIndicator->setVisible(srt != Engine::SrtState::Off);
	if (srt != Engine::SrtState::Off) {
		// Red: a packet of an SRT output arrived too late in the last 10 s (a broken picture).
		const bool late = SrtStatsWindow::level({QStringLiteral("Output ")}) == 2;
		const QString colour = late ? QStringLiteral("#D92D20")
					    : srt == Engine::SrtState::Connected ? QStringLiteral("#2EA043")
										 : QStringLiteral("#F08C00");
		const QString style = QStringLiteral("background: %1; color: #FFFFFF; border: none; padding: 0 8px; font-weight: 600;")
					      .arg(colour);
		if (srtIndicator->styleSheet() != style)
			srtIndicator->setStyleSheet(style);
	}
	// LINK: the worst of the links received (down = red) and the feeds sent.
	int linkLevel = -1;
	for (const auto &in : engine->inputs())
		if (LinkManager::isLink(in.get()))
			linkLevel = std::max(linkLevel, Engine::streamReceiving(in.get()) ? 0 : 2);
	bool feeding = false;
	for (const SrtLink::Report &r : SrtLink::reports())
		feeding = feeding || QString::fromStdString(r.label).startsWith(QLatin1String("Link "));
	if (feeding || engine->linkFeedsWaiting())
		linkLevel = std::max(linkLevel, feeding ? 0 : 1);
	if (linkLevel >= 0) {
		QStringList names{QStringLiteral("Link ")};
		for (const auto &in : engine->inputs())
			if (LinkManager::isLink(in.get()))
				names << in->name;
		linkLevel = std::max(linkLevel, SrtStatsWindow::level(names));
	}
	linkIndicator->setVisible(linkLevel >= 0);
	if (linkLevel >= 0) {
		const QString colour = linkLevel == 0 ? QStringLiteral("#2EA043") : linkLevel == 1 ? QStringLiteral("#F08C00") : QStringLiteral("#D92D20");
		const QString style = QStringLiteral("background: %1; color: #FFFFFF; border: none; padding: 0 8px; font-weight: 600;").arg(colour);
		if (linkIndicator->styleSheet() != style)
			linkIndicator->setStyleSheet(style);
	}
	const double fps = obs_get_active_fps();
	const double renderMs = double(obs_get_average_frame_time_ns()) / 1000000.0;
	const SystemStats::Values sys = systemStats->latest();
	const QString gap = QStringLiteral("&nbsp;&nbsp;&nbsp;");

	static const QString renderTime = tr("Render Time"), gpuMemory = tr("GPU Mem");
	QString text = QStringLiteral("<span style='color:#4ADE80; font-weight:600'>%1</span>"
				      "%4<b>FPS:</b> %2%4<b>%5:</b> %3 ms")
			       .arg(engine->formatLabel())
			       .arg(std::lround(fps))
			       .arg(std::lround(renderMs))
			       .arg(gap, renderTime);
	// "CPU obsMix / Total", read like Task Manager (SystemStats).
	if (sys.cpuProcess >= 0)
		text += gap + QStringLiteral("<b>CPU obsMix:</b> %1 %&nbsp;&nbsp;<b>Total:</b> %2 %")
				      .arg(std::lround(sys.cpuProcess))
				      .arg(std::lround(sys.cpuTotal));
	else
		text += gap + QStringLiteral("<b>CPU:</b> %1 %").arg(std::lround(engine->cpuUsage()));
	// One per graphics card (hybrid notebooks: the dedicated one obsMix renders on, then the integrated).
	for (const SystemStats::Values::Gpu &g : sys.gpus)
		text += gap + QStringLiteral("<b>GPU %1obsMix:</b> %2 %&nbsp;&nbsp;<b>Total:</b> %3 %")
				      .arg(sys.gpus.size() > 1 ? g.name.toHtmlEscaped() + QLatin1Char(' ') : QString())
				      .arg(std::lround(g.process))
				      .arg(std::lround(g.total));
	if (sys.gpuMemory >= 0) {
		const double mb = double(sys.gpuMemory) / (1024.0 * 1024);
		text += gap + (mb < 1024 ? QStringLiteral("<b>%2:</b> %1 MB").arg(std::lround(mb)).arg(gpuMemory)
					 : QStringLiteral("<b>%2:</b> %1 GB").arg(mb / 1024.0, 0, 'f', 1).arg(gpuMemory));
	}
	if (sys.ram >= 0)
		text += gap + QStringLiteral("<b>RAM:</b> %1 MB").arg(sys.ram / (1024 * 1024));

	// Lost frames (render / encode / output). Red for 10 s after any new loss, so the operator
	// notices a problem on air.
	const Engine::FrameStats st = engine->shownFrameStats();
	const qint64 lost = qint64(st.renderLagged) + st.encodeSkipped + st.outputDropped;
	if (lost != lastLostFrames) {
		if (lost > lastLostFrames)
			lostFramesAt.restart();
		lastLostFrames = lost;
	}
	const bool recentLoss = lostFramesAt.isValid() && lostFramesAt.elapsed() < 10000;
	text += QStringLiteral("&nbsp;&nbsp;&nbsp;<a href='reset-drops' style='text-decoration:none; color:%5'><span style='%1'>"
			       "<b>Drops:</b> %2 / %3 / %4</span></a>")
			.arg(recentLoss ? QStringLiteral("background:#B00000; color:white") : QString())
			.arg(st.renderLagged)
			.arg(st.encodeSkipped)
			.arg(st.outputDropped)
			.arg(recentLoss ? QStringLiteral("white") : status->palette().color(QPalette::WindowText).name());
	if (masterMeter)
		masterMeter->setDimmed(engine->audio()->masterMuted());
	if (engine->audio()->anySolo())
		text += QStringLiteral("&nbsp;&nbsp;&nbsp;<span style='background:#C8A000; color:black; font-weight:700'>"
				       "&nbsp;SOLO&nbsp;</span>");
	if (engine->recording())
		text += QStringLiteral("&nbsp;&nbsp;&nbsp;<span style='color:#FF4040; font-weight:600'>REC</span>");
	if (engine->streaming())
		text += QStringLiteral("&nbsp;&nbsp;&nbsp;<span style='color:#FF4040; font-weight:600'>STREAM</span>");
	if (!notice.isEmpty() && noticeAt.isValid() && noticeAt.elapsed() < 30000) {
		QString shown = notice;
		if (shown.size() > 160)
			shown = shown.left(157) + QStringLiteral("...");
		text += QStringLiteral("&nbsp;&nbsp;&nbsp;<span style='background:#C8A000; color:black'>&nbsp;%1&nbsp;</span>")
				.arg(shown.toHtmlEscaped());
	} else {
		notice.clear();
	}
	status->setText(text);
}

void MainWindow::showNotice(const QString &text)
{
	// The user does not want notices in the status bar (a long one even pushed the layout around):
	// they only go to the log.
	if (!text.isEmpty())
		blog(LOG_INFO, "[obsMix] notice: %s", text.toUtf8().constData());
}

// Record / Stream: the whole group (button, gear, arrow) is red while it is on.
void MainWindow::syncOutputButtons()
{
	auto paint = [](QPushButton *button, const QList<QPushButton *> &parts, bool on) {
		button->setChecked(on);
		for (QPushButton *part : parts) {
			if (part->property("live").toBool() == on)
				continue;
			part->setProperty("live", on);
			part->style()->unpolish(part);
			part->style()->polish(part);
		}
	};
	paint(recordButton, recordParts, engine->recording());
	paint(externalButton, externalParts, engine->externalActive());
	paint(streamButton, streamParts, engine->streaming());
	// Orange while a stream reconnects (blinking) or after one stopped by an error.
	const bool trouble = engine->streamTrouble();
	const QList<QPushButton *> streamAll = QList<QPushButton *>{streamButton} + streamParts;
	for (QPushButton *part : streamAll) {
		if (part->property("trouble").toBool() == trouble)
			continue;
		part->setProperty("trouble", trouble);
		part->style()->unpolish(part);
		part->style()->polish(part);
	}
	if (engine->streamReconnecting() != streamBlink->isActive()) {
		if (engine->streamReconnecting()) {
			streamBlink->start();
		} else {
			streamBlink->stop();
			for (QPushButton *part : streamAll) {
				part->setProperty("blink", false);
				part->style()->unpolish(part);
				part->style()->polish(part);
			}
		}
	}
}
