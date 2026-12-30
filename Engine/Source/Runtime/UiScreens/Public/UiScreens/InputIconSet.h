#pragma once

#include <AssetRuntime/Package.h>
#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <InputActions/InputKey.h>
#include <Localization/Text.h>
#include <Object/SoftObjectRef.h>
#include <Object/StructRefArray.h>
#include <UiScreens/InputIconDiagnostic.h>
#include <UiScreens/InputIconHardwareId.h>
#include <UiScreens/InputKeyIcon.h>
#include <UiScreens/InputKeySetIcon.h>
#include <UiScreens/ScreenInputDevice.h>

namespace rocks::ui {

// 입력 장치 한 종류의 key → 아이콘 자료 에셋이다(UE UCommonInputBaseControllerData —
// Docs/Design/UiToolkit 51.7절 UG3a 1항). 플랫폼 설정(InputIconSettings::iconSets)이 경로로 고르고,
// InputIconSubsystem이 상주시켜 장치·패드 이름에 맞는 자료에서 아이콘을 찾는다. 그림은 강한 참조라
// 자료와 함께 상주한다.
//
// 사용 예(한 key의 아이콘):
//   const input::InputKey keys[] = {input::InputKey::FromKey(input::Key::Space)};
//   if (const InputIconBrush* brush = iconSet.FindIcon(keys)) { ... brush->image.Handle() ... }
//
// 스레드: 에셋 객체 Registry의 소유 스레드 전용이다.
ROCKS_CLASS(ScriptType)
class ROCKS_UISCREENS_API InputIconSet final : public Asset {
    ROCKS_GENERATED_BODY()

public:
    explicit InputIconSet(Allocator& allocator) noexcept
        : gamepadName(allocator), gamepadHardwareIds(allocator), controllerImage(allocator),
          controllerButtonMaskImage(allocator), keyIcons(allocator), keySetIcons(allocator) {
    }

    // keys에 맞는 아이콘이다(UE TryGetInputBrush — 51.7절 UG3a 1항). key가 없으면 null, 하나면
    // keyIcons, 둘 이상이면 keySetIcons(원소 둘 이상·개수 같음·keys를 모두 담음)의 첫 항목이다.
    // 그림이 없거나 읽지 못하는 key 이름의 항목은 맞지 않는다. 없으면 null이다. 반환 포인터는 자료
    // 객체의 수명과 Borrow 안에서만 유효하다.
    const InputIconBrush* FindIcon(Span<const input::InputKey> keys) const noexcept;

    // 자료 문제를 out 끝에 더한다(51.7절 UG3a 1항 — 그림 없음·모르는 key 이름·중복 key·짧은 key
    // 묶음·패드 아닌 자료의 패드 이름). 정렬·삭제는 하지 않는다(편집기 몫). 오류: 할당
    // 실패(그때까지 더한 것은 남는다).
    Result<void> Diagnose(Array<InputIconDiagnostic>& out) const noexcept;

    // 이 자료의 장치 종류다(UE InputType).
    ROCKS_PROPERTY(Edit, Category = "Default")
    ScreenInputDevice device = ScreenInputDevice::KeyboardMouse;
    // 패드 종류 이름이다(UE GamepadName — 패드 자료만 본다. ASCII 대소문자를 무시해 맞춘다).
    ROCKS_PROPERTY(Edit, Category = "Gamepad", EnableIf = "device == ScreenInputDevice::Gamepad")
    String gamepadName;
    ROCKS_PROPERTY(Edit, Category = "Gamepad", EnableIf = "device == ScreenInputDevice::Gamepad")
    Text gamepadDisplayName;
    ROCKS_PROPERTY(Edit, Category = "Gamepad", EnableIf = "device == ScreenInputDevice::Gamepad")
    Text gamepadCategory;
    ROCKS_PROPERTY(Edit, Category = "Gamepad", EnableIf = "device == ScreenInputDevice::Gamepad")
    Text gamepadPlatformName;
    // 하드웨어 → 이 패드 종류 표다(UE GamepadHardwareIdMapping — 지금은 저장만, 51.4절).
    ROCKS_PROPERTY(Edit, Category = "Gamepad", EnableIf = "device == ScreenInputDevice::Gamepad")
    Array<InputIconHardwareId> gamepadHardwareIds;
    // 설정 화면용 컨트롤러 그림이다(UE ControllerTexture·ControllerButtonMaskTexture — 저장만).
    ROCKS_PROPERTY(Edit, Category = "Display") SoftObjectRef<Object> controllerImage;
    ROCKS_PROPERTY(Edit, Category = "Display") SoftObjectRef<Object> controllerButtonMaskImage;
    // key 하나의 아이콘 표다(UE InputBrushDataMap).
    ROCKS_PROPERTY(Edit, Category = "Display", ElementTitle = "key")
    StructRefArray<InputKeyIcon> keyIcons;
    // key 묶음의 아이콘 표다(UE InputBrushKeySets).
    ROCKS_PROPERTY(Edit, Category = "Display", ElementTitle = "keys")
    StructRefArray<InputKeySetIcon> keySetIcons;
};

} // namespace rocks::ui
