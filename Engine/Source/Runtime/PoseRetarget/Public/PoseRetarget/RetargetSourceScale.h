#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RetargetScalePivot.h>

namespace rocks {

// 원본을 키우거나 줄여 놓고 옮기는 설정이다(Docs/Design/PoseRetarget 4.4절 — UE
// FIKRetargetScaleSourceOpSettings). 단위가 다르게 가져온 뼈대에 쓴다. 모든 step보다 먼저 듣는다.
ROCKS_STRUCT()
struct RetargetSourceScale {
    ROCKS_GENERATED_BODY()

    // 원본의 본의 자리에 곱한다(0.01–10000).
    ROCKS_PROPERTY(Edit, Category = "Source Scale", Min = 0.01, Max = 10000.0)
    float scale = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Source Scale")
    RetargetScalePivot pivot = RetargetScalePivot::Origin;
    // 비우면 rig의 루트다.
    ROCKS_PROPERTY(Edit, Category = "Source Scale", EnableIf = "pivot == RetargetScalePivot::Bone")
    Name pivotBone;
    // 본의 높이를 0으로 본다. 발이 바닥에 남는다.
    ROCKS_PROPERTY(Edit, Category = "Source Scale", EnableIf = "pivot == RetargetScalePivot::Bone")
    bool isPivotOnFloor = false;
};

} // namespace rocks
