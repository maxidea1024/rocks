#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <IkRig/FullBodyIkLimit.h>

namespace rocks {

// 전신 솔버가 본 하나를 다루는 설정이다(UE FIKRigFBIKBoneSettings).
struct FullBodyIkBone {
    Name bone;
    // 도는 것과 옮겨지는 것을 버티는 정도다(0–1). 1이면 돌지 않거나 옮겨지지 않는다.
    float rotationStiffness = 0.0f;
    float positionStiffness = 0.0f;
    FullBodyIkLimit limitX;
    FullBodyIkLimit limitY;
    FullBodyIkLimit limitZ;
    // 사슬이 눌리면 이 각도 쪽으로 먼저 굽힌다. 무릎과 팔꿈치가 거꾸로 꺾이는 것을 막을 때 각도
    // 제한보다 먼저 써 본다.
    bool usesPreferredAngles = false;
    // X, Y, Z 순서의 각도다(도). 0인 축은 굽히지 않는다.
    Vec3 preferredAngles = Vec3::Zero();
};

} // namespace rocks
