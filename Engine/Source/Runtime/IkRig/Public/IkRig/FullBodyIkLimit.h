#pragma once

#include <IkRig/FullBodyIkLimitMode.h>

namespace rocks {

// 전신 솔버의 관절 하나가 한 축으로 돌 수 있는 범위다(도). 0도는 입력 pose의 각이다. Y는 UE와 같이
// 본의 −Y 축으로 잰다.
struct FullBodyIkLimit {
    FullBodyIkLimitMode mode = FullBodyIkLimitMode::Free;
    // −180–0이다. 범위의 폭이 2도보다 좁으면 Locked로 다룬다.
    float minimum = 0.0f;
    // 0–180이다.
    float maximum = 0.0f;
};

} // namespace rocks
