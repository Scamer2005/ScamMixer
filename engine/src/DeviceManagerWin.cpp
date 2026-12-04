#include "scammixer/DeviceManager.h"

#include <windows.h>
#include <initguid.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <functiondiscoverykeys_devpkey.h>
#include <propidl.h>

#include <algorithm>
#include <cwctype>

namespace scammixer {

namespace {

std::wstring ToLower(std::wstring s) {
    std::transform(s.begin(), s.end(), s.begin(), [](wchar_t c) {
        return static_cast<wchar_t>(std::towlower(c));
    });
    return s;
}

bool ContainsInsensitive(const std::wstring& haystack, const std::wstring& needle) {
    return ToLower(haystack).find(ToLower(needle)) != std::wstring::npos;
}

std::wstring ReadFriendlyName(IMMDevice* device) {
    if (!device) return L"";
    IPropertyStore* props = nullptr;
    if (FAILED(device->OpenPropertyStore(STGM_READ, &props)) || !props) {
        return L"Unknown Device";
    }
    PROPVARIANT varName;
    PropVariantInit(&varName);
    std::wstring result = L"Unknown Device";
    if (SUCCEEDED(props->GetValue(PKEY_Device_FriendlyName, &varName))) {
        if (varName.vt == VT_LPWSTR && varName.pwszVal != nullptr) {
            result = varName.pwszVal;
        }
        PropVariantClear(&varName);
    }
    props->Release();
    return result;
}

void QueryMixFormat(IMMDevice* device, uint32_t& outRate, uint32_t& outChannels) {
    outRate = 48000;
    outChannels = 2;
    if (!device) return;
    IAudioClient* client = nullptr;
    if (SUCCEEDED(device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void**>(&client))) && client) {
        WAVEFORMATEX* pwfx = nullptr;
        if (SUCCEEDED(client->GetMixFormat(&pwfx)) && pwfx) {
            outRate = pwfx->nSamplesPerSec;
            outChannels = pwfx->nChannels;
            CoTaskMemFree(pwfx);
        }
        client->Release();
    }
}

void EnumerateAsioDrivers(std::vector<DiscoveredDevice>& out) {
    HKEY hAsio = nullptr;
    if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\ASIO", 0, KEY_READ, &hAsio) != ERROR_SUCCESS) {
        return;
    }

    wchar_t subKeyName[256]{};
    DWORD index = 0;
    while (true) {
        DWORD nameLen = 256;
        if (RegEnumKeyExW(hAsio, index++, subKeyName, &nameLen, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) {
            break;
        }
        HKEY hDriver = nullptr;
        if (RegOpenKeyExW(hAsio, subKeyName, 0, KEY_READ, &hDriver) == ERROR_SUCCESS) {
            wchar_t clsidBuf[128]{};
            DWORD clsidSize = sizeof(clsidBuf);
            DWORD type = 0;
            if (RegQueryValueExW(hDriver, L"CLSID", nullptr, &type, reinterpret_cast<LPBYTE>(clsidBuf), &clsidSize) == ERROR_SUCCESS) {
                wchar_t descBuf[128]{};
                DWORD descSize = sizeof(descBuf);
                std::wstring friendly = subKeyName;
                if (RegQueryValueExW(hDriver, L"Description", nullptr, &type, reinterpret_cast<LPBYTE>(descBuf), &descSize) == ERROR_SUCCESS && descBuf[0] != L'\0') {
                    friendly = descBuf;
                }

                // Expose ASIO driver for both Hardware Input and Hardware Output selection
                DiscoveredDevice devCap{};
                devCap.id = std::wstring(L"ASIO::") + clsidBuf;
                devCap.name = std::wstring(L"[ASIO] ") + friendly;
                devCap.direction = EndpointDirection::Capture;
                devCap.preferredMode = AudioBackendMode::Asio;
                devCap.defaultSampleRate = 48000;
                devCap.channels = 2;
                out.push_back(devCap);

                DiscoveredDevice devRen = devCap;
                devRen.direction = EndpointDirection::Render;
                out.push_back(devRen);
            }
            RegCloseKey(hDriver);
        }
    }
    RegCloseKey(hAsio);
}

} // namespace

class DeviceManager::NotificationClient final : public IMMNotificationClient {
public:
    explicit NotificationClient(DeviceManager* owner) : owner_(owner) {}

    ULONG STDMETHODCALLTYPE AddRef() override {
        return InterlockedIncrement(&refCount_);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const ULONG count = InterlockedDecrement(&refCount_);
        if (count == 0) {
            delete this;
        }
        return count;
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppvInterface) override {
        if (!ppvInterface) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMMNotificationClient)) {
            *ppvInterface = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }
        *ppvInterface = nullptr;
        return E_NOINTERFACE;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR, DWORD) override {
        owner_->NotifyDeviceEvent();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR) override {
        owner_->NotifyDeviceEvent();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR) override {
        owner_->NotifyDeviceEvent();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow, ERole, LPCWSTR) override {
        owner_->NotifyDeviceEvent();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR, const PROPERTYKEY) override {
        return S_OK;
    }

private:
    DeviceManager* owner_;
    LONG refCount_{1};
};

DeviceManager::DeviceManager() = default;

DeviceManager::~DeviceManager() {
    Shutdown();
}

bool DeviceManager::Initialize() {
    const HRESULT hrCom = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    comInitialized_ = (hrCom == S_OK || hrCom == S_FALSE);

    IMMDeviceEnumerator* enumerator = nullptr;
    const HRESULT hr = CoCreateInstance(
        __uuidof(MMDeviceEnumerator),
        nullptr,
        CLSCTX_ALL,
        __uuidof(IMMDeviceEnumerator),
        reinterpret_cast<void**>(&enumerator));

    if (FAILED(hr) || !enumerator) {
        return false;
    }

    enumerator_ = enumerator;
    notifClient_ = new NotificationClient(this);
    enumerator->RegisterEndpointNotificationCallback(notifClient_);

    Refresh();
    return true;
}

void DeviceManager::Shutdown() {
    auto* enumerator = static_cast<IMMDeviceEnumerator*>(enumerator_);
    if (enumerator) {
        if (notifClient_) {
            enumerator->UnregisterEndpointNotificationCallback(notifClient_);
            notifClient_->Release();
            notifClient_ = nullptr;
        }
        enumerator->Release();
        enumerator_ = nullptr;
    }
    if (comInitialized_) {
        CoUninitialize();
        comInitialized_ = false;
    }
}

void DeviceManager::SetOnDeviceChangeCallback(DeviceEventCallback cb) {
    std::lock_guard<std::mutex> lock(mutex_);
    onChange_ = std::move(cb);
}

void DeviceManager::NotifyDeviceEvent() noexcept {
    changeCounter_.fetch_add(1, std::memory_order_release);
    DeviceEventCallback cb;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        cb = onChange_;
    }
    if (cb) {
        cb();
    }
}

void DeviceManager::Refresh() {
    auto* enumerator = static_cast<IMMDeviceEnumerator*>(enumerator_);
    if (!enumerator) {
        return;
    }

    std::vector<DiscoveredDevice> found;

    auto enumerateFlow = [&](EDataFlow flow, EndpointDirection dir) {
        std::wstring defaultId;
        IMMDevice* defDev = nullptr;
        if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(flow, eConsole, &defDev)) && defDev) {
            LPWSTR pwszId = nullptr;
            if (SUCCEEDED(defDev->GetId(&pwszId)) && pwszId) {
                defaultId = pwszId;
                CoTaskMemFree(pwszId);
            }
            defDev->Release();
        }

        IMMDeviceCollection* collection = nullptr;
        if (FAILED(enumerator->EnumAudioEndpoints(flow, DEVICE_STATE_ACTIVE, &collection)) || !collection) {
            return;
        }

        UINT count = 0;
        collection->GetCount(&count);
        for (UINT i = 0; i < count; ++i) {
            IMMDevice* dev = nullptr;
            if (SUCCEEDED(collection->Item(i, &dev)) && dev) {
                LPWSTR pwszId = nullptr;
                std::wstring devId;
                if (SUCCEEDED(dev->GetId(&pwszId)) && pwszId) {
                    devId = pwszId;
                    CoTaskMemFree(pwszId);
                }

                DiscoveredDevice info{};
                info.id = devId;
                info.name = ReadFriendlyName(dev);
                info.direction = dir;
                info.preferredMode = AudioBackendMode::WasapiShared;
                info.isDefault = (!defaultId.empty() && devId == defaultId);
                QueryMixFormat(dev, info.defaultSampleRate, info.channels);

                if (dir == EndpointDirection::Render) {
                    if (ContainsInsensitive(info.name, L"ScamMixer Out Sink") ||
                        ContainsInsensitive(info.name, L"Virtual Audio Driver")) {
                        info.isVirtualOutRenderSink = true;
                    } else if (ContainsInsensitive(info.name, L"ScamMixer")) {
                        info.isVirtualScamMixer = true;
                    }
                } else {
                    if (ContainsInsensitive(info.name, L"ScamMixer") ||
                        ContainsInsensitive(info.name, L"Virtual Mic Driver")) {
                        info.isVirtualScamMixer = true;
                    }
                }

                found.push_back(std::move(info));
                dev->Release();
            }
        }
        collection->Release();
    };

    enumerateFlow(eCapture, EndpointDirection::Capture);
    enumerateFlow(eRender, EndpointDirection::Render);
    EnumerateAsioDrivers(found);

    bool changed = false;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (found.size() != devices_.size()) {
            changed = true;
        } else {
            for (size_t idx = 0; idx < found.size(); ++idx) {
                if (found[idx].id != devices_[idx].id ||
                    found[idx].name != devices_[idx].name ||
                    found[idx].direction != devices_[idx].direction ||
                    found[idx].isDefault != devices_[idx].isDefault) {
                    changed = true;
                    break;
                }
            }
        }
        devices_ = std::move(found);
    }
    if (changed) {
        changeCounter_.fetch_add(1, std::memory_order_release);
    }
}

std::vector<DiscoveredDevice> DeviceManager::GetDevicesSnapshot() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return devices_;
}

std::wstring DeviceManager::FindVirtualInputDeviceId() const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& d : devices_) {
        if (d.direction == EndpointDirection::Render && d.isVirtualScamMixer) {
            return d.id;
        }
    }
    // Fallback if user renamed or installed VirtualDrivers default naming
    for (const auto& d : devices_) {
        if (d.direction == EndpointDirection::Render && ContainsInsensitive(d.name, L"ScamMixer Input")) {
            return d.id;
        }
    }
    return L"";
}

std::wstring DeviceManager::FindVirtualOutputRenderSinkId() const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& d : devices_) {
        if (d.direction == EndpointDirection::Render && ContainsInsensitive(d.name, L"ScamMixer Out Sink")) {
            return d.id;
        }
    }
    for (const auto& d : devices_) {
        if (d.direction == EndpointDirection::Render && d.isVirtualOutRenderSink) {
            return d.id;
        }
    }
    return L"";
}

std::wstring DeviceManager::FindVirtualOutputCaptureDeviceId() const {
    std::lock_guard<std::mutex> lock(mutex_);
    for (const auto& d : devices_) {
        if (d.direction == EndpointDirection::Capture && d.isVirtualScamMixer) {
            return d.id;
        }
    }
    return L"";
}

} // namespace scammixer
