#pragma once

#include <Base/Types.h>
#include <Localization/Text.h>
#include <UiScreens/ScreenInputDevice.h>

namespace rocks::ui {

// 화면 동작 바인딩 하나를 동작 표시줄에 어떻게 보일지다(UE FBindUIActionArgs의 bDisplayInActionBar·
// OverrideDisplayName·InputTypesExemptFromValidKeyCheck — Docs/Design/UiToolkit 51.7절 UG3b 1항).
//
// - displayInActionBar: 거짓이면 표시줄에 나오지 않는다(UiWorld CVar
//   `ui.action_bar.ignore_opt_out`이 참이면 무시된다).
// - displayName: 비어 있으면 액션 설정의 description을 쓴다.
// - exemptDevices: 이 장치(ScreenInputDeviceBit 묶음)에서는 그 장치의 key가 없어도 표시줄에 남는다
//   (기본 KeyboardMouse·Touch — 마우스·터치로 단추를 누를 수 있다).
//
// 사용 예:
//   ScreenActionDisplay display;
//   display.displayName = Loc("Inventory.Drop", "Drop");
//   (void)screen.BindAction(dropAction, Move(callback), display);
//
// Text가 복사되지 않으므로 이동 전용이고 사본은 Clone이다.
struct ScreenActionDisplay {
    static constexpr uint8 DefaultExemptDevices =
        ScreenInputDeviceBit(ScreenInputDevice::KeyboardMouse) |
        ScreenInputDeviceBit(ScreenInputDevice::Touch);

    // 같은 값의 사본이다(Text는 노드를 나눠 쥔다 — 할당 실패가 없다).
    ScreenActionDisplay Clone() const noexcept {
        ScreenActionDisplay copy;
        copy.displayInActionBar = displayInActionBar;
        copy.displayName = displayName.Clone();
        copy.exemptDevices = exemptDevices;
        return copy;
    }

    // exemptDevices가 장치 bit만 켰는지다(Screen::BindAction·SetActionDisplay가 아니면
    // InvalidArgument).
    bool HasValidDevices() const noexcept {
        return (exemptDevices & ~AllScreenInputDevices) == 0;
    }

    // 같은 표시 값인지다(이름은 Text::IsIdentical — 같으면 바인딩 revision을 올리지 않는다).
    bool IsSame(const ScreenActionDisplay& other) const noexcept {
        return displayInActionBar == other.displayInActionBar &&
               exemptDevices == other.exemptDevices && displayName.IsIdentical(other.displayName);
    }

    bool displayInActionBar = true;
    Text displayName;
    uint8 exemptDevices = DefaultExemptDevices;
};

} // namespace rocks::ui
