#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Object/StructRefArray.h>
#include <UiScreens/TouchControl.h>
#include <UiScreens/TouchControlsDiagnostic.h>
#include <UiScreens/VirtualJoystickControl.h>
#include <UiScreens/VirtualJoystickSettings.h>

namespace rocks::ui {

// 화면에 그리는 터치 조작(가상 스틱·버튼) 한 벌의 에셋이다(UE UTouchInterface —
// Docs/Design/TouchInput.ko.md 5.3절). 그림은 강한 참조라 에셋과 함께 상주한다. 게임은 설정
// input.default_touch_controls나 PlayerTouchControls로 고른다.
//
// 사용 예(동작에 넣기):
//   Array<VirtualJoystickControl> controls(allocator);
//   if (asset.BuildControls(controls)) {
//       (void)joystick.SetControls(controls.View(), asset.JoystickSettings());
//   }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_UISCREENS_API TouchControlsAsset final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit TouchControlsAsset(Allocator& allocator) noexcept : controls(allocator) {
    }

    // 컨트롤을 동작에 넣을 값으로 바꾼다(원소 순서 그대로). out은 새 내용으로 바뀐다. 스틱의 빈
    // 키는 기본 스틱으로 채우고, 버튼의 빈 키와 읽지 못하거나 보낼 수 없는 키는 None이다(Diagnose가
    // 알린다). 0인 inputScale은 1이다. 오류: 할당 실패면 OutOfMemory이고 out은 그대로다.
    Result<void> BuildControls(Array<VirtualJoystickControl>& out) const noexcept;

    VirtualJoystickSettings JoystickSettings() const noexcept;

    // 에셋의 문제를 out 끝에 더한다. 오류: 할당 실패(그때까지 더한 것은 남는다).
    Result<void> Diagnose(Array<TouchControlsDiagnostic>& out) const noexcept;

    ROCKS_PROPERTY(Edit, Category = "Touch Controls",
                   Help = "Sticks and buttons in drawing order. Earlier controls take a touch "
                          "first.")
    StructRefArray<TouchControl> controls;
    ROCKS_PROPERTY(Edit, Category = "Touch Controls", Min = 0, Max = 1,
                   Help = "Opacity of all controls while any control is in use.")
    float activeOpacity = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Touch Controls", Min = 0, Max = 1,
                   Help = "Opacity of all controls while no control is in use.")
    float inactiveOpacity = 0.1f;
    ROCKS_PROPERTY(
        Edit, Category = "Touch Controls", Units = "Milliseconds", Min = 0,
        Help = "How long after the last touch the controls fade to the inactive opacity.")
    float timeUntilDeactiveMs = 500.0f;
    ROCKS_PROPERTY(Edit, Category = "Touch Controls", Units = "Milliseconds", Min = 0,
                   Help = "How long after fading the controls return to their resting centers. 0 "
                          "keeps them in place.")
    float timeUntilResetMs = 2000.0f;
    ROCKS_PROPERTY(Edit, Category = "Touch Controls", Units = "Milliseconds", Min = 0,
                   Help = "How long a finger must stay down before a control reacts.")
    float activationDelayMs = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Touch Controls",
                   Help = "Keep the controls at their resting centers instead of moving them under "
                          "the finger.")
    bool preventRecenter = false;
    ROCKS_PROPERTY(Edit, Category = "Touch Controls", Units = "Milliseconds", Min = 0,
                   EnableIf = "!preventRecenter",
                   Help = "Delay before the controls are first drawn.")
    float startupDelayMs = 0.0f;
};

} // namespace rocks::ui
