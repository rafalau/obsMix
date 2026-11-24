#include "DefaultAudioDevice.hpp"

#ifdef _WIN32

#include <windows.h>
#include <mmdeviceapi.h>

namespace {

class Client : public IMMNotificationClient {
public:
	explicit Client(std::function<void()> cb) : changed(std::move(cb)) {}

	ULONG STDMETHODCALLTYPE AddRef() override { return ULONG(InterlockedIncrement(&refs)); }
	ULONG STDMETHODCALLTYPE Release() override
	{
		const LONG left = InterlockedDecrement(&refs);
		if (left == 0)
			delete this;
		return ULONG(left);
	}
	HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void **ptr) override
	{
		if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
			*ptr = static_cast<IMMNotificationClient *>(this);
			AddRef();
			return S_OK;
		}
		*ptr = nullptr;
		return E_NOINTERFACE;
	}
	HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override { return S_OK; }
	HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role, LPCWSTR) override
	{
		// The libobs monitor opens the eConsole default ("Default Device" in Windows Sound).
		if (flow == eRender && role == eConsole && changed)
			changed();
		return S_OK;
	}

private:
	LONG refs = 1;
	std::function<void()> changed;
};

} // namespace

struct DefaultAudioDevice::Impl {
	IMMDeviceEnumerator *enumerator = nullptr;
	Client *client = nullptr;
};

DefaultAudioDevice::DefaultAudioDevice(std::function<void()> changed) : impl(std::make_unique<Impl>())
{
	if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, __uuidof(IMMDeviceEnumerator),
				    reinterpret_cast<void **>(&impl->enumerator))))
		return;
	impl->client = new Client(std::move(changed));
	if (FAILED(impl->enumerator->RegisterEndpointNotificationCallback(impl->client))) {
		impl->client->Release();
		impl->client = nullptr;
	}
}

DefaultAudioDevice::~DefaultAudioDevice()
{
	if (impl->enumerator && impl->client)
		impl->enumerator->UnregisterEndpointNotificationCallback(impl->client); // waits for a call in progress
	if (impl->client)
		impl->client->Release();
	if (impl->enumerator)
		impl->enumerator->Release();
}

DefaultAudioDevice::ThreadScope::ThreadScope() : com(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED))) {}

DefaultAudioDevice::ThreadScope::~ThreadScope()
{
	if (com)
		CoUninitialize();
}

#else

struct DefaultAudioDevice::Impl {};

DefaultAudioDevice::ThreadScope::ThreadScope() {}

DefaultAudioDevice::ThreadScope::~ThreadScope() {}

DefaultAudioDevice::DefaultAudioDevice(std::function<void()>) : impl(std::make_unique<Impl>()) {}

DefaultAudioDevice::~DefaultAudioDevice() = default;

#endif
