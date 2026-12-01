#include "../MiniaudioDeviceWatcher.h"

#include <Audio/AudioOutput.h>
#include <Base/PlacementNew.h>
#include <Core/Move.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Atomics.h>
#include <Platform/Win64/ComRef.h>

#include <Platform/Win64/WindowsHeadersBegin.h>

#include <Windows.h>
#include <mmdeviceapi.h>

#include <Platform/Win64/WindowsHeadersEnd.h>

// Windows 장치 알림 감시자다(Docs/Design/AudioSystem 3.50.8절 — UE WindowsMMNotificationClient
// 대응). IMMNotificationClient 콜백은 OS 스레드에서 오므로 원자 표지만 쓴다. COM은 miniaudio
// context 초기화가 이 스레드에서 이미 연 뒤에 만든다(MiniaudioOutput::Open).
namespace rocks::audio::miniaudio_support {

namespace {

inline constexpr LogCategory LogMiniaudioWatcher{"MiniaudioWatcher"};

// WASAPI endpoint id 최대 UTF-16 단위다(miniaudio ma_device_id.wasapi와 같다).
constexpr usize WatcherEndpointIdUnits = 64;

bool SameEndpoint(const char16_t* left, LPCWSTR right) noexcept {
    if (left == nullptr || right == nullptr) {
        return false;
    }

    for (usize index = 0; index < WatcherEndpointIdUnits; ++index) {
        const char16_t a = left[index];
        const char16_t b = static_cast<char16_t>(right[index]);
        if (a != b) {
            return false;
        }

        if (a == 0) {
            return true;
        }
    }

    return true;
}

// IMMNotificationClient 구현이다(참조 계수 — 등록 해제 뒤 마지막 Release에서 사라진다). 마지막
// Release는 OS 콜백 스레드에서 올 수 있으므로 allocator는 스레드 안전해야 한다(backend allocator —
// 엔진 allocator).
class WatcherClient final : public IMMNotificationClient {
public:
    WatcherClient(Allocator& allocator, const char16_t* openedEndpointId,
                  bool followDefault) noexcept
        : allocator_(allocator), followDefault_(followDefault) {
        for (usize index = 0; index < WatcherEndpointIdUnits; ++index) {
            const char16_t unit = openedEndpointId != nullptr ? openedEndpointId[index] : 0;
            endpoint_[index] = unit;
            if (unit == 0) {
                break;
            }
        }

        endpoint_[WatcherEndpointIdUnits - 1] = 0;
        references_.Store<platform::MemoryOrder::Relaxed>(1);
    }

    uint32 TakeEvents() noexcept {
        return events_.Exchange<platform::MemoryOrder::AcquireRelease>(0);
    }

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override {
        if (out == nullptr) {
            return E_POINTER;
        }

        if (id == __uuidof(IUnknown) || id == __uuidof(IMMNotificationClient)) {
            *out = static_cast<IMMNotificationClient*>(this);
            AddRef();
            return S_OK;
        }

        *out = nullptr;
        return E_NOINTERFACE;
    }

    ULONG STDMETHODCALLTYPE AddRef() override {
        return static_cast<ULONG>(references_.FetchAdd<platform::MemoryOrder::Relaxed>(1) + 1);
    }

    ULONG STDMETHODCALLTYPE Release() override {
        const uint32 left = references_.FetchSub<platform::MemoryOrder::AcquireRelease>(1) - 1;
        if (left == 0) {
            // 자기 할당을 돌려준다(Rocks allocator — 마지막 참조가 사라질 때).
            Allocator& allocator = allocator_;
            this->~WatcherClient();
            (void)allocator.Deallocate(this);
        }

        return static_cast<ULONG>(left);
    }

    HRESULT STDMETHODCALLTYPE OnDeviceStateChanged(LPCWSTR id, DWORD state) override {
        if (state != DEVICE_STATE_ACTIVE && SameEndpoint(endpoint_, id)) {
            Mark(AudioDeviceEventLost);
        }

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceAdded(LPCWSTR id) override {
        (void)id;
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDeviceRemoved(LPCWSTR id) override {
        if (SameEndpoint(endpoint_, id)) {
            Mark(AudioDeviceEventLost);
        }

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnDefaultDeviceChanged(EDataFlow flow, ERole role,
                                                     LPCWSTR id) override {
        // UE처럼 재생 흐름의 console 역할만 보고, 새 기본이 지금 열린 장치와 같으면 무시한다(중복
        // 알림에 교체하지 않게 — 3.50.8절).
        if (followDefault_ && flow == eRender && role == eConsole && !SameEndpoint(endpoint_, id)) {
            Mark(AudioDeviceEventDefaultChanged);
        }

        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE OnPropertyValueChanged(LPCWSTR id, const PROPERTYKEY key) override {
        (void)id;
        (void)key;
        return S_OK;
    }

private:
    void Mark(uint32 event) noexcept {
        (void)events_.FetchOr<platform::MemoryOrder::Release>(event);
    }

    Allocator& allocator_;
    char16_t endpoint_[WatcherEndpointIdUnits] = {};
    bool followDefault_ = false;
    platform::Atomic<uint32> events_;
    platform::Atomic<uint32> references_;
};

class WindowsWatcher final : public MiniaudioDeviceWatcher {
public:
    WindowsWatcher(platform::windows::ComRef<IMMDeviceEnumerator> enumerator,
                   WatcherClient* client) noexcept
        : enumerator_(Move(enumerator)), client_(client) {
    }

    ~WindowsWatcher() override {
        (void)enumerator_->UnregisterEndpointNotificationCallback(client_);
        client_->Release();
    }

    uint32 TakeEvents() noexcept override {
        return client_->TakeEvents();
    }

private:
    platform::windows::ComRef<IMMDeviceEnumerator> enumerator_;
    WatcherClient* client_ = nullptr;
};

} // namespace

UniquePtr<MiniaudioDeviceWatcher> CreateMiniaudioDeviceWatcher(Allocator& allocator,
                                                               const char16_t* openedEndpointId,
                                                               bool followDefault) noexcept {
    platform::windows::ComRef<IMMDeviceEnumerator> enumerator;
    const HRESULT created =
        CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                         __uuidof(IMMDeviceEnumerator), reinterpret_cast<void**>(enumerator.Out()));
    if (FAILED(created)) {
        Log::Warning(LogMiniaudioWatcher,
                     "Audio device notifications are unavailable (MMDeviceEnumerator {Result})",
                     static_cast<int32>(created));
        return {};
    }

    auto memory = allocator.Allocate(sizeof(WatcherClient), alignof(WatcherClient));
    if (!memory) {
        return {};
    }

    auto* client = ::new (memory.Value()) WatcherClient(allocator, openedEndpointId, followDefault);

    const HRESULT registered = enumerator->RegisterEndpointNotificationCallback(client);
    if (FAILED(registered)) {
        client->Release();
        Log::Warning(LogMiniaudioWatcher,
                     "Audio device notifications could not be registered ({Result})",
                     static_cast<int32>(registered));
        return {};
    }

    IMMDeviceEnumerator* registeredWith = enumerator.Get();
    registeredWith->AddRef();
    auto made = UniquePtr<WindowsWatcher>::TryMake(allocator, Move(enumerator), client);
    if (!made) {
        (void)registeredWith->UnregisterEndpointNotificationCallback(client);
        registeredWith->Release();
        client->Release();
        return {};
    }

    registeredWith->Release();
    return UniquePtr<MiniaudioDeviceWatcher>(Move(made.Value()));
}

} // namespace rocks::audio::miniaudio_support
