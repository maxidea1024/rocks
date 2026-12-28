#pragma once

#include <IkRig/FullBodyIkLimitMode.h>
#include <Meta/Annotations.h>

namespace rocks {

// 전신 솔버의 관절 하나가 한 축으로 돌 수 있는 범위다(도). 0도는 입력 pose의 각이다. 양수는 본의
// +X, −Y, +Z 축 둘레로 Quatd::FromUnitAxisAngle의 양수만큼 돈 것이다(Y만 반대인 것은 UE와 같다).
ROCKS_STRUCT()
struct FullBodyIkLimit {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Limit") FullBodyIkLimitMode mode = FullBodyIkLimitMode::Free;
    // −180–0이다. 범위의 폭이 2도보다 좁으면 Locked로 다룬다.
    ROCKS_PROPERTY(Edit, Category = "Limit", Min = -180, Max = 0, Units = "Degrees",
                   EnableIf = "mode == FullBodyIkLimitMode::Limited")
    float minimum = 0.0f;
    // 0–180이다.
    ROCKS_PROPERTY(Edit, Category = "Limit", Min = 0, Max = 180, Units = "Degrees",
                   EnableIf = "mode == FullBodyIkLimitMode::Limited")
    float maximum = 0.0f;
};

} // namespace rocks
