#pragma once
#include <Core/Delegate.h>
#include <Core/Result.h>
#include <Core/Text/String.h>

namespace rocks::ui {

enum class ScreenInputDevice : uint8 {
    KeyboardMouse,
    Gamepad,
    Touch
};

// 입력 장치 종류 수와 모든 장치를 켠 마스크다(장치마다 bit 하나).
inline constexpr uint8 ScreenInputDeviceCount = static_cast<uint8>(ScreenInputDevice::Touch) + 1;
inline constexpr uint8 AllScreenInputDevices = (1u << ScreenInputDeviceCount) - 1;

// 장치 하나의 마스크 bit다(범위 밖 값은 0).
constexpr uint8 ScreenInputDeviceBit(ScreenInputDevice device) noexcept {
    return static_cast<uint8>(device) < ScreenInputDeviceCount
               ? static_cast<uint8>(1u << static_cast<uint8>(device))
               : 0;
}

// 한 플레이어의 마지막 입력 장치·패드 이름·지원 장치를 공유한다(UE UCommonInputSubsystem의
// CurrentInputType·GamepadInputType·SupportsInputType — Docs/Design/UiToolkit 51.7절 UG3a 3항).
// 라우터를 닫은 뒤에도 마지막 상태를 안전하게 읽는다.
//
// 알림(OnChanged)은 지금 장치를 넘긴다. 장치가 바뀌거나 패드 이름을 정하면(같은 이름이어도 —
// UE SetGamepadInputType) 알린다. 그래서 받는 쪽이 장치 바뀜만 원하면 이전 값과 비교해야 한다
// (ScreenInputRouter가 그렇게 한다).
//
// 사용 예:
//   auto state = SharedPtr<ScreenDeviceState>::TryMake(allocator, allocator,
//                                                       ScreenInputDevice::KeyboardMouse);
//   (void)state.Value()->SetGamepadName("XSX");
//   state.Value()->SetDevice(ScreenInputDevice::Gamepad);
//
// 스레드: 게임 스레드 전용이다.
class ROCKS_UISCREENS_API ScreenDeviceState final {
public:
    // 처음에는 모든 장치를 지원하고 패드 이름은 비어 있다.
    ScreenDeviceState(Allocator& allocator, ScreenInputDevice initial) noexcept;
    ScreenInputDevice Device() const noexcept;
    MulticastDelegate<void(ScreenInputDevice)>& OnChanged() noexcept;
    // 장치를 정한다(UE UCommonInputSubsystem::SetCurrentInputType — Docs/Design/UiToolkit 39.7절).
    // 보통은 ScreenInputRouter가 입력으로 바꾸고, 도구·설정 화면·시험이 직접 정할 수도
    // 있다(라우터는 이 상태를 구독해 따른다). 같은 장치면 알리지 않는다. 지원하지 않는 장치면
    // 바꾸지 않는다(플랫폼 정책이라 Debug 로그 — UE도 조용히 무시한다). 범위 밖 값은 계약
    // 위반(Fatal)이다.
    void SetDevice(ScreenInputDevice value) noexcept;

    // 지금 패드 종류 이름이다(UE GamepadInputType — 아이콘 자료의 gamepadName과 ASCII 대소문자를
    // 무시해 맞춘다). 비어 있으면 정하지 않은 것이다.
    StringView GamepadName() const noexcept;
    // 패드 이름을 정하고 같은 이름이어도 알린다(UE SetGamepadInputType — 하드웨어가 같은 종류로
    // 다시 잡혀도 아이콘을 다시 고른다). 오류: 할당 실패(이름·알림 그대로).
    Result<void> SetGamepadName(StringView name) noexcept;

    // 지원 장치 마스크다(ScreenInputDeviceBit의 합). release가 아닌 빌드는 Touch를 늘 포함한다
    // (UE UCommonInputSubsystem::PlatformSupportsInputType — 개발 중 터치 시뮬레이션).
    uint8 SupportedDevices() const noexcept;
    bool Supports(ScreenInputDevice device) const noexcept;
    // 지원 장치를 정한다(플랫폼 설정 — UE UCommonInputPlatformSettings의 bSupports*). 지금 장치가
    // 새 마스크 밖이면 fallback으로 옮기고 알린다. 오류: mask가 장치 bit 밖을 켬·fallback이 새
    // 마스크 밖이면 InvalidArgument(상태 그대로).
    Result<void> SetSupportedDevices(uint8 mask, ScreenInputDevice fallback) noexcept;

private:
    ScreenInputDevice device_;
    uint8 supported_ = AllScreenInputDevices;
    String gamepadName_;
    MulticastDelegate<void(ScreenInputDevice)> changed_;
};
} // namespace rocks::ui
