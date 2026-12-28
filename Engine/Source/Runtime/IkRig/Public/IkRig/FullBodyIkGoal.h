#pragma once

#include <Base/Types.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 전신 솔버가 보는 목표 하나다(UE FIKRigFBIKGoalSettings).
ROCKS_STRUCT()
struct FullBodyIkGoal {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Goal") Name goal;
    // 이 목표의 사슬이 되는 본의 수다. 사슬은 끌기, 선호 각도, subIterations가 쓴다. 0이면 몸이
    // 갈라지는 곳이나 다른 목표의 본까지다. 0이 아니어도 그곳을 넘지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Goal", Min = 0) int32 chainDepth = 0;
    // 목표가 끄는 힘이다(0–1). 0이면 끌지 않지만 사이의 본은 다른 목표가 끄는 것을 조금 버틴다.
    ROCKS_PROPERTY(Edit, Category = "Goal", Min = 0, Max = 1) float strengthAlpha = 1.0f;
    // 풀기 전에 사슬 전체를 목표 쪽으로 돌려 두는 정도다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Goal", Min = 0, Max = 1) float pullChainAlpha = 1.0f;
    // 목표의 본을 목표의 회전에 맞추는 정도다(0–1). 0이면 푼 대로 둔다.
    ROCKS_PROPERTY(Edit, Category = "Goal", Min = 0, Max = 1) float pinRotation = 1.0f;
};

} // namespace rocks
