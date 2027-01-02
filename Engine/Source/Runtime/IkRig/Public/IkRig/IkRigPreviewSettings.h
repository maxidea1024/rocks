#pragma once

#include <Meta/Annotations.h>

namespace rocks {

// 편집기의 뷰포트에 목표를 그리는 모양이다(Docs/Design/IkRig 6.3절 — UE UIKRigDefinition의 Viewport
// Goal Settings).
ROCKS_STRUCT()
struct IkRigPreviewSettings {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Viewport Goal Settings") bool drawsGoals = true;
    // 상자 한 변의 길이다(UE GoalSize와 같다).
    ROCKS_PROPERTY(Edit, Category = "Viewport Goal Settings", Min = 0, Units = "Centimeters")
    float goalSize = 7.0f;
    ROCKS_PROPERTY(Edit, Category = "Viewport Goal Settings", Min = 0) float goalThickness = 0.7f;
};

} // namespace rocks
