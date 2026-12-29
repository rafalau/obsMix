#include "ApiServer.hpp"
#include "PtzBridge.hpp"
#include "Language.hpp"
#include "Plugins.hpp"
#include "ObsDisplay.hpp"
#include "Engine.hpp"
#include "Widgets.hpp"
#include "MainWindow.hpp"
#include "MissingFiles.hpp"
#include "ProjectStore.hpp"
#include "SelfTest.hpp"
#include "TitleDesigner.hpp"
#include "SingleInstance.hpp"
#include "ShutdownWatchdog.hpp"
#include "SplashScreen.hpp"
#include "Title.hpp"
#include "LinuxWindows.hpp"
#include "Theme.hpp"
#include "UiWatchdog.hpp"

#include <util/base.h>

#include <QApplication>

#include <util/platform.h>
#include <QEvent>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QMessageBox>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

#include <cstdarg>
#include <cstdio>
#include <memory>

#if defined(__GLIBC__)
#include <malloc.h>
#endif
#include <mutex>

#if !defined(_WIN32) && !defined(__APPLE__)
#include <obs-nix-platform.h>
#endif

namespace {

FILE *logFile = nullptr;
std::mutex logMutex;

void logHandler(int level, const char *format, va_list args, void *)
{
	// Debug lines stay out (like OBS Studio): some plugins write one per frame (Linux PipeWire capture).
	if (level > LOG_INFO)
		return;
	char message[8192];
	vsnprintf(message, sizeof(message), format, args);

	// Outside the lock: this can repaint the splash, which may log again on this thread.
	Engine::observeLog(message);

	std::lock_guard<std::mutex> lock(logMutex);
	if (logFile) {
		QByteArray time = QTime::currentTime().toString("HH:mm:ss.zzz").toUtf8();
		fprintf(logFile, "%s: %s\n", time.constData(), message);
		fflush(logFile);
	}
	if (level <= LOG_WARNING)
		fprintf(stderr, "%s\n", message);
}

void openLog()
{
	QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/logs";
	QDir().mkpath(dir);
	QString path = dir + "/" + QDateTime::currentDateTime().toString("yyyy-MM-dd HH-mm-ss") + ".txt";
#ifdef _WIN32
	logFile = _wfopen(reinterpret_cast<const wchar_t *>(path.utf16()), L"w");
#else
	logFile = fopen(path.toUtf8().constData(), "w");
#endif
	base_set_log_handler(logHandler, nullptr);
}

// --demo: start with a few colour inputs so switching can be tried without any media.
void addDemoInputs(Engine &engine)
{
	const struct {
		const char *name;
		uint32_t abgr;
	} demo[] = {
		{"Vermelho", 0xFF2020C0},
		{"Verde", 0xFF20A020},
		{"Azul", 0xFFC06020},
		{"Amarelo", 0xFF20D0E0},
	};
	for (const auto &d : demo) {
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_int(settings, "color", d.abgr);
		obs_data_set_int(settings, "width", engine.baseWidth());
		obs_data_set_int(settings, "height", engine.baseHeight());
		engine.addInput(InputType::Colour, QString::fromUtf8(d.name), settings);
	}

#ifdef _WIN32
	// An audio input so the mixer has something to show (ships with Windows).
	const QString ring = QStringLiteral("C:/Windows/Media/Ring05.wav");
	if (QFile::exists(ring)) {
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "local_file", ring.toUtf8().constData());
		obs_data_set_bool(settings, "looping", true);
		obs_data_set_bool(settings, "restart_on_activate", false);
		obs_data_set_bool(settings, "close_when_inactive", false);
		engine.addInput(InputType::Video, QStringLiteral("Ring05.wav"), settings);
	}

	// A List input: two Windows wallpapers (3 s each) and a short sound, looping.
	QStringList list;
	for (const QString &dir : {QStringLiteral("C:/Windows/Web/Wallpaper/Windows"),
				   QStringLiteral("C:/Windows/Web/Wallpaper/Spotlight")}) {
		const QFileInfoList images = QDir(dir).entryInfoList({QStringLiteral("*.jpg")}, QDir::Files, QDir::Name);
		if (!images.isEmpty())
			list << images.first().absoluteFilePath();
	}
	if (QFile::exists(QStringLiteral("C:/Windows/Media/Alarm01.wav")))
		list.insert(1, QStringLiteral("C:/Windows/Media/Alarm01.wav"));
	if (list.size() >= 2) {
		if (Input *in = engine.addListInput(QStringLiteral("List"), list)) {
			in->imageSeconds = 3;
			engine.setLooping(in, true);
		}
	}
	// A one-file List with Loop: has to restart the same file at every pass.
	if (QFile::exists(QStringLiteral("C:/Windows/Media/Alarm02.wav")))
		if (Input *in = engine.addListInput(QStringLiteral("List 2"), {QStringLiteral("C:/Windows/Media/Alarm02.wav")}))
			engine.setLooping(in, true);
#endif
}

// The project was called "OpenMix" before; carry its saved settings over once.
void migrateOldSettings()
{
	QSettings current;
	if (!current.allKeys().isEmpty())
		return;
	QSettings old(QStringLiteral("OpenMix"), QStringLiteral("OpenMix"));
	for (const QString &key : old.allKeys())
		current.setValue(key, old.value(key));
}

// No hover tooltips anywhere in the app (the operator's choice, 2026-11-15): Qt's own ones
// included (tab bars, tool buttons, the OBS widgets).
class NoToolTips : public QObject {
public:
	using QObject::QObject;

protected:
	bool eventFilter(QObject *watched, QEvent *event) override
	{
		if (event->type() == QEvent::ToolTip)
			return true;
		return QObject::eventFilter(watched, event);
	}
};

} // namespace

int main(int argc, char *argv[])
{
#if defined(__GLIBC__)
	// Every video player has its own decoding thread and glibc gives each thread its own malloc
	// arena, which it rarely gives back: with many videos changing (Lists) the memory kept growing
	// (5.5 -> 7.2 GB in 15 min of the stress test). Four arenas: it settles (2.3 -> 2.6 GB), with
	// no frame lost. Before any thread starts. MALLOC_ARENA_MAX in the environment still wins.
	if (!qEnvironmentVariableIsSet("MALLOC_ARENA_MAX"))
		mallopt(M_ARENA_MAX, 4);
#endif
#if !defined(_WIN32) && !defined(__APPLE__)
	// The video displays (ObsDisplay) only work on X11: on a Wayland session run through XWayland.
	if (!qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
		qputenv("QT_QPA_PLATFORM", "xcb");
	// Video windows presented from a thread of their own (OBS patch 0018): on XWayland it keeps a hidden
	// window or a monitor change from stalling the output. On an X11 session it does the opposite on a
	// laptop drawing on NVIDIA with the screens on Intel (PRIME): ~200 frames lost in 10 s against 1
	// without it (measured 2026-12-03). So only under Wayland; OBS_X11_PRESENT_THREAD set by hand wins.
	if (!qEnvironmentVariableIsSet("OBS_X11_PRESENT_THREAD"))
		qputenv("OBS_X11_PRESENT_THREAD", qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") ? "0" : "1");
	// Qt's own file / colour dialogs: the GTK ones, on a scaled screen through XWayland, opened huge and
	// could not be made smaller (minimum 1644x844 on a 2x laptop screen, measured 2026-12-05).
	QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
#endif
	QApplication app(argc, argv);
	app.installEventFilter(new NoToolTips(&app));
	// libobs finds its shaders relative to the working directory: opened from Explorer, a shortcut or another
	// program, that may be another folder.
	QDir::setCurrent(QCoreApplication::applicationDirPath());
	// OBSMIX_PROFILE=<name>: settings, project, logs and plugin data of their own (obsMix-<name>), for demos and
	// screenshots without the operator's outputs, keys or project.
	const QString profile = qEnvironmentVariable("OBSMIX_PROFILE");
	QApplication::setApplicationName(profile.isEmpty() ? QStringLiteral("obsMix") : QStringLiteral("obsMix-") + profile);
	QApplication::setOrganizationName(QStringLiteral("obsMix"));
	if (profile.isEmpty())
		migrateOldSettings();
	// The self-test finds buttons by their English text.
	if (!QCoreApplication::arguments().contains(QStringLiteral("--selftest")))
		Language::install(&app);
	QApplication::setStyle(QStringLiteral("Fusion"));
	app.setStyleSheet(Theme::styleSheet());
	QApplication::setWindowIcon(SplashScreen::appIcon());

	// Developer tool: regenerate the Windows icon from the SVG logo (app/resources/obsmix.ico).
	const QStringList arguments = QApplication::arguments();
	const qsizetype iconArg = arguments.indexOf(QStringLiteral("--write-icon"));
	if (iconArg >= 0 && iconArg + 1 < arguments.size())
		return SplashScreen::writeIco(arguments[iconArg + 1]) ? 0 : 1;
	// Developer tool: draw a title to a PNG (compare with the thumbnail inside the .gtzip):
	// --render-title <title.gtzip> <out.png> [FIELD=value ...]
	const qsizetype titleArg = arguments.indexOf(QStringLiteral("--render-title"));
	if (titleArg >= 0 && titleArg + 2 < arguments.size()) {
		Title::Document doc;
		QString error;
		if (!Title::load(arguments[titleArg + 1], &doc, &error)) {
			std::fprintf(stderr, "%s\n", qPrintable(error));
			return 1;
		}
		QHash<QString, QString> values;
		for (qsizetype i = titleArg + 3; i < arguments.size(); i++) {
			const qsizetype eq = arguments[i].indexOf(QLatin1Char('='));
			if (eq > 0)
				values.insert(arguments[i].left(eq), arguments[i].mid(eq + 1));
		}
		return Title::render(doc, values).save(arguments[titleArg + 2]) ? 0 : 1;
	}

	// One obsMix at a time: a second launch hands its command line to the running one and quits
	// (the test modes run beside it).
	const bool testMode = arguments.contains(QStringLiteral("--demo")) || arguments.contains(QStringLiteral("--selftest"));
	if (!testMode && !SingleInstance::claim(arguments))
		return 0;

	SplashScreen splash;
	splash.show();
	splash.setProgress(0, QObject::tr("Starting..."));

	openLog();

#if !defined(_WIN32) && !defined(__APPLE__)
	if (auto *x11 = app.nativeInterface<QNativeInterface::QX11Application>()) {
		obs_set_nix_platform(OBS_NIX_PLATFORM_X11_EGL);
		obs_set_nix_platform_display(x11->display());
	}
#endif

	int result = 0;
	UiWatchdog::start(&app); // logs when the interface stops answering (docs/09)
	LinuxWindows::install(app); // no false "not responding" from GNOME over XWayland (LinuxWindows.hpp)
	{
		Engine engine;
		QString error;
		// The engine fills the bar to 80 %: the rest is the window and the project's inputs.
		const bool ok = engine.start(&error, [&splash](int percent, const QString &status) {
			splash.setProgress(percent * 80 / 95, status);
		});
		if (!ok) {
			splash.close();
			showMessage(nullptr, QStringLiteral("obsMix"), error);
			return 1;
		}

		{
			splash.setProgress(81, QObject::tr("Preparing the window..."));
			MainWindow window(&engine);
			const QStringList args = QApplication::arguments();
			// Later launches (the icon clicked again, a title or video opened with obsMix): this window
			// comes up, and does what they asked.
			if (!testMode)
				SingleInstance::listen(&window, [&window](const QStringList &more) {
					if (window.isMinimized())
						window.showMaximized();
					window.show();
					window.raise();
					window.activateWindow();
					for (const QString &a : more) {
						if (a == QLatin1String("--designer") || a.startsWith(QLatin1String("--designer=")))
							TitleDesigner::showWindow(&window, a.mid(11));
						else if (!a.startsWith(QLatin1String("--")) && QFileInfo(a).isFile())
							window.addFile(QFileInfo(a).absoluteFilePath());
					}
				});
			// --designer[=title.obstitle]: opens the Title Designer at start (docs/14).
			for (const QString &a : args)
				if (a == QLatin1String("--designer") || a.startsWith(QLatin1String("--designer=")))
					QTimer::singleShot(300, &window, [&window, file = a.mid(11)] { TitleDesigner::showWindow(&window, file); });
			SelfTest *selfTest = nullptr;
			if (const qsizetype at = args.indexOf(QStringLiteral("--selftest")); at > 0) {
				// Automatic checks (docs/09); the files after the flag are the test media.
				selfTest = new SelfTest(&engine, args.mid(at + 1), &app);
				QTimer::singleShot(500, selfTest, &SelfTest::start);
			}
			// Reopens as it was closed (inputs, mixer, transitions) and keeps saving it, so a
			// crash or power cut loses nothing (docs/11). Not in the self-test or the demo, which
			// must not touch the operator's project; --blank starts empty (the project is then
			// replaced by what is done in this session).
			std::unique_ptr<ProjectStore> project;
			if (!selfTest && !args.contains(QStringLiteral("--demo"))) {
				project = std::make_unique<ProjectStore>(&engine);
				project->uiState = [&window] { return window.uiState(); };
				project->applyUiState = [&window](const QJsonObject &state) { window.applyUiState(state); };
				project->locateMissing = [&window, &splash](const QString &name, const QJsonObject &p) {
					splash.hide(); // it stays on top: the dialog would be under it
					const QJsonObject found = MissingFilesDialog::check(name, p, &window);
					splash.show();
					return found;
				};
				if (!args.contains(QStringLiteral("--blank"))) {
					// The inputs are created while the splash is still up (it shows each one), before the
					// window: the window used to come up blank for seconds while they loaded.
					engine.loadProgress = [&splash](int done, int total, const QString &name) {
						splash.setProgress(82 + 16 * done / std::max(1, total),
								   QObject::tr("Loading inputs %1 of %2: %3").arg(done + 1).arg(total).arg(name));
					};
					QString notice;
					project->restore(&notice);
					engine.loadProgress = nullptr;
					if (!notice.isEmpty())
						window.showNotice(notice);
				}
				project->startAutosave();
				window.setProjectStore(project.get());
			}
			if (!selfTest) {
				// Files on the command line ("Open with" / drag onto the exe) become inputs, like a drop.
				for (int i = 1; i < args.size(); i++)
					if (!args[i].startsWith(QLatin1String("--")) && QFileInfo(args[i]).isFile())
						window.addFile(QFileInfo(args[i]).absoluteFilePath());
			}
			// The window comes up with everything in it. Making its video windows takes a few seconds the
			// first time: the splash stays on top until the window has painted (the first turns of the
			// event loop), so it is never seen blank.
			// Plugins (docs/47): their panels join the window before it shows. Not in the self-test.
			if (!selfTest)
				Plugins::loadAll(&engine, &window);
			splash.setProgress(99, QObject::tr("Opening the window..."));
			window.showMaximized();
			QTimer::singleShot(200, &splash, &QWidget::close);
			// GNOME over XWayland ignores the maximise asked before the window is on screen (it came up
			// at its normal size every time): asked again once it is mapped.
			QTimer::singleShot(300, &window, [&window] {
				if (!window.isMaximized() && !window.isFullScreen())
					window.setWindowState(window.windowState() | Qt::WindowMaximized);
			});
			if (args.contains(QStringLiteral("--demo")))
				addDemoInputs(engine);
			// The control API (docs/15): other apps drive obsMix over HTTP / TCP.
			std::unique_ptr<ApiServer> api;
			if (!selfTest)
				api = std::make_unique<ApiServer>(&engine);
			// The PTZ bridge (docs/49): this network's cameras over ZeroTier. Off until turned on in Settings.
			std::unique_ptr<PtzBridge> ptzBridge;
			if (!selfTest)
				ptzBridge = std::make_unique<PtzBridge>();
			// The screen never blanks or sleeps while obsMix is open: an operator who leaves the mouse alone for
			// 10 minutes (the system's blanking time here) must not lose the multiview on air. libobs asks the
			// system (Linux: the screensaver over D-Bus and "xdg-screensaver reset" every 30 s; Windows: the
			// display stays on).
			os_inhibit_t *awake = os_inhibit_sleep_create("obsMix: live production");
			if (awake)
				os_inhibit_sleep_set_active(awake, true);
			result = app.exec();
			Plugins::stopAll();
			if (awake) {
				os_inhibit_sleep_set_active(awake, false);
				os_inhibit_sleep_destroy(awake);
			}
			// From here on, closing must finish: if a device driver never lets go, the process
			// ends anyway and Windows frees the cameras and microphones (ShutdownWatchdog).
			if (!testMode)
				ShutdownWatchdog::arm(12);
			ptzBridge.reset();
			api.reset();
			if (project)
				project->saveNow();
		}
		// The window (and every libobs display in it) is gone before libobs shuts down.
		ObsDisplay::releaseShared();
		engine.shutdown();
	}

	ShutdownWatchdog::disarm();
	UiWatchdog::stop();
	base_set_log_handler(nullptr, nullptr);
	if (logFile)
		fclose(logFile);
	return result;
}
