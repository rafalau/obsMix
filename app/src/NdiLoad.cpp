#include "NdiLoad.hpp"

#include <util/base.h>

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QStandardPaths>

#ifdef _WIN32
#include <QCoreApplication>
#include <windows.h>
#include <netfw.h>
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "oleaut32.lib")
#else
#include <dlfcn.h>
#endif

namespace NdiLoad {

#ifdef _WIN32
// Windows: NDI senders on other machines (an obsMix on Linux, for one) send their picture over UDP
// (Reliable UDP, unicast or multicast), which the Windows firewall drops for a program with no inbound
// rule: only a little sound got through, no picture (measured 2026-11-24: 0 video / 7 audio frames in
// 8 s; with TCP only, the full 1080p). The installer adds a rule for obsmix.exe (as NDI Tools do for
// theirs): then obsMix receives with the machine's NDI settings, like NDI Studio Monitor (Reliable UDP,
// NDI's best transport for several full-bandwidth cameras). Without a rule (a copy run from elsewhere)
// it receives over TCP (the connection goes out from here, no rule needed): the machine's NDI
// configuration is copied for this process only (groups, extra IPs kept) with the UDP and multicast
// receive turned off. An NDI_CONFIG_DIR already set is left alone.

// Whether one firewall rule lets this very program in: enabled, inbound, allow, for this exe.
bool allowsSelf(INetFwRule *rule, const QString &self)
{
	BSTR app = nullptr;
	NET_FW_RULE_DIRECTION direction = NET_FW_RULE_DIR_OUT;
	NET_FW_ACTION action = NET_FW_ACTION_BLOCK;
	VARIANT_BOOL enabled = VARIANT_FALSE;
	bool allowed = false;
	if (SUCCEEDED(rule->get_ApplicationName(&app)) && app && SUCCEEDED(rule->get_Direction(&direction)) &&
	    SUCCEEDED(rule->get_Action(&action)) && SUCCEEDED(rule->get_Enabled(&enabled)))
		allowed = direction == NET_FW_RULE_DIR_IN && action == NET_FW_ACTION_ALLOW && enabled == VARIANT_TRUE &&
			  QString::fromWCharArray(app).compare(self, Qt::CaseInsensitive) == 0;
	if (app)
		SysFreeString(app);
	return allowed;
}

// The installer's rule ("obsMix" / "obsMix Controller", scripts/windows-installer.iss) is looked up by name
// (immediate); otherwise (a rule Windows made when asked, a copy run from elsewhere) every rule is read
// (~700 on a typical PC, tens of ms; this runs on the NDI discovery thread at start).
bool firewallAllowsThisProgram()
{
	const QString self = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
	if (self.isEmpty())
		return false;
	const wchar_t *name = self.endsWith(QStringLiteral("obsmix-controller.exe"), Qt::CaseInsensitive) ? L"obsMix Controller"
													      : L"obsMix";
	const HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
	bool allowed = false;
	INetFwPolicy2 *policy = nullptr;
	INetFwRules *rules = nullptr;
	if (SUCCEEDED(CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwPolicy2),
				       reinterpret_cast<void **>(&policy))) &&
	    SUCCEEDED(policy->get_Rules(&rules))) {
		INetFwRule *rule = nullptr;
		BSTR ruleName = SysAllocString(name);
		if (SUCCEEDED(rules->Item(ruleName, &rule)) && rule) {
			allowed = allowsSelf(rule, self);
			rule->Release();
		}
		SysFreeString(ruleName);
		IUnknown *unknown = nullptr;
		IEnumVARIANT *list = nullptr;
		if (!allowed && SUCCEEDED(rules->get__NewEnum(&unknown)) &&
		    SUCCEEDED(unknown->QueryInterface(__uuidof(IEnumVARIANT), reinterpret_cast<void **>(&list)))) {
			VARIANT item;
			VariantInit(&item);
			while (!allowed && list->Next(1, &item, nullptr) == S_OK) {
				INetFwRule *each = nullptr;
				if (item.vt == VT_DISPATCH && item.pdispVal &&
				    SUCCEEDED(item.pdispVal->QueryInterface(__uuidof(INetFwRule), reinterpret_cast<void **>(&each)))) {
					allowed = allowsSelf(each, self);
					each->Release();
				}
				VariantClear(&item);
			}
		}
		if (list)
			list->Release();
		if (unknown)
			unknown->Release();
	}
	if (rules)
		rules->Release();
	if (policy)
		policy->Release();
	if (SUCCEEDED(init))
		CoUninitialize();
	return allowed;
}

void receiveOverTcp()
{
	if (qEnvironmentVariableIsSet("NDI_CONFIG_DIR"))
		return;
	const uint64_t t0 = GetTickCount64();
	if (firewallAllowsThisProgram()) {
		blog(LOG_INFO, "[obsMix NDI] receiving with the machine's NDI settings (the firewall lets obsMix in; checked in %d ms)",
		     int(GetTickCount64() - t0));
		return;
	}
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
	blog(LOG_INFO, "[obsMix NDI] receiving over TCP (no firewall rule for obsMix: UDP would be dropped): %s",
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
