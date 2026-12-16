#pragma once

#include <Core/Text/String.h>
#include <UiScreens/InputIconBrush.h>

namespace rocks::ui {

// key 하나의 아이콘이다(UE FCommonInputKeyBrushConfiguration — Docs/Design/UiToolkit 51.7절 UG3a
// 1항). key는 InputActions 바인딩처럼 UE key 이름이다(input::InputKeyName·ParseInputKey —
// "SpaceBar", "Gamepad_FaceButton_Bottom"). 읽지 못하는 이름은 진단하고 그 항목은 맞지 않는다.
//
// 참조 struct다(InputIconBrush의 ObjectRef): InputIconSet::keyIcons(StructRefArray)의 원소로만
// 둔다.
ROCKS_STRUCT()
struct InputKeyIcon {
    ROCKS_GENERATED_BODY()

    explicit InputKeyIcon(Allocator& allocator) noexcept : key(allocator), icon(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Key") String key;
    ROCKS_PROPERTY(Edit, Category = "Key") InputIconBrush icon;
};

} // namespace rocks::ui
