#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <UiScreens/InputIconBrush.h>

namespace rocks::ui {

// key 묶음 하나의 아이콘이다(UE FCommonInputKeySetBrushConfiguration — Docs/Design/UiToolkit 51.7절
// UG3a 1항). 여러 key에 묶인 동작(예: 방향 키 넷 → 십자 아이콘 하나)을 그린다. 원소가 둘 이상이어야
// 쓰인다(UE와 같다). key 이름 규칙은 InputKeyIcon과 같다.
//
// 참조 struct다(InputIconBrush의 ObjectRef): InputIconSet::keySetIcons(StructRefArray)의 원소로만
// 둔다.
ROCKS_STRUCT()
struct InputKeySetIcon {
    ROCKS_GENERATED_BODY()

    explicit InputKeySetIcon(Allocator& allocator) noexcept : keys(allocator), icon(allocator) {
    }

    ROCKS_PROPERTY(Edit, Category = "Keys") Array<String> keys;
    ROCKS_PROPERTY(Edit, Category = "Keys") InputIconBrush icon;
};

} // namespace rocks::ui
