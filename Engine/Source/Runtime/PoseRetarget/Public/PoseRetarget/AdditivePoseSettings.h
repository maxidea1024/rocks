#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 적어 둔 pose의 차이를 결과에 더하는 step의 설정이다(Docs/Design/PoseRetarget 4.3절 — UE
// FIKRetargetAdditivePoseOpSettings). 모든 클립에 같은 고침을 줄 때 쓴다.
ROCKS_STRUCT()
struct AdditivePoseSettings {
    ROCKS_GENERATED_BODY()

    // 대상의 리타깃 pose 가운데 하나의 이름이다. 비우면 아무것도 하지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Pose") Name pose;
    // 세기다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Pose", Min = 0, Max = 1) float alpha = 1.0f;
};

} // namespace rocks
