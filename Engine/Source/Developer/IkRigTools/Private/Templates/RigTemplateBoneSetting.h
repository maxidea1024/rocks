#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 자동 IK가 전신 솔버의 본 하나에 줄 값이다. 뜻은 FullBodyIkBone과 같다.
struct RigTemplateBoneSetting {
    StringView bone;
    float rotationStiffness = 0.0f;
    float positionStiffness = 0.0f;
    // 모두 0이면 선호 각도를 쓰지 않는다.
    Vec3 preferredAngles = Vec3::Zero();
    // 풀지 않고 부모를 따라가게 한다.
    bool isExcluded = false;
};

} // namespace rocks
