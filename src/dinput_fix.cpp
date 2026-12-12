#include "dinput_fix.h"
#include "config.h"
#include "logger.h"
#include "runtime.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace CondemnedFix::DInputFix {

namespace {

struct GuidKey {
    std::array<uint8_t, 16> bytes{};

    bool operator==(const GuidKey& other) const noexcept {
        return bytes == other.bytes;
    }
};

struct GuidKeyHash {
    size_t operator()(const GuidKey& k) const noexcept {
        size_t h = 2166136261u;
        for (uint8_t b : k.bytes) {
            h ^= b;
            h *= 16777619u;
        }
        return h;
    }
};

GuidKey ToGuidKey(REFGUID g) {
    GuidKey key;
    std::memcpy(key.bytes.data(), &g, 16);
    return key;
}

const char* DeviceTypeToString(DWORD devType) {
    switch (GET_DIDEVICE_TYPE(devType)) {
        case DI8DEVTYPE_DEVICE: return "DEVICE";
        case DI8DEVTYPE_MOUSE: return "MOUSE";
        case DI8DEVTYPE_KEYBOARD: return "KEYBOARD";
        case DI8DEVTYPE_JOYSTICK: return "JOYSTICK";
        case DI8DEVTYPE_GAMEPAD: return "GAMEPAD";
        case DI8DEVTYPE_DRIVING: return "DRIVING";
        case DI8DEVTYPE_FLIGHT: return "FLIGHT";
        case DI8DEVTYPE_1STPERSON: return "1STPERSON";
        case DI8DEVTYPE_DEVICECTRL: return "DEVICECTRL";
        case DI8DEVTYPE_SCREENPOINTER: return "SCREENPOINTER";
        case DI8DEVTYPE_REMOTE: return "REMOTE";
        case DI8DEVTYPE_SUPPLEMENTAL: return "SUPPLEMENTAL";
        default: return "UNKNOWN";
    }
}

bool ShouldAllowEnumeratedDevice(DWORD devType) {
    const BYTE baseType = GET_DIDEVICE_TYPE(devType);
    if (baseType == DI8DEVTYPE_KEYBOARD || baseType == DI8DEVTYPE_MOUSE) {
        return true;
    }
    if (Config::Get().allowDirectInputGamepads) {
        if (baseType == DI8DEVTYPE_GAMEPAD || baseType == DI8DEVTYPE_JOYSTICK) {
            return true;
        }
    }
    return false;
}

std::mutex g_allowedMutex;
std::unordered_set<GuidKey, GuidKeyHash> g_allowedGuids;

// Mouse device hooks (MouseBufferFix + optional RawMouseInput)
using PFN_DevSetProperty = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, REFGUID, LPCDIPROPHEADER);
using PFN_DevGetDeviceState = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, DWORD, LPVOID);
using PFN_DevGetDeviceData = HRESULT(STDMETHODCALLTYPE*)(IDirectInputDevice8A*, DWORD, LPDIDEVICEOBJECTDATA, LPDWORD, DWORD);

constexpr size_t kIdxDevSetProperty = 6;
constexpr size_t kIdxDevGetDeviceState = 9;
constexpr size_t kIdxDevGetDeviceData = 10;

std::mutex g_devHookMutex;
std::atomic<void*> g_mouseDevice{nullptr};
PFN_DevSetProperty Real_DevSetProperty = nullptr;
PFN_DevGetDeviceState Real_DevGetDeviceState = nullptr;
PFN_DevGetDeviceData Real_DevGetDeviceData = nullptr;

std::atomic<LONG> g_rawDx{0};
std::atomic<LONG> g_rawDy{0};
std::atomic<DWORD> g_rawSeq{1};
std::once_flag g_rawThreadOnce;
std::mutex g_rawThreadMutex;
std::thread g_rawThread;
std::atomic<DWORD> g_rawThreadId{0};
std::atomic<bool> g_rawStop{false};

LRESULT CALLBACK RawMouseWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_INPUT) {
        UINT size = 0;
        if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, nullptr, &size, sizeof(RAWINPUTHEADER)) == 0 &&
            size > 0 && size <= 128) {
            alignas(RAWINPUT) uint8_t buf[128]{};
            if (GetRawInputData(reinterpret_cast<HRAWINPUT>(lParam), RID_INPUT, buf, &size, sizeof(RAWINPUTHEADER)) == size) {
                const auto* raw = reinterpret_cast<const RAWINPUT*>(buf);
                if (raw->header.dwType == RIM_TYPEMOUSE && (raw->data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE) == 0) {
                    DWORD fgPid = 0;
                    if (HWND fg = GetForegroundWindow()) {
                        GetWindowThreadProcessId(fg, &fgPid);
                    }
                    if (fgPid == GetCurrentProcessId()) {
                        if (raw->data.mouse.lLastX != 0) {
                            g_rawDx.fetch_add(raw->data.mouse.lLastX, std::memory_order_relaxed);
                        }
                        if (raw->data.mouse.lLastY != 0) {
                            g_rawDy.fetch_add(raw->data.mouse.lLastY, std::memory_order_relaxed);
                        }
                    }
                }
            }
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

void StartRawMouseThread() {
    std::call_once(g_rawThreadOnce, []() {
        std::lock_guard<std::mutex> lock(g_rawThreadMutex);
        g_rawThread = std::thread([]() {
            g_rawThreadId.store(GetCurrentThreadId(), std::memory_order_release);

            WNDCLASSEXW wc{};
            wc.cbSize = sizeof(wc);
            wc.lpfnWndProc = RawMouseWndProc;
            wc.hInstance = GetSelfModule();
            wc.lpszClassName = L"CondemnedFixRawMouseMsg";
            RegisterClassExW(&wc);

            HWND msgHwnd = CreateWindowExW(
                0, wc.lpszClassName, L"", 0, 0, 0, 0, 0,
                HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
            if (!msgHwnd) {
                Logger::Warn("RawMouseInput: failed to create message-only window (%lu).", GetLastError());
                UnregisterClassW(wc.lpszClassName, wc.hInstance);
                return;
            }

            RAWINPUTDEVICE rid{};
            rid.usUsagePage = 0x01; // Generic Desktop
            rid.usUsage = 0x02;     // Mouse
            rid.dwFlags = RIDEV_INPUTSINK;
            rid.hwndTarget = msgHwnd;

            if (!RegisterRawInputDevices(&rid, 1, sizeof(rid))) {
                Logger::Warn("RawMouseInput: RegisterRawInputDevices failed (%lu).", GetLastError());
                DestroyWindow(msgHwnd);
                UnregisterClassW(wc.lpszClassName, wc.hInstance);
                return;
            }

            Logger::Info("RawMouseInput: WM_INPUT listener active.");
            MSG msg{};
            while (!g_rawStop.load(std::memory_order_acquire) && GetMessageW(&msg, nullptr, 0, 0) > 0) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }

            rid.dwFlags = RIDEV_REMOVE;
            rid.hwndTarget = nullptr;
            RegisterRawInputDevices(&rid, 1, sizeof(rid));
            DestroyWindow(msgHwnd);
            UnregisterClassW(wc.lpszClassName, wc.hInstance);
        });
    });
}

bool PatchDeviceVtableSlot(void** vtable, size_t index, void* detour, void** originalOut) {
    if (!vtable || !detour) {
        return false;
    }
    if (vtable[index] == detour) {
        return true;
    }
    DWORD oldProtect = 0;
    if (!VirtualProtect(&vtable[index], sizeof(void*), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        return false;
    }
    if (originalOut && !*originalOut) {
        *originalOut = vtable[index];
    }
    vtable[index] = detour;
    DWORD dummy = 0;
    VirtualProtect(&vtable[index], sizeof(void*), oldProtect, &dummy);
    return true;
}

HRESULT STDMETHODCALLTYPE Hooked_DevSetProperty(IDirectInputDevice8A* device, REFGUID rguidProp, LPCDIPROPHEADER pdiph) {
    if (device && device == g_mouseDevice.load(std::memory_order_relaxed) && Config::Get().mouseBufferFix) {
        const uintptr_t propId = reinterpret_cast<uintptr_t>(&rguidProp);
        if (propId == 1 && pdiph && pdiph->dwSize == sizeof(DIPROPDWORD)) {
            const auto* dipdw = reinterpret_cast<const DIPROPDWORD*>(pdiph);
            if (dipdw->dwData > 0 && dipdw->dwData < 256) {
                DIPROPDWORD boosted = *dipdw;
                boosted.dwData = 256;
                Logger::Info("Mouse DIPROP_BUFFERSIZE boosted: %lu -> 256.", dipdw->dwData);
                return Real_DevSetProperty(device, rguidProp, &boosted.diph);
            }
        }
    }
    return Real_DevSetProperty(device, rguidProp, pdiph);
}

HRESULT STDMETHODCALLTYPE Hooked_DevGetDeviceState(IDirectInputDevice8A* device, DWORD cbData, LPVOID lpvData) {
    HRESULT hr = Real_DevGetDeviceState(device, cbData, lpvData);
    if (SUCCEEDED(hr) && device && device == g_mouseDevice.load(std::memory_order_relaxed) &&
        Config::Get().rawMouseInput && lpvData && cbData >= sizeof(DIMOUSESTATE)) {
        auto* state = reinterpret_cast<DIMOUSESTATE*>(lpvData);
        state->lX = g_rawDx.exchange(0, std::memory_order_acq_rel);
        state->lY = g_rawDy.exchange(0, std::memory_order_acq_rel);
    }
    return hr;
}

HRESULT STDMETHODCALLTYPE Hooked_DevGetDeviceData(
    IDirectInputDevice8A* device,
    DWORD cbObjectData,
    LPDIDEVICEOBJECTDATA rgdod,
    LPDWORD pdwInOut,
    DWORD dwFlags
) {
    const DWORD capacity = pdwInOut ? *pdwInOut : 0;
    HRESULT hr = Real_DevGetDeviceData(device, cbObjectData, rgdod, pdwInOut, dwFlags);

    if (SUCCEEDED(hr) && device && device == g_mouseDevice.load(std::memory_order_relaxed) &&
        Config::Get().rawMouseInput && rgdod && pdwInOut && cbObjectData == sizeof(DIDEVICEOBJECTDATA)) {
        const DWORD countIn = *pdwInOut;
        DWORD countOut = 0;
        for (DWORD i = 0; i < countIn; ++i) {
            if (rgdod[i].dwOfs != DIMOFS_X && rgdod[i].dwOfs != DIMOFS_Y) {
                if (countOut != i) {
                    rgdod[countOut] = rgdod[i];
                }
                ++countOut;
            }
        }

        const bool peek = (dwFlags & DIGDD_PEEK) != 0;
        const LONG dx = peek ? g_rawDx.load(std::memory_order_relaxed) : g_rawDx.exchange(0, std::memory_order_acq_rel);
        const LONG dy = peek ? g_rawDy.load(std::memory_order_relaxed) : g_rawDy.exchange(0, std::memory_order_acq_rel);
        const DWORD nowTick = GetTickCount();

        if (dx != 0) {
            if (countOut < capacity) {
                rgdod[countOut].dwOfs = DIMOFS_X;
                rgdod[countOut].dwData = static_cast<DWORD>(dx);
                rgdod[countOut].dwTimeStamp = nowTick;
                rgdod[countOut].dwSequence = g_rawSeq.fetch_add(1, std::memory_order_relaxed);
                ++countOut;
            } else if (!peek) {
                g_rawDx.fetch_add(dx, std::memory_order_relaxed);
            }
        }
        if (dy != 0) {
            if (countOut < capacity) {
                rgdod[countOut].dwOfs = DIMOFS_Y;
                rgdod[countOut].dwData = static_cast<DWORD>(dy);
                rgdod[countOut].dwTimeStamp = nowTick;
                rgdod[countOut].dwSequence = g_rawSeq.fetch_add(1, std::memory_order_relaxed);
                ++countOut;
            } else if (!peek) {
                g_rawDy.fetch_add(dy, std::memory_order_relaxed);
            }
        }

        *pdwInOut = countOut;
    }

    return hr;
}

bool IsSysMouseGuid(REFGUID g) {
    return IsEqualGUID(g, GUID_SysMouse) ||
           IsEqualGUID(g, GUID_SysMouseEm) ||
           IsEqualGUID(g, GUID_SysMouseEm2);
}

void InstallMouseDeviceHooks(IDirectInputDevice8A* device) {
    if (!device) {
        return;
    }
    const auto& cfg = Config::Get();
    if (!cfg.mouseBufferFix && !cfg.rawMouseInput) {
        return;
    }

    g_mouseDevice.store(reinterpret_cast<void*>(device), std::memory_order_release);
    if (cfg.rawMouseInput) {
        StartRawMouseThread();
    }

    std::lock_guard<std::mutex> lock(g_devHookMutex);
    void** vtable = *reinterpret_cast<void***>(device);
    const bool okProp = PatchDeviceVtableSlot(vtable, kIdxDevSetProperty,
                                              reinterpret_cast<void*>(&Hooked_DevSetProperty),
                                              reinterpret_cast<void**>(&Real_DevSetProperty));
    bool okState = true;
    bool okData = true;
    if (cfg.rawMouseInput) {
        okState = PatchDeviceVtableSlot(vtable, kIdxDevGetDeviceState,
                                        reinterpret_cast<void*>(&Hooked_DevGetDeviceState),
                                        reinterpret_cast<void**>(&Real_DevGetDeviceState));
        okData = PatchDeviceVtableSlot(vtable, kIdxDevGetDeviceData,
                                       reinterpret_cast<void*>(&Hooked_DevGetDeviceData),
                                       reinterpret_cast<void**>(&Real_DevGetDeviceData));
    }

    Logger::Info("Installed mouse device hooks (BufferFix=%d, RawInput=%d, SetProp=%d, State=%d, Data=%d).",
                 cfg.mouseBufferFix ? 1 : 0, cfg.rawMouseInput ? 1 : 0, okProp, okState, okData);
}

void RegisterAllowedGuid(REFGUID g) {
    std::lock_guard<std::mutex> lock(g_allowedMutex);
    g_allowedGuids.insert(ToGuidKey(g));
}

bool IsGuidAllowed(REFGUID g) {
    if (IsEqualGUID(g, GUID_SysKeyboard) ||
        IsEqualGUID(g, GUID_SysMouse) ||
        IsEqualGUID(g, GUID_SysKeyboardEm) ||
        IsEqualGUID(g, GUID_SysMouseEm) ||
        IsEqualGUID(g, GUID_SysKeyboardEm2) ||
        IsEqualGUID(g, GUID_SysMouseEm2)) {
        return true;
    }
    std::lock_guard<std::mutex> lock(g_allowedMutex);
    return g_allowedGuids.find(ToGuidKey(g)) != g_allowedGuids.end();
}

std::string FormatGuid(REFGUID g) {
    char buf[64];
    std::snprintf(buf, sizeof(buf),
                  "{%08lX-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
                  g.Data1, g.Data2, g.Data3,
                  g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
                  g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return buf;
}

template <typename TDeviceInstance>
std::string GetInstanceNameUtf8(const TDeviceInstance* lpddi);

template <>
std::string GetInstanceNameUtf8<DIDEVICEINSTANCEA>(const DIDEVICEINSTANCEA* lpddi) {
    return lpddi->tszInstanceName;
}

template <>
std::string GetInstanceNameUtf8<DIDEVICEINSTANCEW>(const DIDEVICEINSTANCEW* lpddi) {
    return Logger::WideToUtf8(lpddi->tszInstanceName);
}

template <typename IDirectInputT, typename IDirectInputDeviceT, typename DeviceInstanceT,
          typename EnumCallbackT, typename CharPtrT, typename ActionFormatT,
          typename EnumSemanticsCbT, typename ConfigureParamsT>
class ProxyDirectInput8 final : public IDirectInputT {
public:
    explicit ProxyDirectInput8(IDirectInputT* real)
        : real_(real), refCount_(1) {
    }

    ~ProxyDirectInput8() {
        if (real_) {
            real_->Release();
            real_ = nullptr;
        }
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, LPVOID* ppvObj) override {
        if (!ppvObj) {
            return E_POINTER;
        }
        if (IsEqualIID(riid, IID_IUnknown) || IsEqualIID(riid, GetExpectedIID())) {
            *ppvObj = this;
            AddRef();
            return S_OK;
        }
        return real_->QueryInterface(riid, ppvObj);
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++refCount_;
    }

    ULONG STDMETHODCALLTYPE Release() override {
        ULONG count = --refCount_;
        if (count == 0) {
            delete this;
        }
        return count;
    }

    HRESULT STDMETHODCALLTYPE CreateDevice(REFGUID rguid, IDirectInputDeviceT** lplpDirectInputDevice, LPUNKNOWN pUnkOuter) override {
        if (!IsGuidAllowed(rguid)) {
            Logger::Debug("DInput8::CreateDevice blocked non-essential HID device %s", FormatGuid(rguid).c_str());
            if (lplpDirectInputDevice) {
                *lplpDirectInputDevice = nullptr;
            }
            return DIERR_DEVICENOTREG;
        }
        HRESULT hr = real_->CreateDevice(rguid, lplpDirectInputDevice, pUnkOuter);
        Logger::Debug("DInput8::CreateDevice(%s) -> 0x%08lX", FormatGuid(rguid).c_str(), hr);
        if (SUCCEEDED(hr) && lplpDirectInputDevice && *lplpDirectInputDevice &&
            IsEqualIID(GetExpectedIID(), IID_IDirectInput8A) && IsSysMouseGuid(rguid)) {
            InstallMouseDeviceHooks(reinterpret_cast<IDirectInputDevice8A*>(*lplpDirectInputDevice));
        }
        return hr;
    }

    HRESULT STDMETHODCALLTYPE EnumDevices(DWORD dwDevType, EnumCallbackT lpCallback, LPVOID pvRef, DWORD dwFlags) override {
        if (!lpCallback) {
            return DIERR_INVALIDPARAM;
        }

        const uint64_t cacheKey = (static_cast<uint64_t>(dwDevType) << 32) | dwFlags;
        std::vector<DeviceInstanceT> devices;
        bool cacheHit = false;

        {
            std::lock_guard<std::mutex> lock(cacheMutex_);
            auto it = enumCache_.find(cacheKey);
            if (it != enumCache_.end()) {
                devices = it->second;
                cacheHit = true;
            }
        }

        if (!cacheHit) {
            struct EnumContext {
                std::vector<DeviceInstanceT> accepted;
                size_t filteredCount = 0;
            } ctx;

            auto collector = [](const DeviceInstanceT* lpddi, LPVOID pv) -> BOOL {
                auto* c = reinterpret_cast<EnumContext*>(pv);
                if (!lpddi) {
                    return DIENUM_CONTINUE;
                }
                const std::string name = GetInstanceNameUtf8(lpddi);
                const char* typeStr = DeviceTypeToString(lpddi->dwDevType);

                if (ShouldAllowEnumeratedDevice(lpddi->dwDevType)) {
                    c->accepted.push_back(*lpddi);
                    RegisterAllowedGuid(lpddi->guidInstance);
                    Logger::Info("DInput8::EnumDevices accepted [%s] \"%s\" %s",
                                 typeStr, name.c_str(), FormatGuid(lpddi->guidInstance).c_str());
                } else {
                    ++c->filteredCount;
                    Logger::Debug("DInput8::EnumDevices filtered [%s] \"%s\" %s",
                                  typeStr, name.c_str(), FormatGuid(lpddi->guidInstance).c_str());
                }
                return DIENUM_CONTINUE;
            };

            HRESULT hr = real_->EnumDevices(dwDevType, collector, &ctx, dwFlags);
            if (FAILED(hr)) {
                Logger::Warn("DInput8::EnumDevices(0x%08lX, 0x%08lX) failed: 0x%08lX", dwDevType, dwFlags, hr);
                return hr;
            }

            Logger::Info("DInput8::EnumDevices(type=0x%lX, flags=0x%lX) cached %zu accepted, %zu filtered HID devices.",
                         dwDevType, dwFlags, ctx.accepted.size(), ctx.filteredCount);

            devices = std::move(ctx.accepted);
            std::lock_guard<std::mutex> lock(cacheMutex_);
            enumCache_[cacheKey] = devices;
        }

        for (auto& dev : devices) {
            if (lpCallback(&dev, pvRef) == DIENUM_STOP) {
                break;
            }
        }
        return DI_OK;
    }

    HRESULT STDMETHODCALLTYPE GetDeviceStatus(REFGUID rguidInstance) override {
        if (!IsGuidAllowed(rguidInstance)) {
            return DIERR_NOTFOUND;
        }
        return real_->GetDeviceStatus(rguidInstance);
    }

    HRESULT STDMETHODCALLTYPE RunControlPanel(HWND hwndOwner, DWORD dwFlags) override {
        return real_->RunControlPanel(hwndOwner, dwFlags);
    }

    HRESULT STDMETHODCALLTYPE Initialize(HINSTANCE hinst, DWORD dwVersion) override {
        return real_->Initialize(hinst, dwVersion);
    }

    HRESULT STDMETHODCALLTYPE FindDevice(REFGUID rguidClass, CharPtrT ptszName, LPGUID pguidInstance) override {
        return real_->FindDevice(rguidClass, ptszName, pguidInstance);
    }

    HRESULT STDMETHODCALLTYPE EnumDevicesBySemantics(CharPtrT ptszUserName, ActionFormatT lpdiActionFormat,
                                                     EnumSemanticsCbT lpCallback, LPVOID pvRef, DWORD dwFlags) override {
        return real_->EnumDevicesBySemantics(ptszUserName, lpdiActionFormat, lpCallback, pvRef, dwFlags);
    }

    HRESULT STDMETHODCALLTYPE ConfigureDevices(LPDICONFIGUREDEVICESCALLBACK lpdiCallback,
                                               ConfigureParamsT lpdiCDParams, DWORD dwFlags, LPVOID pvRefData) override {
        return real_->ConfigureDevices(lpdiCallback, lpdiCDParams, dwFlags, pvRefData);
    }

private:
    static REFIID GetExpectedIID();

    IDirectInputT* real_;
    std::atomic<ULONG> refCount_;
    std::mutex cacheMutex_;
    std::unordered_map<uint64_t, std::vector<DeviceInstanceT>> enumCache_;
};

template <>
REFIID ProxyDirectInput8<IDirectInput8A, IDirectInputDevice8A, DIDEVICEINSTANCEA,
                         LPDIENUMDEVICESCALLBACKA, LPCSTR, LPDIACTIONFORMATA,
                         LPDIENUMDEVICESBYSEMANTICSCBA, LPDICONFIGUREDEVICESPARAMSA>::GetExpectedIID() {
    return IID_IDirectInput8A;
}

template <>
REFIID ProxyDirectInput8<IDirectInput8W, IDirectInputDevice8W, DIDEVICEINSTANCEW,
                         LPDIENUMDEVICESCALLBACKW, LPCWSTR, LPDIACTIONFORMATW,
                         LPDIENUMDEVICESBYSEMANTICSCBW, LPDICONFIGUREDEVICESPARAMSW>::GetExpectedIID() {
    return IID_IDirectInput8W;
}

using ProxyDirectInput8A = ProxyDirectInput8<
    IDirectInput8A, IDirectInputDevice8A, DIDEVICEINSTANCEA,
    LPDIENUMDEVICESCALLBACKA, LPCSTR, LPDIACTIONFORMATA,
    LPDIENUMDEVICESBYSEMANTICSCBA, LPDICONFIGUREDEVICESPARAMSA>;

using ProxyDirectInput8W = ProxyDirectInput8<
    IDirectInput8W, IDirectInputDevice8W, DIDEVICEINSTANCEW,
    LPDIENUMDEVICESCALLBACKW, LPCWSTR, LPDIACTIONFORMATW,
    LPDIENUMDEVICESBYSEMANTICSCBW, LPDICONFIGUREDEVICESPARAMSW>;

} // namespace

HRESULT HandleDirectInput8Create(HRESULT realResult, REFIID riidltf, LPVOID* ppvOut) {
    if (FAILED(realResult) || !ppvOut || !*ppvOut) {
        return realResult;
    }

    if (!Config::Get().directInputFpsFix) {
        Logger::Info("DirectInputFpsFix disabled in config; passing raw IDirectInput8.");
        return realResult;
    }

    if (IsEqualIID(riidltf, IID_IDirectInput8A)) {
        auto* realDI = reinterpret_cast<IDirectInput8A*>(*ppvOut);
        *ppvOut = new ProxyDirectInput8A(realDI);
        Logger::Info("Installed ProxyDirectInput8A wrapper (HID EnumDevices cache active).");
    } else if (IsEqualIID(riidltf, IID_IDirectInput8W)) {
        auto* realDI = reinterpret_cast<IDirectInput8W*>(*ppvOut);
        *ppvOut = new ProxyDirectInput8W(realDI);
        Logger::Info("Installed ProxyDirectInput8W wrapper (HID EnumDevices cache active).");
    } else {
        Logger::Warn("DirectInput8Create called with unexpected IID; leaving raw pointer.");
    }

    return realResult;
}

void Shutdown() {
    g_rawStop.store(true, std::memory_order_release);
    const DWORD tid = g_rawThreadId.load(std::memory_order_acquire);
    if (tid != 0) {
        PostThreadMessageW(tid, WM_QUIT, 0, 0);
    }
    std::lock_guard<std::mutex> lock(g_rawThreadMutex);
    if (g_rawThread.joinable()) {
        g_rawThread.join();
    }
}

} // namespace CondemnedFix::DInputFix
