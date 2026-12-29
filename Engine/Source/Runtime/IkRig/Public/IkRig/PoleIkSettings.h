#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 무릎 방향 솔버의 설정이다(Docs/Design/IkRig 3.4절 — UE FIKRigPoleSolverSettings).
ROCKS_STRUCT()
struct PoleIkSettings {
    ROCKS_GENERATED_BODY()

    // 사슬의 처음과 끝이다. 사이에 본이 하나 이상 있어야 한다.
    ROCKS_PROPERTY(Edit, Category = "Pole") Name startBone;
    ROCKS_PROPERTY(Edit, Category = "Pole") Name endBone;
    // 두 번째 본(무릎)이 바라볼 목표다.
    ROCKS_PROPERTY(Edit, Category = "Pole") Name goal;
    // 세기다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Pole", Min = 0, Max = 1) float alpha = 1.0f;
};

} // namespace rocks
