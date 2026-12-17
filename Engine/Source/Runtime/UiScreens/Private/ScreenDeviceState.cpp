#include <UiScreens/ScreenDeviceState.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogScreenDeviceState{"UiScreens.DeviceState"};

// release가 아닌 빌드가 늘 지원으로 보는 장치다(UE CommonInputSubsystem.cpp 538–545행 — 개발
// 중 터치 시뮬레이션).
#if ROCKS_BUILD_RELEASE
constexpr uint8 AlwaysSupportedDevices = 0;
#else
constexpr uint8 AlwaysSupportedDevices = ScreenInputDeviceBit(ScreenInputDevice::Touch);
#endif

} // namespace

ScreenDeviceState::ScreenDeviceState(Allocator& allocator, ScreenInputDevice initial) noexcept
    : device_(initial), gamepadName_(allocator), changed_(allocator) {
}

ScreenInputDevice ScreenDeviceState::Device() const noexcept {
    return device_;
}

MulticastDelegate<void(ScreenInputDevice)>& ScreenDeviceState::OnChanged() noexcept {
    return changed_;
}

void ScreenDeviceState::SetDevice(ScreenInputDevice value) noexcept {
    // 범위 밖 장치는 계약 위반이다(mask bit 자리 — HardwareVisibilityWidget의 1 << device).
    if (static_cast<uint8>(value) >= ScreenInputDeviceCount) {
        Log::Fatal(LogScreenDeviceState, "Screen input device {Value} is out of range",
                   static_cast<uint32>(value));
    }

    if (device_ == value) {
        return;
    }

    if (!Supports(value)) {
        Log::Debug(LogScreenDeviceState,
                   "Ignored a switch to screen input device {Value}, which this platform does "
                   "not support",
                   static_cast<uint32>(value));
        return;
    }

    device_ = value;
    changed_.Broadcast(value);
}

StringView ScreenDeviceState::GamepadName() const noexcept {
    return gamepadName_.View();
}

Result<void> ScreenDeviceState::SetGamepadName(StringView name) noexcept {
    if (gamepadName_.View() != name) {
        if (auto assigned = gamepadName_.TryAssign(name); !assigned) {
            return assigned;
        }
    }

    changed_.Broadcast(device_);
    return Result<void>::Success();
}

uint8 ScreenDeviceState::SupportedDevices() const noexcept {
    return static_cast<uint8>(supported_ | AlwaysSupportedDevices);
}

bool ScreenDeviceState::Supports(ScreenInputDevice device) const noexcept {
    return (SupportedDevices() & ScreenInputDeviceBit(device)) != 0;
}

Result<void> ScreenDeviceState::SetSupportedDevices(uint8 mask,
                                                    ScreenInputDevice fallback) noexcept {
    const uint8 effective = static_cast<uint8>(mask | AlwaysSupportedDevices);
    if ((mask & ~AllScreenInputDevices) != 0 || (effective & ScreenInputDeviceBit(fallback)) == 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    supported_ = mask;
    if ((effective & ScreenInputDeviceBit(device_)) == 0) {
        device_ = fallback;
        changed_.Broadcast(device_);
    }

    return Result<void>::Success();
}
} // namespace rocks::ui
