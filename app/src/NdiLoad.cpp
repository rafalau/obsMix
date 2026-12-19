#include "NdiLoad.hpp"

#include <util/base.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QStandardPaths>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace NdiLoad {

#ifdef _WIN32
// Windows: NDI senders on other machines (an obsMix on Linux, for one) send their picture over UDP
// (Reliable UDP, unicast or multicast), which the Windows firewall drops for a program with no inbound
// rule - obsMix has none, unlike NDI Tools: only a little sound got through, no picture (measured
// 2026-11-24: 0 video / 7 audio frames in 8 s; with TCP only, the full 1080p). So obsMix receives over
// TCP (the connection goes out from here, no rule needed): the machine's NDI configuration is copied
// for this process only (groups, extra IPs kept) with the UDP and multicast receive turned off.
// An NDI_CONFIG_DIR already set is left alone.
void receiveOverTcp()
{
	if (qEnvironmentVariableIsSet("NDI_CONFIG_DIR"))
		return;
	QJsonObject config;
	QFile machine(QDir(qEnvironmentVariable("ProgramData")).filePath(QStringLiteral("NDI/ndi-config.v1.json")));
	if (machine.open(QIODevice::ReadOnly))
		config = QJsonDocument::fromJson(machine.readAll()).object();
	QJsonObject ndiObject = config["ndi"].toObject();
	auto receive = [&ndiObject](const char *transport, bool on) {
		QJsonObject t = ndiObject[QLatin1String(transport)].toObject();
		QJsonObject recv = t["recv"].toObject();
		recv["enable"] = on;
		t["recv"] = recv;
		ndiObject[QLatin1String(transport)] = t;
	};
	receive("tcp", true);
	receive("rudp", false);
	receive("unicast", false);
	receive("multicast", false);
	config["ndi"] = ndiObject;
	const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/ndi");
	QFile file(QDir(folder).filePath(QStringLiteral("ndi-config.v1.json")));
	if (!QDir().mkpath(folder) || !file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
		blog(LOG_WARNING, "[obsMix NDI] could not write %s: receiving with the machine's settings",
		     QDir::toNativeSeparators(file.fileName()).toUtf8().constData());
		return;
	}
	file.write(QJsonDocument(config).toJson());
	file.close();
	qputenv("NDI_CONFIG_DIR", QDir::toNativeSeparators(folder).toUtf8());
	blog(LOG_INFO, "[obsMix NDI] receiving over TCP (UDP is blocked by the firewall without a rule): %s",
	     QDir::toNativeSeparators(file.fileName()).toUtf8().constData());
}
#endif

const NDIlib_v6 *load(QString *error)
{
#ifdef _WIN32
	receiveOverTcp(); // before the runtime reads its configuration
#endif
	typedef const NDIlib_v6 *(*LoadFn)(void);
	LoadFn load = nullptr;
	const QString folder = qEnvironmentVariable(NDILIB_REDIST_FOLDER);
#ifdef _WIN32
	HMODULE lib = nullptr;
	if (!folder.isEmpty())
		lib = LoadLibraryW(reinterpret_cast<LPCWSTR>(
			QDir(folder).filePath(QStringLiteral(NDILIB_LIBRARY_NAME)).utf16()));
	if (!lib)
		lib = LoadLibraryA(NDILIB_LIBRARY_NAME);
	if (lib)
		load = reinterpret_cast<LoadFn>(GetProcAddress(lib, "NDIlib_v6_load"));
	if (lib && !load)
		load = reinterpret_cast<LoadFn>(GetProcAddress(lib, "NDIlib_v5_load"));
#else
	void *lib = nullptr;
	if (!folder.isEmpty())
		lib = dlopen(QDir(folder).filePath(QStringLiteral(NDILIB_LIBRARY_NAME)).toUtf8().constData(), RTLD_LOCAL | RTLD_NOW);
	if (!lib)
		lib = dlopen(NDILIB_LIBRARY_NAME, RTLD_LOCAL | RTLD_NOW);
	if (lib)
		load = reinterpret_cast<LoadFn>(dlsym(lib, "NDIlib_v6_load"));
	if (lib && !load)
		load = reinterpret_cast<LoadFn>(dlsym(lib, "NDIlib_v5_load"));
#endif
	if (!lib) {
#ifdef _WIN32
		*error = QObject::tr("NDI is not installed. Install NDI Tools or the NDI Runtime (%1) and open obsMix again.")
				 .arg(QStringLiteral(NDILIB_REDIST_URL));
#else
		*error = QObject::tr("NDI is not installed. Run ~/obsmix/scripts/install-ndi.sh (it downloads NDI and asks you to "
				     "accept its licence) and open obsMix again.");
#endif
		return nullptr;
	}
	const NDIlib_v6 *api = load ? load() : nullptr;
	if (!api || !api->initialize || !api->initialize()) {
		*error = QObject::tr("NDI did not start (a processor it does not support, or an old version). %1").arg(QStringLiteral(NDILIB_REDIST_URL));
		return nullptr;
	}
	blog(LOG_INFO, "[obsMix NDI] runtime %s", api->version ? api->version() : "?");
	return api;
}

} // namespace NdiLoad
