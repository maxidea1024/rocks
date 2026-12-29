#pragma once

#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <IkRig/FullBodyIkLimit.h>
#include <Meta/Annotations.h>

namespace rocks {

// 전신 솔버가 본 하나를 다루는 설정이다(UE FIKRigFBIKBoneSettings).
ROCKS_STRUCT()
struct FullBodyIkBone {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Bone") Name bone;
    // 되풀이하며 고칠 때와 사슬을 끌 때 도는 것과 옮겨지는 것을 버티는 정도다(0–1). 몸 전체를 먼저
    // 옮기는 것(PrePull), 벌어진 관절을 다시 붙이는 것, 자기 목표가 끄는 것, 선호 각도, 마지막에
    // 각도 제한을 맞추는 것은 버티지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Bone", Min = 0, Max = 1) float rotationStiffness = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Bone", Min = 0, Max = 1) float positionStiffness = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Bone") FullBodyIkLimit limitX;
    ROCKS_PROPERTY(Edit, Category = "Bone") FullBodyIkLimit limitY;
    ROCKS_PROPERTY(Edit, Category = "Bone") FullBodyIkLimit limitZ;
    // 사슬이 눌리면 이 각도 쪽으로 먼저 굽힌다. 무릎과 팔꿈치가 거꾸로 꺾이는 것을 막을 때 각도
    // 제한보다 먼저 써 본다.
    ROCKS_PROPERTY(Edit, Category = "Bone") bool usesPreferredAngles = false;
    // X, Y, Z 순서의 각도다(도). UE의 FRotator와 같이 roll, yaw, pitch의 부호를 쓴다. 그래서 X의
    // 양수는 limitX와 반대쪽이고, Y와 Z는 limitY, limitZ와 같은 쪽이다. 0인 축은 굽히지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Bone", Units = "Degrees", EnableIf = "usesPreferredAngles")
    Vec3 preferredAngles = Vec3::Zero();
};

} // namespace rocks
