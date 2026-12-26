#pragma once

#include <Core/Math/Vector2.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>

namespace rocks::ui {

// 화면 터치 조작의 컨트롤(스틱이나 버튼) 하나다(UE FTouchInputControl —
// Docs/Design/TouchInput.ko.md 5.3절).
//
// 위치와 크기 값은 음수면 오른쪽·아래 가장자리 기준이고, 절댓값이 1 이하면 화면에 대한 비율, 1을
// 넘으면 길이(화면 긴 변이 1024일 때의 단위)다. 예: center (0.12, -0.2)는 왼쪽에서 12%, 아래에서
// 20%다.
//
// 참조 struct다(ObjectRef): TouchControlsAsset::controls(StructRefArray)의 원소로만 둔다.
ROCKS_STRUCT()
struct TouchControl {
    ROCKS_GENERATED_BODY()

    explicit TouchControl(Allocator& allocator) noexcept : mainKey(allocator), altKey(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Control",
                   Help = "Treat the control as a simple button instead of a stick.")
    bool treatAsButton = false;
    // 그림 에셋이다(Texture2D·Material·MaterialInstance — 강한 참조라 에셋과 함께 상주한다). 비어
    // 있으면 그리지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Control", Help = "Image of the stick thumb.")
    ObjectRef<Object> thumbImage;
    ROCKS_PROPERTY(Edit, Category = "Control", Help = "Image behind the thumb.")
    ObjectRef<Object> backgroundImage;
    ROCKS_PROPERTY(Edit, Category = "Control",
                   Help = "Resting center. Negative values are measured from the right or bottom "
                          "edge. Up to 1 is relative to the screen, above 1 is a length.")
    Vec2 center;
    ROCKS_PROPERTY(Edit, Category = "Control",
                   Help = "Size of the background. Up to 1 is relative to the screen, above 1 is a "
                          "length.")
    Vec2 visualSize;
    ROCKS_PROPERTY(Edit, Category = "Control",
                   Help = "Size of the thumb. Up to 1 is relative to the screen, above 1 is a "
                          "length.")
    Vec2 thumbSize;
    ROCKS_PROPERTY(Edit, Category = "Control",
                   Help = "Size of the area around the center that accepts touches. Up to 1 is "
                          "relative to the screen, above 1 is a length.")
    Vec2 interactionSize;
    ROCKS_PROPERTY(Edit, Category = "Control", Help = "Scale of the value sent by the control.")
    Vec2 inputScale{1.0f, 1.0f};
    // 키는 InputActions 바인딩처럼 저장 이름이다(input::InputKeyName — "Gamepad_LeftX"). 스틱이
    // 비었으면 첫 컨트롤은 왼쪽 스틱, 나머지는 오른쪽 스틱이다. 버튼은 비우면 아무것도 보내지
    // 않는다.
    ROCKS_PROPERTY(Edit, Category = "Control",
                   Help = "Key sent by the control. For sticks, this is the horizontal axis.")
    String mainKey;
    ROCKS_PROPERTY(Edit, Category = "Control", EnableIf = "!treatAsButton",
                   Help = "Key sent by the vertical axis of a stick.")
    String altKey;
};

} // namespace rocks::ui
