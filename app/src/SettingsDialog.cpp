#include "SettingsDialog.hpp"
#include "SupportWindow.hpp"
#include "Language.hpp"
#include "Plugins.hpp"
#include "Omt.hpp"
#include "Shortcuts.hpp"
#include "ShortcutsWindow.hpp"
#include "Scripts.hpp"
#include "ScriptsPanel.hpp"
#include "Widgets.hpp"

#include "AudioEngine.hpp"
#include "Engine.hpp"
#include "Ndi.hpp"

#include <obs.h>

#include <QCheckBox>
#include <QComboBox>
#include <QCompleter>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QRegularExpression>
#include <QPushButton>
#include <QScreen>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QVBoxLayout>

SettingsDialog::SettingsDialog(Engine *engine_, Page page, QWidget *parent) : PageDialog(parent), engine(engine_)
{
	setWindowTitle(tr("Settings"));
	resize(1070, 672);

	addPage(tr("Display"), displayPage());
	addPage(Omt::Supported ? tr("Outputs / NDI / OMT / SRT") : tr("Outputs / NDI / SRT"), outputsPage()); // SettingsOutputs.cpp
	addPage(tr("Recording"), recordingPage());
	addPage(tr("Audio"), audioPage());
	addPage(tr("Audio Outputs"), audioOutputsPage());
	addPage(tr("Web Controller / API"), apiPage()); // SettingsApi.cpp
	addPage(QStringLiteral("ptzBridge"), ptzBridgePage()); // SettingsPtzBridge.cpp
	::Shortcuts *shortcuts = ::Shortcuts::instance(); // the main window's (none in a bare test)
	addPage(tr("Shortcuts"), shortcuts ? createShortcutsPanel(engine, shortcuts, this) : new QWidget(this)); // ShortcutsWindow.cpp
	Scripts *scripts = Scripts::instance();
	addPage(tr("Scripting"), scripts ? new ScriptsPanel(scripts, this) : new QWidget(this)); // ScriptsPanel.cpp
	addPage(tr("Plugins"), pluginsPage());
	addPage(tr("About"), aboutPage());

	footerLayout()->addStretch(1);
	QPushButton *ok = addFooterButton(tr("OK"));
	QPushButton *cancel = addFooterButton(tr("Cancel"));
	ok->setDefault(true);
	connect(ok, &QPushButton::clicked, this, &QDialog::accept);
	connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
	setPage(page);
}

void SettingsDialog::accept()
{
	for (const auto &apply : applyChanges)
		apply();
	QDialog::accept();
}

QWidget *SettingsDialog::displayPage()
{
	auto *page = new FormPage;
	auto *language = new QComboBox(page);
	language->setMinimumWidth(430);
	for (const Language::Option &o : Language::available()) {
		language->addItem(o.name, o.code);
		if (o.code == Language::chosen())
			language->setCurrentIndex(language->count() - 1);
	}
	page->addRow(tr("Language:"), language, true);
	page->addNote(tr("Cut, Fade, Wipe and the other switcher terms stay in English. A new language shows the next time obsMix opens."));
	page->addSpacing(18);
	applyChanges.push_back([this, language] {
		const QString code = language->currentData().toString();
		if (code == Language::chosen())
			return;
		Language::choose(code);
		showMessage(this, tr("Language"), tr("%1 shows the next time obsMix opens.").arg(language->currentText()));
	});

	// Master Frame Rate and Output Size: Program, recording and streaming all use them.
	struct Rate {
		const char *label;
		uint32_t num, den;
	};
	static const Rate rates[] = {{"23.976", 24000, 1001}, {"24", 24, 1},   {"25", 25, 1},
				     {"29.97", 30000, 1001}, {"30", 30, 1},   {"50", 50, 1},
				     {"59.94", 60000, 1001}, {"60", 60, 1}};
	auto *rate = new QComboBox(page);
	rate->setMinimumWidth(430);
	for (const Rate &r : rates) {
		rate->addItem(QStringLiteral("%1 fps").arg(QLatin1String(r.label)), QList<QVariant>{r.num, r.den});
		if (uint64_t(r.num) * engine->frameRateDen() == uint64_t(engine->frameRateNum()) * r.den)
			rate->setCurrentIndex(rate->count() - 1);
	}
	page->addRow(tr("Master Frame Rate:"), rate, true);

	struct Size {
		uint32_t w, h;
		const char *note;
	};
	static const Size sizes[] = {{3840, 2160, "4K UHD"},   {2560, 1440, "QHD"},     {1920, 1080, "Full HD"},
				     {1280, 720, "HD"},        {1024, 576, "SD 16:9"},  {720, 576, "PAL"},
				     {720, 480, "NTSC"},       {1080, 1920, "Vertical"}, {720, 1280, "Vertical HD"},
				     {1080, 1080, "Square"},   {1080, 1350, "Portrait 4:5"}};
	auto *size = new QComboBox(page);
	size->setMinimumWidth(430);
	size->setEditable(true); // any WIDTHxHEIGHT can be typed
	size->setCompleter(nullptr); // typed sizes stay as typed (no jump to a listed one)
	for (const Size &s : sizes)
		size->addItem(QStringLiteral("%1x%2  (%3)").arg(s.w).arg(s.h).arg(QLatin1String(s.note)));
	const QString current = QStringLiteral("%1x%2").arg(engine->baseWidth()).arg(engine->baseHeight());
	const int found = size->findText(current, Qt::MatchStartsWith);
	if (found >= 0)
		size->setCurrentIndex(found);
	else
		size->setEditText(current);
	page->addRow(tr("Output Size:"), size, true);

	const bool busy = engine->recording() || engine->streaming();
	rate->setEnabled(!busy);
	size->setEnabled(!busy);
	page->addNote(busy ? tr("Stop Recording and Streaming to change the output size or frame rate.")
			   : tr("Program, recording and streaming use this format. Changing it restarts the video for a moment."));
	page->addSpacing(18);

	applyChanges.push_back([this, rate, size] {
		const QRegularExpressionMatch m =
			QRegularExpression(QStringLiteral("^(\\d+)\\s*[xX*]\\s*(\\d+)")).match(size->currentText().trimmed());
		const QList<QVariant> r = rate->currentData().toList();
		if (r.size() != 2)
			return;
		if (!m.hasMatch()) {
			showMessage(this, tr("Settings"), tr("Output Size must be WIDTHxHEIGHT, e.g. 1920x1080."));
			return;
		}
		QString error;
		if (!engine->setVideoFormat(m.captured(1).toUInt(), m.captured(2).toUInt(), r[0].toUInt(), r[1].toUInt(),
					    &error))
			showMessage(this, tr("Settings"), error);
	});

	// Fullscreen 1 | Fullscreen 2: the monitor of each (what they show: the arrow next to
	// Fullscreen, or Outputs). Fullscreen 2 is off until it has a monitor.
	auto *tabs = new QHBoxLayout;
	tabs->setSpacing(6);
	auto *display = new QStackedWidget(page);
	const QList<QScreen *> screens = QGuiApplication::screens();
	std::vector<QPushButton *> tabButtons;
	for (int f = 0; f < 2; f++) {
		auto *tab = new QPushButton(tr("Fullscreen %1").arg(f + 1), page);
		tab->setCheckable(true);
		tab->setAutoExclusive(true);
		tab->setChecked(f == 0);
		tabs->addWidget(tab);
		tabButtons.push_back(tab);
		auto *combo = new QComboBox(display);
		combo->setMinimumWidth(430);
		combo->addItem(f == 0 ? tr("Automatic (the second monitor, if there is one)") : tr("None"), QString());
		for (int i = 0; i < screens.size(); i++) {
			QScreen *screen = screens[i];
			const QRect g = screen->geometry();
			const qreal dpr = screen->devicePixelRatio();
			combo->addItem(tr("%1: %2 (%3×%4)")
					       .arg(i + 1)
					       .arg(screen->model().isEmpty() ? screen->name() : screen->model())
					       .arg(int(g.width() * dpr))
					       .arg(int(g.height() * dpr)),
				       screen->name());
		}
		const QString key = f == 0 ? QStringLiteral("fullscreen/screen") : QStringLiteral("fullscreen2/screen");
		combo->setCurrentIndex(std::max(0, combo->findData(QSettings().value(key).toString())));
		display->addWidget(combo);
		applyChanges.push_back([combo, key] { QSettings().setValue(key, combo->currentData().toString()); });
		connect(tab, &QPushButton::clicked, display, [display, f] { display->setCurrentIndex(f); });
	}
	tabs->addStretch(1);
	page->addRow(tr("Fullscreen:"), tabs, true);
	page->addRow(tr("Display:"), display);
	return page;
}

QWidget *SettingsDialog::recordingPage()
{
	auto *page = new QWidget;
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(24, 18, 24, 18);
	l->setSpacing(10);
	auto *title = new QLabel(tr("Default Folder for Recordings"), page);
	title->setObjectName("heading");
	l->addWidget(title);
	auto *row = new QHBoxLayout;
	const RecordingSettings current = engine->recordingSettings();
	auto *folder = new QLineEdit(QDir::toNativeSeparators(
					     current.folder.isEmpty()
						     ? QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)
						     : current.folder),
				     page);
	auto *browse = new QPushButton(tr("Browse"), page);
	connect(browse, &QPushButton::clicked, this, [this, folder] {
		const QString dir = QFileDialog::getExistingDirectory(this, tr("Recording folder"), folder->text());
		if (!dir.isEmpty())
			folder->setText(QDir::toNativeSeparators(dir));
	});
	row->addWidget(folder, 1);
	row->addWidget(browse);
	l->addLayout(row);
	auto *note = new QLabel(tr("Which output is recorded, format and quality: ⚙ next to Record."), page);
	note->setObjectName("hint");
	l->addWidget(note);
	l->addStretch(1);
	applyChanges.push_back([this, folder, opened = folder->text()] {
		if (folder->text() == opened)
			return;
		RecordingSettings s = engine->recordingSettings();
		s.folder = QDir::fromNativeSeparators(folder->text().trimmed());
		engine->setRecordingSettings(s);
	});
	return page;
}

QWidget *SettingsDialog::audioPage()
{
	AudioEngine *audio = engine->audio();
	auto *page = new FormPage;
	auto option = [this, page](const QString &text, bool value, std::function<void(bool)> apply) {
		auto *check = new QCheckBox(text, page);
		check->setChecked(value);
		page->addField(check);
		applyChanges.push_back([check, apply] { apply(check->isChecked()); });
	};
	option(tr("Automatically Mix Audio"), audio->autoMixDefault(), [audio](bool v) { audio->setAutoMixDefault(v); });
	option(tr("Fade To Black includes Audio"), audio->ftbIncludesAudio(),
	       [audio](bool v) { audio->setFtbIncludesAudio(v); });
	page->addNote(tr("Automatically Mix Audio: new inputs start with Auto on (the sound follows the video)."));
	return page;
}

QWidget *SettingsDialog::audioOutputsPage()
{
	AudioEngine *audio = engine->audio();
	auto *page = new QWidget;
	auto *outer = new QVBoxLayout(page);
	outer->setContentsMargins(24, 18, 24, 18);
	auto *grid = new QGridLayout;
	grid->setHorizontalSpacing(12);
	grid->setVerticalSpacing(8);
	outer->addLayout(grid);

	QStringList deviceIds;
	const QStringList deviceNames = AudioEngine::outputDevices(&deviceIds);
	auto deviceCombo = [&](int output) {
		auto *combo = new QComboBox(page);
		combo->addItem(tr("None"), QString());
#ifdef _WIN32
		combo->addItem(tr("Default Windows Playback Device"), QString::fromLatin1(AudioEngine::SystemDefaultDevice));
#else
		combo->addItem(tr("Default Playback Device"), QString::fromLatin1(AudioEngine::SystemDefaultDevice));
#endif
		for (int i = 0; i < deviceNames.size(); i++)
			combo->addItem(deviceNames[i], deviceIds[i]);
		const int current = combo->findData(audio->outputDevice(output));
		combo->setCurrentIndex(current < 0 ? 0 : current);
		combo->setMinimumWidth(400);
		// Only what was changed here: things go on being changed elsewhere while this window is open.
		applyChanges.push_back([audio, combo, output, opened = combo->currentIndex()] {
			if (combo->currentIndex() != opened)
				audio->setOutputDevice(output, combo->currentData().toString());
		});
		return combo;
	};
	auto heading = [page](const QString &text, Qt::Alignment align = Qt::AlignRight | Qt::AlignVCenter) {
		auto *l = new QLabel(text, page);
		l->setObjectName("heading");
		l->setAlignment(align);
		return l;
	};

	int row = 0;
	grid->addWidget(heading(tr("Master Output")), row, 0);
	grid->addWidget(deviceCombo(AudioEngine::MasterOutput), row++, 1);
	grid->addWidget(heading(tr("Headphones")), row, 0);
	grid->addWidget(deviceCombo(AudioEngine::HeadphonesOutput), row++, 1);
	grid->setRowMinimumHeight(row++, 18);

	grid->addWidget(heading(tr("Bus"), Qt::AlignCenter), row, 0);
	grid->addWidget(heading(tr("Output Device"), Qt::AlignLeft | Qt::AlignVCenter), row, 1);
	grid->addWidget(heading(tr("Enable"), Qt::AlignCenter), row, 2);
	grid->addWidget(heading(tr("Name"), Qt::AlignLeft | Qt::AlignVCenter), row, 3);
	grid->addWidget(heading(tr("To Master"), Qt::AlignCenter), row++, 4);
	for (int b = 0; b < AudioEngine::BusCount; b++) {
		const AudioEngine::Bus bus = audio->bus(b);
		auto *letter = heading(AudioEngine::busLetter(b));
		auto *on = new QCheckBox(page);
		on->setChecked(bus.enabled);
		auto *name = new QLineEdit(bus.name, page);
		name->setPlaceholderText(AudioEngine::busLetter(b));
		name->setMaximumWidth(150);
		auto *toMaster = new QCheckBox(page);
		toMaster->setChecked(bus.toMaster);
		grid->addWidget(letter, row, 0);
		grid->addWidget(deviceCombo(AudioEngine::FirstBusOutput + b), row, 1);
		grid->addWidget(on, row, 2, Qt::AlignCenter);
		grid->addWidget(name, row, 3);
		grid->addWidget(toMaster, row++, 4, Qt::AlignCenter);
		applyChanges.push_back([audio, b, bus, on, name, toMaster] {
			if (bus.enabled != on->isChecked())
				audio->setBusEnabled(b, on->isChecked());
			if (bus.name != name->text().trimmed())
				audio->setBusName(b, name->text().trimmed());
			if (bus.toMaster != toMaster->isChecked())
				audio->setBusToMaster(b, toMaster->isChecked());
		});
	}
	grid->setColumnStretch(5, 1);
	auto *hint = new QLabel(tr("Tip: do not put Master and Headphones on the same device, or the sound comes out twice.") +
				    QStringLiteral("\n") +
				    tr("An enabled bus works without an output device: e.g. Video Call guests on the same bus, with that bus "
				       "as their return, hear each other (a green room) without going on air."),
				page);
	hint->setObjectName("hint");
	hint->setWordWrap(true);
	outer->addSpacing(6);
	outer->addWidget(hint);
	outer->addStretch(1);

	auto *bottom = new QGridLayout;
	bottom->setHorizontalSpacing(12);
	auto *defaultBus = new QComboBox(page);
	defaultBus->addItem(tr("Master"), AudioEngine::MasterBit);
	for (int b = 0; b < AudioEngine::BusCount; b++)
		defaultBus->addItem(AudioEngine::busLetter(b), 1u << (b + 1));
	defaultBus->addItem(tr("None"), 0u);
	defaultBus->setCurrentIndex(std::max(0, defaultBus->findData(audio->defaultRouting())));
	defaultBus->setMinimumWidth(400);
	bottom->addWidget(heading(tr("Default Bus for New Inputs")), 0, 0);
	bottom->addWidget(defaultBus, 0, 1);
	auto *allButtons = new QCheckBox(tr("Always show all Bus buttons in Audio Mixer"), page);
	allButtons->setChecked(audio->showAllBusButtons());
	bottom->addWidget(allButtons, 1, 1);
	bottom->setColumnStretch(2, 1);
	outer->addLayout(bottom);
	applyChanges.push_back([audio, defaultBus, allButtons] {
		audio->setDefaultRouting(defaultBus->currentData().toUInt());
		if (audio->showAllBusButtons() != allButtons->isChecked())
			audio->setShowAllBusButtons(allButtons->isChecked());
	});
	return page;
}

// Plugins (docs/47): what is in the plugins folder, each on or off from the next start.
QWidget *SettingsDialog::pluginsPage()
{
	auto *page = new FormPage;
	const QVector<Plugins::Info> all = Plugins::list();
	if (all.isEmpty())
		page->addNote(tr("No plugin installed. A plugin adds a feature not everyone needs; it is installed apart, into %1.")
				      .arg(QDir::toNativeSeparators(Plugins::folder())));
	for (const Plugins::Info &p : all) {
		auto *on = new QCheckBox(p.loaded ? QStringLiteral("%1  %2").arg(p.name, p.version) : p.file, page);
		on->setChecked(p.enabled);
		if (p.hasSettings) {
			auto *row = new QHBoxLayout;
			row->addWidget(on);
			auto *settings = new QPushButton(tr("Settings..."), page);
			connect(settings, &QPushButton::clicked, this, [this, file = p.file] { Plugins::showSettings(file, this); });
			row->addWidget(settings);
			row->addStretch(1);
			auto *holder = new QWidget(page);
			row->setContentsMargins(0, 0, 0, 0);
			holder->setLayout(row);
			page->addField(holder);
		} else {
			page->addField(on);
		}
		page->addNote(p.loaded ? p.file : !p.enabled ? tr("Off") : tr("Did not load: %1").arg(p.problem));
		applyChanges.push_back([on, file = p.file, was = p.enabled] {
			if (on->isChecked() != was)
				Plugins::setEnabled(file, on->isChecked());
		});
	}
	if (!all.isEmpty()) {
		page->addSpacing(18);
		page->addNote(tr("Turning a plugin on or off takes effect the next time obsMix opens."));
	}
	return page;
}

QWidget *SettingsDialog::aboutPage()
{
	auto *page = new QWidget;
	auto *l = new QVBoxLayout(page);
	l->setContentsMargins(24, 18, 24, 18);
	l->setSpacing(8);
	auto *title = new QLabel(QStringLiteral("obsMix"), page);
	title->setStyleSheet("font-size: 20pt; font-weight: bold;");
	l->addWidget(title);
	l->addWidget(new QLabel(tr("Live production switcher built on libobs (OBS Studio)."), page));
	l->addWidget(new QLabel(tr("Free software, GPL-2.0 licence."), page));
	l->addSpacing(12);
	const QString ndi = Ndi::runtimeVersion();
	auto *versions = new QLabel(tr("libobs %1\nQt %2\nNDI: %3\nGraphics card: %4")
					    .arg(QString::fromUtf8(obs_get_version_string()), QString::fromLatin1(qVersion()),
						 ndi.isEmpty() ? tr("runtime not installed") : ndi, engine->gpuName()),
				    page);
	versions->setObjectName("hint");
	versions->setTextInteractionFlags(Qt::TextSelectableByMouse);
	l->addWidget(versions);
	if (SupportWindow::available()) {
		l->addSpacing(16);
		auto *support = new QPushButton(tr("Support obsMix..."), page);
		connect(support, &QPushButton::clicked, this, [this] { SupportWindow::show(this); });
		auto *row = new QHBoxLayout;
		row->addWidget(support);
		row->addStretch(1);
		l->addLayout(row);
	}
	l->addStretch(1);
	return page;
}
