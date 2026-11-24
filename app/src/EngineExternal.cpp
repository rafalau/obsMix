// External (bottom bar): the Output sent out of the computer, to a virtual camera
// (OBS's DirectShow virtual camera, for Zoom / Teams / a browser) and / or a Blackmagic DeckLink card
// (SDI / HDMI out). docs/29.
#include "Engine.hpp"

#include <obs-module.h>

#include <QDir>
#include <QFile>
#include <QSettings>

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {
constexpr const char *VirtualCamId = "virtualcam_output";
constexpr const char *DeckLinkId = "decklink_output";
} // namespace

bool Engine::virtualCamAvailable()
{
	// OBS registers its virtual camera output only when the camera is installed in Windows.
	return obs_output_get_display_name(VirtualCamId) != nullptr;
}

bool Engine::deckLinkAvailable()
{
	return obs_output_get_display_name(DeckLinkId) != nullptr;
}

bool Engine::installVirtualCam(QString *error)
{
#ifdef _WIN32
	// The camera's two DLLs (64 and 32 bits) are registered once, as administrator (Windows asks).
	obs_module_t *module = obs_get_module("win-dshow");
	const char *data = module ? obs_get_module_data_path(module) : nullptr;
	if (!data) {
		*error = tr("The virtual camera files are missing (win-dshow).");
		return false;
	}
	const QString dir = QDir::toNativeSeparators(QDir(QString::fromUtf8(data)).absolutePath());
	const QString dll64 = dir + QStringLiteral("\\obs-virtualcam-module64.dll");
	const QString dll32 = dir + QStringLiteral("\\obs-virtualcam-module32.dll");
	if (!QFile::exists(dll64)) {
		*error = tr("The virtual camera files are missing:\n%1").arg(dll64);
		return false;
	}
	wchar_t windir[MAX_PATH] = {};
	GetWindowsDirectoryW(windir, MAX_PATH);
	const QString win = QString::fromWCharArray(windir);
	QString commands = QStringLiteral("/c \"\"%1\\System32\\regsvr32.exe\" /s \"%2\"").arg(win, dll64);
	if (QFile::exists(dll32))
		commands += QStringLiteral(" & \"%1\\SysWOW64\\regsvr32.exe\" /s \"%2\"").arg(win, dll32);
	commands += QLatin1Char('"');
	const std::wstring params = commands.toStdWString();
	const std::wstring cmd = (win + QStringLiteral("\\System32\\cmd.exe")).toStdWString();
	SHELLEXECUTEINFOW info = {};
	info.cbSize = sizeof(info);
	info.fMask = SEE_MASK_NOCLOSEPROCESS;
	info.lpVerb = L"runas";
	info.lpFile = cmd.c_str();
	info.lpParameters = params.c_str();
	info.nShow = SW_HIDE;
	if (!ShellExecuteExW(&info)) {
		*error = tr("The virtual camera was not installed (permission refused).");
		return false;
	}
	if (info.hProcess) {
		WaitForSingleObject(info.hProcess, 30000); // regsvr32: a moment; the dialog waits with it
		CloseHandle(info.hProcess);
	}
	return true;
#else
	*error = tr("On this system the virtual camera is installed with the system's own tools (v4l2loopback).");
	return false;
#endif
}

ExternalSettings Engine::externalSettings() const
{
	return externalConfig;
}

void Engine::setExternalSettings(const ExternalSettings &settings)
{
	externalConfig = settings;
	QSettings s;
	s.beginGroup("external");
	s.setValue("virtualCam", settings.virtualCam);
	s.setValue("deckLinkDevice", settings.deckLinkDevice);
	s.setValue("deckLinkMode", settings.deckLinkMode);
	s.setValue("deckLinkKeyer", settings.deckLinkKeyer);
}

void Engine::loadExternalSettings()
{
	QSettings s;
	s.beginGroup("external");
	externalConfig.virtualCam = s.value("virtualCam", true).toBool();
	externalConfig.deckLinkDevice = s.value("deckLinkDevice").toString();
	externalConfig.deckLinkMode = s.value("deckLinkMode", -1).toLongLong();
	externalConfig.deckLinkKeyer = s.value("deckLinkKeyer", 0).toInt();
}

std::vector<std::pair<QString, QString>> Engine::deckLinkDevices()
{
	std::vector<std::pair<QString, QString>> out;
	obs_properties_t *props = obs_get_output_properties(DeckLinkId);
	if (obs_property_t *list = props ? obs_properties_get(props, "device_hash") : nullptr)
		for (size_t i = 0; i < obs_property_list_item_count(list); i++)
			out.emplace_back(QString::fromUtf8(obs_property_list_item_string(list, i)),
					 QString::fromUtf8(obs_property_list_item_name(list, i)));
	obs_properties_destroy(props);
	return out;
}

std::vector<std::pair<qint64, QString>> Engine::deckLinkModes(const QString &device)
{
	std::vector<std::pair<qint64, QString>> out;
	obs_properties_t *props = obs_get_output_properties(DeckLinkId);
	obs_property_t *devices = props ? obs_properties_get(props, "device_hash") : nullptr;
	if (devices) {
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "device_hash", device.toUtf8().constData());
		obs_property_modified(devices, settings); // fills the modes of that device
		if (obs_property_t *modes = obs_properties_get(props, "mode_id"))
			for (size_t i = 0; i < obs_property_list_item_count(modes); i++)
				out.emplace_back(obs_property_list_item_int(modes, i), QString::fromUtf8(obs_property_list_item_name(modes, i)));
	}
	obs_properties_destroy(props);
	return out;
}

bool Engine::externalActive() const
{
	return (virtualCamOutput && obs_output_active(virtualCamOutput)) || (deckLinkOutput && obs_output_active(deckLinkOutput));
}

bool Engine::startExternal(QString *error)
{
	if (externalActive())
		return true;
	const ExternalSettings &x = externalConfig;
	QStringList problems;
	bool started = false;
	if (x.virtualCam) {
		if (!virtualCamAvailable()) {
			problems << tr("Virtual camera: not installed (External settings > Install Virtual Camera, then restart obsMix).");
		} else {
			virtualCamOutput = obs_output_create(VirtualCamId, "obsMix Virtual Camera", nullptr, nullptr);
			if (virtualCamOutput) {
				obs_output_set_media(virtualCamOutput, obs_get_video(), obs_get_audio());
				if (obs_output_start(virtualCamOutput)) {
					started = true;
				} else {
					const char *e = obs_output_get_last_error(virtualCamOutput);
					problems << tr("Virtual camera: %1").arg(e ? QString::fromUtf8(e) : tr("did not start"));
					virtualCamOutput = nullptr;
				}
			}
		}
	}
	if (!x.deckLinkDevice.isEmpty()) {
		if (!deckLinkAvailable()) {
			problems << tr("Blackmagic: no DeckLink driver (Desktop Video) on this computer.");
		} else {
			OBSDataAutoRelease settings = obs_data_create();
			obs_data_set_string(settings, "device_hash", x.deckLinkDevice.toUtf8().constData());
			obs_data_set_int(settings, "mode_id", x.deckLinkMode);
			obs_data_set_int(settings, "keyer", x.deckLinkKeyer);
			deckLinkOutput = obs_output_create(DeckLinkId, "obsMix DeckLink", settings, nullptr);
			if (deckLinkOutput) {
				obs_output_set_media(deckLinkOutput, obs_get_video(), obs_get_audio());
				if (obs_output_start(deckLinkOutput)) {
					started = true;
				} else {
					// The usual reason: the card's mode is not the obsMix format (size / frame rate).
					problems << tr("Blackmagic: did not start (the mode must have the same frame rate as obsMix: %1).")
							    .arg(formatLabel());
					deckLinkOutput = nullptr;
				}
			}
		}
	}
	if (!x.virtualCam && x.deckLinkDevice.isEmpty())
		problems << tr("Nothing to send to: choose the virtual camera or a Blackmagic card in the External settings.");
	if (!problems.isEmpty()) {
		*error = problems.join(QLatin1Char('\n'));
		blog(LOG_WARNING, "[obsMix] External: %s", error->toUtf8().constData());
	}
	if (started)
		blog(LOG_INFO, "[obsMix] External started (virtual camera %d, DeckLink %d)", virtualCamOutput != nullptr,
		     deckLinkOutput != nullptr);
	emit stateChanged();
	return started;
}

void Engine::stopExternal()
{
	for (OBSOutputAutoRelease *o : {&virtualCamOutput, &deckLinkOutput}) {
		if (*o && obs_output_active(*o))
			obs_output_stop(*o);
		*o = nullptr;
	}
	emit stateChanged();
}
