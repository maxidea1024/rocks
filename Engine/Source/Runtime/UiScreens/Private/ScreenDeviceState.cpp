#include <UiScreens/ScreenDeviceState.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::ui {

namespace {

constexpr LogCategory LogScreenDeviceState{"UiScreens.DeviceState"};

} // namespace

ScreenDeviceState::ScreenDeviceState(Allocator& allocator, ScreenInputDevice initial) noexcept
    : device_(initial), changed_(allocator) {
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

    device_ = value;
    changed_.Broadcast(value);
}
} // namespace rocks::ui
