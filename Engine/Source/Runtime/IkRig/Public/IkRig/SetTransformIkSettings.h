#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 본 정하기 솔버의 설정이다(Docs/Design/IkRig 3.6절 — UE FIKRigSetTransformSettings).
ROCKS_STRUCT()
struct SetTransformIkSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Set Transform") Name bone;
    ROCKS_PROPERTY(Edit, Category = "Set Transform") Name goal;
    // 위치, 회전, 전체의 정도다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Set Transform", Min = 0, Max = 1) float positionAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Set Transform", Min = 0, Max = 1) float rotationAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Set Transform", Min = 0, Max = 1) float alpha = 1.0f;
    // 자식이 따라 움직인다. 거짓이면 자식은 component 공간에서 제자리에 있다.
    ROCKS_PROPERTY(Edit, Category = "Set Transform") bool movesChildren = true;
};

} // namespace rocks
