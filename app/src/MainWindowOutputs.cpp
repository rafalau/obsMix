// MainWindow: transitions menu, recording/stream, fullscreen output and the floating mixer.

#include "UpdateWindow.hpp"
#include "Updater.hpp"
#include "FrameWindow.hpp"
#include "AppWindow.hpp"
#include "MainWindow.hpp"
#include "PtzPositions.hpp"

#include "BigPreview.hpp"

#include "AudioMixer.hpp"
#include "Engine.hpp"
#include "FlowLayout.hpp"
#include "Icons.hpp"
#include "InputTile.hpp"
#include "TitleDesigner.hpp"
#include "ListPanel.hpp"
#include "ListTransitionDialog.hpp"
#include "ObsDisplay.hpp"
#include "Theme.hpp"
#include "SettingsDialog.hpp"
#include "StingerDialog.hpp"
#include "Widgets.hpp"
#include "PerformanceWindow.hpp"

#include <QCloseEvent>
#include <QCoreApplication>
#include <QProcess>
#include <QDir>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QMimeData>
#include <QUrl>
#include <QPointer>
#include <QColorDialog>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QCheckBox>
#include <QTabWidget>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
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
#include <map>
#include <memory>

// ---------------------------------------------------------------------------
// Transitions

void MainWindow::showSlotMenu(int slot, QPushButton *anchor)
{
	QMenu menu(this);
	const TransitionSlot &current = engine->slot(slot);
	// The effects: the common ones at the top, the families in submenus (the one in use is ticked).
	std::map<QString, QMenu *> groups;
	const std::pair<const char *, QString> groupLabels[] = {
		{"3D", tr("Zoom / 3D")}, {"Wipe", tr("Wipe")}, {"Slide", tr("Slide")}, {"Swipe", tr("Swipe")}};
	for (const TransitionEffect &effect : TransitionEffects::list()) {
		if (TransitionEffects::isStinger(effect))
			continue;
		QMenu *in = &menu;
		if (*effect.group) {
			QMenu *&sub = groups[QString::fromLatin1(effect.group)];
			if (!sub) {
				QString title = QString::fromLatin1(effect.group);
				for (const auto &[group, label] : groupLabels)
					if (qstrcmp(group, effect.group) == 0)
						title = label;
				sub = menu.addMenu(title);
			}
			in = sub;
		}
		QAction *a = in->addAction(tr(effect.label));
		a->setCheckable(true);
		a->setChecked(current.typeId == QLatin1String(effect.name));
		a->setData(QString::fromLatin1(effect.name));
		if (a->isChecked() && in != &menu)
			in->setTitle(in->title() + QStringLiteral("  \u2713"));
	}
	menu.addSeparator();
	// Stinger 1-4: four stingers of the project, any button can run any of them (and the API's Stinger1..4).
	std::map<QAction *, int> chooseStinger, configureStinger;
	for (int n = 0; n < 4; n++) {
		const StingerSettings &bank = engine->stingerBank(n);
		QMenu *sub = menu.addMenu(
			tr("Stinger %1").arg(n + 1) +
			(bank.path.isEmpty() ? QString() : QStringLiteral(": ") + QFileInfo(bank.path).fileName()));
		QAction *use = sub->addAction(tr("Use Stinger %1").arg(n + 1));
		use->setCheckable(true);
		use->setChecked(TransitionEffects::stingerIndex(current.typeId) == n);
		chooseStinger[use] = n;
		QAction *edit =
			sub->addAction(bank.path.isEmpty() ? tr("Choose a video or title...") : tr("Settings..."));
		configureStinger[edit] = n;
	}
	menu.addSeparator();
	QAction *duration = menu.addAction(tr("Duration: %1 ms...").arg(current.durationMs));
	duration->setEnabled(TransitionEffects::stingerIndex(current.typeId) <
			     0); // a stinger runs as long as its video

	QAction *chosen = menu.exec(anchor->mapToGlobal(QPoint(anchor->width(), 0)));
	if (!chosen)
		return;
	if (chosen == duration) {
		bool ok = false;
		const int ms = QInputDialog::getInt(this, tr("Transition duration"), tr("Milliseconds:"), current.durationMs, 0,
						    10000, 100, &ok);
		if (ok)
			engine->setSlotDuration(slot, ms);
	} else if (chooseStinger.count(chosen)) {
		const int n = chooseStinger[chosen];
		if (engine->stingerBank(n).path.isEmpty()) {
			editStinger(slot, engine->stingerBank(n), n); // nothing in it yet: choose its video first
		} else {
			engine->setSlotType(slot, QStringLiteral("Stinger%1").arg(n + 1));
		}
	} else if (configureStinger.count(chosen)) {
		const int n = configureStinger[chosen];
		editStinger(slot, engine->stingerBank(n), n);
	} else {
		engine->setSlotType(slot, chosen->data().toString());
	}
}

// The Stinger window of Stinger 1-4 (`bank`; -1: the one the button runs): its video or title and its cut point
// (StingerDialog). OK or Apply: the button runs it.
void MainWindow::editStinger(int slot, const StingerSettings &settings, int bank)
{
	if (bank < 0) {
		bank = TransitionEffects::stingerIndex(engine->slot(slot).typeId);
		if (bank < 0) {
			bank = slot;
		}
	}
	const QString name = QStringLiteral("stingerBank%1").arg(bank);
	if (QDialog *open = AppWindow::find(this, name)) {
		AppWindow::show(open);
		return;
	}
	auto apply = [this, bank, slot](const StingerSettings &changed) {
		const StingerSettings &now = engine->stingerBank(bank);
		if (now.path != changed.path || now.pointMs != changed.pointMs || now.values != changed.values ||
		    now.bindings != changed.bindings) {
			engine->setStingerBank(bank, changed);
		}
		if (TransitionEffects::stingerIndex(engine->slot(slot).typeId) != bank) {
			engine->setSlotType(slot, QStringLiteral("Stinger%1").arg(bank + 1));
		}
	};
	auto *dialog = new StingerDialog(tr("Stinger %1").arg(bank + 1), settings, this, engine, apply);
	dialog->setObjectName(name);
	AppWindow::showDialog(dialog, [this, slot, bank, dialog, apply](bool accepted) {
		if (!accepted)
			return;
		if (dialog->removed()) {
			engine->setStingerBank(bank, {});
			engine->setSlotType(slot, QStringLiteral("Fade"));
		} else {
			apply(dialog->settings());
		}
	});
}

// List panel > Transition: how that List goes from one item to the next.
void MainWindow::editListTransition(Input *list)
{
	const QString name = QStringLiteral("listTransition%1").arg(list->id);
	if (QDialog *open = AppWindow::find(this, name)) {
		AppWindow::show(open);
		return;
	}
	StingerSettings suggested;
	for (int i = 0; suggested.path.isEmpty() && i < Engine::TransitionSlotCount; i++)
		suggested = engine->slot(i).stinger;
	auto *dialog = new ListTransitionDialog(list, suggested, this, engine);
	dialog->setObjectName(name);
	AppWindow::showDialog(dialog, [this, dialog, id = list->id](bool accepted) {
		if (Input *edited = engine->findInput(id); edited && accepted)
			engine->setListTransition(edited, dialog->transition(), dialog->fadeMs(), dialog->stinger());
	});
}

void MainWindow::onTBarMoved(int value)
{
	// The bar rests at either end; moving it all the way across completes the transition.
	float t = float(std::abs(value - tbarRest)) / 100.0f;
	engine->setTBar(t);
	if (t >= 1.0f)
		tbarRest = value;
}

// ---------------------------------------------------------------------------
// Outputs

void MainWindow::toggleRecord()
{
	if (engine->recording()) {
		engine->stopRecording();
		return;
	}
	QString error;
	if (!engine->startRecording(&error))
		showMessage(this, tr("Recording"), error);
	refreshState();
}

void MainWindow::toggleStream()
{
	if (engine->streaming()) {
		// Ending a live stream by a slip of the mouse must not happen: ask first.
		QStringList live;
		for (int c = 0; c < StreamSettings::Count; c++)
			if (engine->streaming(c)) {
				const StreamSettings &st = engine->streamSettings(c);
				live << (st.name.isEmpty() ? tr("Stream %1").arg(c + 1) : st.name);
			}
		if (!confirmDestructive(this, tr("Streaming"), tr("Stop streaming?"), tr("Stop"),
					tr("On air now: %1").arg(live.join(QStringLiteral(", ")))))
			return;
		engine->stopStreaming();
		return;
	}
	// Stream starts the enabled channels with the saved settings; only asks when none is
	// configured yet.
	bool ready = false;
	for (int c = 0; c < StreamSettings::Count; c++)
		ready = ready || (engine->streamSettings(c).enabled && engine->streamSettings(c).configured());
	if (!ready) {
		showStreamSettings(true); // its Start button goes on from here
		refreshState();
		return;
	}
	startStream();
}

void MainWindow::startStream()
{
	QString error;
	if (!engine->startStreaming(&error))
		showMessage(this, tr("Streaming"), error);
	refreshState();
}

void MainWindow::showRecordingSettings()
{
	if (QDialog *open = AppWindow::find(this, QStringLiteral("recordingSettings"))) {
		AppWindow::show(open);
		return;
	}
	const RecordingSettings current = engine->recordingSettings();
	auto *dialog = new QDialog(this);
	dialog->setObjectName(QStringLiteral("recordingSettings"));
	dialog->setWindowTitle(tr("Recording Settings"));
	auto *form = new QFormLayout(dialog);

	// What each output shows is chosen in Settings > Outputs.
	auto *output = new QComboBox(dialog);
	for (int o = 1; o <= NetOutputSettings::Count; o++)
		output->addItem(engine->outputLabel(o), o);
	output->setCurrentIndex(std::max(0, output->findData(current.output)));
	form->addRow(tr("Record"), output);

	auto *folderRow = new QWidget(dialog);
	auto *fl = new QHBoxLayout(folderRow);
	fl->setContentsMargins(0, 0, 0, 0);
	auto *folder = new QLineEdit(current.folder.isEmpty()
					     ? QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)
					     : current.folder,
				     folderRow);
	folder->setMinimumWidth(360);
	auto *browse = new QPushButton(tr("Browse..."), folderRow);
	connect(browse, &QPushButton::clicked, dialog, [dialog, folder] {
		QString dir = QFileDialog::getExistingDirectory(dialog, tr("Recording Folder"), folder->text());
		if (!dir.isEmpty())
			folder->setText(QDir::toNativeSeparators(dir));
	});
	fl->addWidget(folder, 1);
	fl->addWidget(browse);
	form->addRow(tr("Folder"), folderRow);

	auto *format = new QComboBox(dialog);
	format->addItem(tr("MP4 (H.264 + AAC)"), QStringLiteral("mp4"));
	format->addItem(tr("MKV (survives a power cut)"), QStringLiteral("mkv"));
	format->addItem(tr("MOV"), QStringLiteral("mov"));
	format->setCurrentIndex(std::max(0, format->findData(current.format)));
	form->addRow(tr("Format"), format);

	auto *video = new QSpinBox(dialog);
	video->setRange(1000, 100000);
	video->setSingleStep(1000);
	video->setSuffix(tr(" kbps"));
	video->setValue(current.videoKbps);
	form->addRow(tr("Video"), video);

	auto *audio = new QComboBox(dialog);
	for (int kbps : {128, 160, 192, 256, 320})
		audio->addItem(tr("%1 kbps").arg(kbps), kbps);
	audio->setCurrentIndex(std::max(0, audio->findData(current.audioKbps)));
	form->addRow(tr("Audio"), audio);

	if (engine->recording())
		form->addRow(new QLabel(tr("The recording now running goes on as it is; changes are for the next one."), dialog));

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, dialog);
	connect(buttons, &QDialogButtonBox::accepted, dialog, &QDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
	form->addRow(buttons);
	AppWindow::showDialog(dialog, [this, output, folder, format, video, audio](bool accepted) {
		if (!accepted)
			return;
		RecordingSettings updated;
		updated.folder = QDir::fromNativeSeparators(folder->text().trimmed());
		updated.format = format->currentData().toString();
		updated.videoKbps = video->value();
		updated.audioKbps = audio->currentData().toInt();
		updated.output = output->currentData().toInt();
		engine->setRecordingSettings(updated);
	});
}

// showStreamSettings: MainWindowStreamSettings.cpp

void MainWindow::showSettings(int page)
{
	if (QDialog *open = AppWindow::find(this, QStringLiteral("settings"))) {
		static_cast<SettingsDialog *>(open)->setPage(page);
		AppWindow::show(open);
		return;
	}
	auto *dialog = new SettingsDialog(engine, SettingsDialog::Page(page), this);
	dialog->setObjectName(QStringLiteral("settings"));
	AppWindow::showDialog(dialog, [this](bool accepted) {
		for (int d = 0; accepted && d < int(fullscreenWindows.size()); d++) {
			// Only a Fullscreen that is showing: a closed one is kept hidden (to open again quickly), and
			// placing it showed it again - OK in Settings switched Fullscreen on by itself.
			if (!fullscreenWindows[size_t(d)] || !fullscreenWindows[size_t(d)]->isVisible())
				continue;
			if (fullscreenTarget(d))
				placeFullscreen(d); // the monitor may have changed
			else
				hideFullscreen(d); // that Fullscreen was switched off (None)
		}
		mixer->refresh();
	});
}

// The obsMix Controller (docs/44) is a program of its own, next to obsmix.exe: opened apart, it lives on its own.
void MainWindow::openController()
{
#ifdef _WIN32
	const QString program = QCoreApplication::applicationDirPath() + QStringLiteral("/obsmix-controller.exe");
#else
	const QString program = QCoreApplication::applicationDirPath() + QStringLiteral("/obsmix-controller");
#endif
	if (!QFileInfo::exists(program) || !QProcess::startDetached(program, {}, QCoreApplication::applicationDirPath()))
		showMessage(this, tr("obsMix Controller"), tr("The obsMix Controller could not be opened (%1).").arg(QDir::toNativeSeparators(program)));
}

void MainWindow::showPerformance()
{
	PerformanceWindow::showWindow(engine, systemStats.get(), this);
}

// Camera button: the Output picture as JPG (Pictures/obsMix). The button flashes green when saved,
// red if it failed; right click opens the folder.
void MainWindow::takeSnapshot()
{
	QPointer<QPushButton> button = snapshotButton;
	engine->saveSnapshot(QString(), this, [button](const QString &file) {
		if (!button)
			return;
		button->setStyleSheet(file.isEmpty() ? QStringLiteral("background: #B00000;") : QStringLiteral("background: #2EA043;"));
		QTimer::singleShot(700, button, [button] {
			if (button)
				button->setStyleSheet(QString());
		});
	});
}

// The lock: what changes the list of inputs stops (Add Input, close, clone, Change, moving, files
// dropped). The button turns red and shows a closed lock while on; kept between sessions.
void MainWindow::setInputsLocked(bool on)
{
	inputsLocked = on;
	QSettings().setValue("inputsLocked", on);
	if (lockButton) {
		lockButton->setIcon(Icons::icon(on ? Icons::Glyph::Lock : Icons::Glyph::Unlock));
		lockButton->setStyleSheet(on ? QStringLiteral("background: #B00000;") : QString());
	}
	for (QPushButton *b : addInputButtons)
		b->setEnabled(!on);
	for (auto &[input, tile] : tiles)
		tile->setLocked(on);
}

bool MainWindow::fullscreenOn() const
{
	for (const auto &window : fullscreenWindows)
		if (window && window->isVisible())
			return true;
	return false;
}

// Off = hidden, not destroyed: making its display again cost 6-12 lost frames each time (Linux/NVIDIA,
// measured 2026-12-02). Hidden, it draws nothing. Destroyed when obsMix closes.
void MainWindow::hideFullscreen(int display)
{
	QWidget *window = fullscreenWindows[size_t(display)];
	if (!window)
		return;
	window->hide();
	withFullscreenView(window, [](auto *view) { view->setDrawing(false); });
}

// Fullscreen 1 and 2: the button opens every Fullscreen that has a monitor, or closes them.
void MainWindow::toggleFullscreen()
{
	if (fullscreenOn()) {
		for (int d = 0; d < int(fullscreenWindows.size()); d++)
			hideFullscreen(d);
		return;
	}
	for (int d = 0; d < int(fullscreenWindows.size()); d++) {
		if (!fullscreenTarget(d))
			continue;
		// The Output, or what the arrow next to Fullscreen chose (Preview, MultiView, an input); it
		// follows changes while open (refreshState).
		if (QWidget *kept = fullscreenWindows[size_t(d)]) {
			withFullscreenView(kept, [&](auto *view) {
				view->setSource(engine->fullscreenSource(d));
				view->setDrawing(true);
			});
			placeFullscreen(d);
			continue;
		}
		// X11 on a hybrid laptop: the Fullscreen without GL (FrameWindow.hpp).
		QWidget *window = nullptr;
		if (FrameWindow::wanted())
			window = new FrameWindow;
		else
			window = new ObsDisplay(ObsDisplay::Mode::Program);
		withFullscreenView(window, [&](auto *view) { view->setSource(engine->fullscreenSource(d)); });
		window->setWindowTitle(tr("obsMix — Fullscreen %1").arg(d + 1));
		// Only a triple click leaves fullscreen, so a stray click or key press during a show cannot.
		// Qt reports the 2nd click of a fast series as a double click, so count both as presses.
		auto presses = std::make_shared<std::pair<int, QElapsedTimer>>();
		auto press = [window, presses] {
			auto &[count, timer] = *presses;
			count = (timer.isValid() && timer.elapsed() <= QApplication::doubleClickInterval()) ? count + 1 : 1;
			timer.restart();
			if (count >= 3)
				window->close(); // hides it (closeEvent below is not overridden: a plain hide)
		};
		withFullscreenView(window, [&](auto *view) {
			using View = std::remove_pointer_t<decltype(view)>;
			connect(view, &View::clicked, window, press);
			connect(view, &View::doubleClicked, window, press);
		});
		// However it goes away (button, API, triple click, the window manager) it stops drawing and the
		// button follows.
		connect(window->windowHandle(), &QWindow::visibleChanged, this, [this, window](bool visible) {
			if (!visible)
				withFullscreenView(window, [](auto *view) { view->setDrawing(false); });
			QTimer::singleShot(0, this, [this] {
				fullscreenButton->setChecked(fullscreenOn());
				engine->setFullscreenShown(fullscreenOn());
			});
		});
		fullscreenWindows[size_t(d)] = window;
		placeFullscreen(d);
	}
	fullscreenButton->setChecked(fullscreenOn());
	engine->setFullscreenShown(fullscreenOn());
}

// ---------------------------------------------------------------------------
// Audio mixer: resizable, can float in its own window (another monitor) and dock back

namespace {

// Top-level window that hosts the mixer while it floats. Closing it docks the mixer back.
class FloatingPanelWindow : public QWidget {
public:
	FloatingPanelWindow() : QWidget(nullptr, Qt::Window) {}
	std::function<void()> onClose;

protected:
	void closeEvent(QCloseEvent *event) override
	{
		if (onClose)
			onClose();
		event->accept();
	}
};

} // namespace

void MainWindow::updateMixerPin()
{
	mixerPin->setIcon(Icons::icon(Icons::Glyph::Pin));
}

QWidget *MainWindow::sideWidget(SidePage page) const
{
	switch (page) {
	case SideList:
		return listPanel;
	case SidePtz:
		return ptzPanel;
	case SideMixer:
		return mixer;
	default:
		return pluginPanels.at(size_t(page - SidePluginFirst)).widget;
	}
}

QString MainWindow::panelKey(SidePage page) const
{
	if (page >= SidePluginFirst)
		return QStringLiteral("plugin-") + pluginPanels.at(size_t(page - SidePluginFirst)).title;
	return QLatin1String(page == SideList ? "list" : page == SidePtz ? "ptz" : "mixer");
}

void MainWindow::syncSidePanel()
{
	// The docked panel shows the chosen page if it is docked (and open), else another docked one.
	auto docked = [this](SidePage p) { return !floating(p) && (p != SidePtz || ptzOpen); };
	if (!docked(sidePage))
		for (SidePage p : sidePages())
			if (docked(p)) {
				sidePage = p;
				break;
			}
	bool anyDocked = false;
	for (SidePage p : sidePages())
		anyDocked = anyDocked || docked(p);
	if (anyDocked && !floating(sidePage))
		sideStack->setCurrentWidget(sideWidget(sidePage));
	mixerPanel->setVisible(anyDocked && sideVisible);
	updateSideTabs();
}

void MainWindow::detachPanel(SidePage page)
{
	if (floating(page))
		return;
	QSettings settings;
	settings.setValue("mixer/splitter", inputSplitter->saveState());
	const QPoint where = mixerPanel->mapToGlobal(QPoint(0, 0));
	const QSize size = mixerPanel->size();

	QWidget *content = sideWidget(page);
	sideStack->removeWidget(content);
	auto *window = new FloatingPanelWindow;
	window->setWindowTitle(page >= SidePluginFirst ? QStringLiteral("obsMix — ") + pluginPanels.at(size_t(page - SidePluginFirst)).title
			       : page == SideList ? tr("obsMix — List")
			       : page == SidePtz  ? tr("obsMix — PTZ Positions")
						  : tr("obsMix — Audio Mixer"));
	window->setWindowIcon(windowIcon());
	window->setStyleSheet(Theme::styleSheet());
	auto *layout = new QHBoxLayout(window);
	layout->setContentsMargins(4, 4, 4, 4);
	layout->setSpacing(2);
	// Its own pin: back into the main window.
	auto *side = new QVBoxLayout;
	side->setContentsMargins(0, 2, 0, 0);
	auto *pin = new QPushButton(window);
	pin->setFixedSize(24, 24);
	pin->setIconSize(QSize(16, 16));
	pin->setFocusPolicy(Qt::NoFocus);
	pin->setIcon(Icons::icon(Icons::Glyph::Unpinned));
	connect(pin, &QPushButton::clicked, this, [this, page] { attachPanel(page, false); });
	side->addWidget(pin);
	side->addStretch();
	layout->addLayout(side);
	layout->addWidget(content, 1);
	content->show();

	const QByteArray geometry = settings.value(QStringLiteral("%1/windowGeometry").arg(panelKey(page))).toByteArray();
	if (geometry.isEmpty() || !window->restoreGeometry(geometry)) {
		// First time: where the panel was, a little larger.
		window->resize(std::max(size.width(), 480), std::max(size.height(), 420));
		window->move(where);
	}
	// Closing the floating PTZ panel closes it (Manage opens it again); the others dock back.
	if (page == SidePtz)
		window->onClose = [this] { QTimer::singleShot(0, this, [this] { closePtzPanel(); }); };
	else
		window->onClose = [this, page] { attachPanel(page, false); };
	floatWindows[size_t(page)] = window;
	if (page == SideList) {
		const bool top = settings.value(QStringLiteral("list/alwaysOnTop"), false).toBool();
		window->setWindowFlag(Qt::WindowStaysOnTopHint, top);
		listPanel->setAlwaysOnTop(top);
	}
	window->show();
	settings.setValue(QStringLiteral("%1/floating").arg(panelKey(page)), true);
	syncSidePanel();
}

void MainWindow::attachPanel(SidePage page, bool keepFloatingSetting)
{
	auto *window = static_cast<FloatingPanelWindow *>(floatWindows[size_t(page)].data());
	if (!window)
		return;
	QSettings settings;
	settings.setValue(QStringLiteral("%1/windowGeometry").arg(panelKey(page)), window->saveGeometry());
	if (!keepFloatingSetting)
		settings.setValue(QStringLiteral("%1/floating").arg(panelKey(page)), false);
	if (page == SideList && !keepFloatingSetting) {
		settings.setValue(QStringLiteral("list/alwaysOnTop"), false);
		listPanel->setAlwaysOnTop(false);
	}
	window->onClose = nullptr;
	QWidget *content = sideWidget(page);
	sideStack->addWidget(content);
	floatWindows[size_t(page)] = nullptr;
	window->hide();
	window->deleteLater();
	if (!keepFloatingSetting) {
		sidePage = page; // docked back: it shows
		sideVisible = true;
		const QByteArray state = settings.value("mixer/splitter").toByteArray();
		if (!state.isEmpty())
			inputSplitter->restoreState(state);
	}
	syncSidePanel();
}

void MainWindow::restoreMixerLayout()
{
	QSettings settings;
	const QByteArray state = settings.value("mixer/splitter").toByteArray();
	if (state.isEmpty() || !inputSplitter->restoreState(state))
		inputSplitter->setSizes({1400, 420});
	for (SidePage page : {SideMixer, SideList, SidePtz})
		if ((page != SidePtz || ptzOpen) &&
		    settings.value(QStringLiteral("%1/floating").arg(panelKey(page)), false).toBool())
			QTimer::singleShot(0, this, [this, page] { detachPanel(page); });
	syncSidePanel();
}

void MainWindow::showPtzPositions(Input *camera)
{
	ptzPanel->setCamera(camera);
	ptzOpen = true;
	QSettings().setValue("ptz/open", true);
	// Where it was last time: floating in its window, or the tab beside List / Audio Mixer.
	if (!floating(SidePtz) && QSettings().value("ptz/floating", false).toBool())
		detachPanel(SidePtz);
	showSidePage(SidePtz);
}

void MainWindow::closePtzPanel()
{
	if (!ptzOpen)
		return;
	if (floating(SidePtz))
		attachPanel(SidePtz, true); // its window goes; it opens floating again next time
	ptzOpen = false;
	QSettings().setValue("ptz/open", false);
	syncSidePanel();
}

QScreen *MainWindow::fullscreenTarget(int display) const
{
	// Settings > Display > Fullscreen 1 / 2.
	const QString chosen = QSettings().value(display == 0 ? "fullscreen/screen" : "fullscreen2/screen").toString();
	const QList<QScreen *> screens = QGuiApplication::screens();
	for (QScreen *screen : screens)
		if (screen->name() == chosen)
			return screen;
	if (display > 0)
		return nullptr; // Fullscreen 2: off unless it has a monitor that is connected
	// Nothing chosen (or that monitor is gone): prefer a second screen.
	for (QScreen *screen : screens)
		if (screen != QGuiApplication::primaryScreen())
			return screen;
	return QGuiApplication::primaryScreen();
}

void MainWindow::placeFullscreen(int display)
{
	QWidget *window = fullscreenWindows[size_t(display)];
	QScreen *screen = fullscreenTarget(display);
	if (!window || !screen)
		return;
	// Kept from last time on the same monitor: straight back to full screen (going through a normal
	// window first resized its picture twice).
	if (window->windowHandle() && window->windowHandle()->screen() == screen && window->geometry() == screen->geometry()) {
		window->showFullScreen();
		return;
	}
	window->showNormal();
	if (window->windowHandle())
		window->windowHandle()->setScreen(screen);
	window->setGeometry(screen->geometry());
	window->showFullScreen();
}

// The arrow next to Fullscreen chooses what it shows (the monitor is in Settings > Display).
void MainWindow::showFullscreenMenu(QPushButton *anchor)
{
	QMenu menu(this);
	const NetOutputSettings &config = engine->netOutputSettings();
	// Display 1, and Display 2 when Fullscreen 2 has a monitor (Settings > Display).
	for (int d = 0; d < NetOutputSettings::FullscreenCount; d++) {
		if (d > 0 && !fullscreenTarget(d))
			continue;
		QMenu *display = menu.addMenu(tr("Display %1").arg(d + 1));
		auto add = [&](const QString &text, OutputSettings::Source source, int input) {
			QAction *a = display->addAction(text);
			a->setCheckable(true);
			a->setChecked(config.fullscreen[size_t(d)] == source &&
				      (source != OutputSettings::Source::Input || config.fullscreenInput[size_t(d)] == input));
			a->setData(QVariantList{d, int(source), input});
		};
		add(tr("Output"), OutputSettings::Source::Program, 0);
		add(tr("Preview"), OutputSettings::Source::Preview, 0);
		add(tr("MultiView"), OutputSettings::Source::MultiView, 0);
		display->addSeparator();
		for (int n = 1; n <= int(engine->inputs().size()); n++)
			add(tr("Input %1  %2").arg(n).arg(engine->inputs()[size_t(n - 1)]->name), OutputSettings::Source::Input, n);
	}

	QAction *chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
	if (!chosen || chosen->data().toList().size() != 3)
		return;
	const QVariantList v = chosen->data().toList();
	const int d = v[0].toInt();
	engine->setFullscreenSource(d, OutputSettings::Source(v[1].toInt()), v[2].toInt());
	if (auto *window = qobject_cast<ObsDisplay *>(fullscreenWindows[size_t(d)].data()))
		window->setSource(engine->fullscreenSource(d));
}

void MainWindow::showUpdates(bool checkNow)
{
	UpdateWindow::showWindow(
		this, Updater::instance(), [this] { return engine->recording() || engine->streaming(); },
		[this] {
			closingForUpdate = true;
			if (!close())
				closingForUpdate = false; // the Title Designer kept it open (unsaved work)
		},
		checkNow);
}

void MainWindow::showBigPreview(Input *input)
{
	// One preview inside this window (not a window per click, which went behind).
	bigPreview->showInput(input, engine->baseWidth(), engine->baseHeight());
}

void MainWindow::closeEvent(QCloseEvent *event)
{
	// Always ask: closing by mistake during a live production takes everything off air.
	const QString question = engine->recording() || engine->streaming()
					 ? tr("Recording or streaming is still on. Close obsMix anyway?")
					 : tr("Close obsMix?");
	// An update closes it with the operator's yes already given (UpdateWindow).
	if (!closingForUpdate && !confirmDestructive(this, QStringLiteral("obsMix"), question, tr("Close"))) {
		event->ignore();
		return;
	}
	// The Title Designer closes with obsMix (it would keep the app running), asking about unsaved work.
	if (!TitleDesigner::closeWindow()) {
		event->ignore();
		return;
	}
	AppWindow::closeAll(this);
	for (auto &window : fullscreenWindows)
		delete window.data(); // kept hidden while obsMix runs; destroyed before libobs shuts down
	// Remember the mixer layout, then bring a floating mixer home so it is destroyed with this
	// window (before libobs shuts down) while still reopening floating next time.
	// Bring floating panels home so they are destroyed with this window (before libobs shuts
	// down) while still reopening floating next time.
	bool anyFloating = false;
	for (SidePage page : sidePages())
		anyFloating = anyFloating || floating(page);
	if (!anyFloating)
		QSettings().setValue("mixer/splitter", inputSplitter->saveState());
	for (SidePage page : sidePages())
		attachPanel(page, true);
	event->accept();
}

void MainWindow::setPluginPanelAlwaysOnTop(QWidget *panel, bool on)
{
	for (size_t i = 0; i < pluginPanels.size(); ++i) {
		if (pluginPanels[i].widget != panel) {
			continue;
		}
		const auto page = SidePage(int(SidePluginFirst) + int(i));
		if (on && !floating(page)) {
			detachPanel(page);
		}
		if (floating(page)) {
			QWidget *floatingWindow = floatWindows[size_t(page)];
			floatingWindow->setWindowFlag(Qt::WindowStaysOnTopHint, on);
			floatingWindow->show();
		}
		return;
	}
}
