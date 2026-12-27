#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 사슬 하나의 목표를 다시 만드는 설정이다(Docs/Design/PoseRetarget 4.2절 — UE
// FRetargetIKChainSettings).
ROCKS_STRUCT()
struct ChainGoalSettings {
    ROCKS_GENERATED_BODY()

    // 대상 사슬의 이름이다.
    ROCKS_PROPERTY(Edit, Category = "Chain") Name chain;
    // 거짓이면 이 사슬의 목표를 건드리지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Chain", DisplayName = "Enabled") bool isEnabled = true;

    // 원본 끝 본의 자리와 회전으로 섞는다(0–1). 아래 둘과 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1)
    float blendToSource = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1,
                   EnableIf = "blendToSource != 0")
    float blendToSourceTranslation = 1.0f;
    // 두 뼈대에서 끝 본의 축이 같을 때만 쓴다. 리타깃 pose의 차이를 고치지 않는다.
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1,
                   EnableIf = "blendToSource != 0")
    float blendToSourceRotation = 0.0f;
    // 위치를 섞는 정도에 축마다 곱한다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", Min = 0, Max = 1,
                   EnableIf = "blendToSource != 0")
    Vec3 blendToSourceWeights = Vec3::One();
    // 골반을 설정으로 옮긴 만큼 원본의 자리도 옮긴다. 골반 step의 affectIk가 정한 만큼이다.
    ROCKS_PROPERTY(Edit, Category = "Blend To Source", EnableIf = "blendToSource != 0")
    bool appliesPelvisOffset = false;

    // 메시의 축으로 더 옮긴다(cm).
    ROCKS_PROPERTY(Edit, Category = "Offset", Units = "Centimeters") Vec3 offset = Vec3::Zero();
    // 목표의 축으로 더 옮긴다(cm).
    ROCKS_PROPERTY(Edit, Category = "Offset", Units = "Centimeters")
    Vec3 localOffset = Vec3::Zero();
    // 목표의 축으로 더 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Offset") Quatd rotationOffset = Quatd::Identity();

    // 높이에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0) float scaleVertical = 1.0f;
    // 사슬의 시작에서 목표까지의 거리에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Scale", Min = 0, Max = 5) float extension = 1.0f;
};

} // namespace rocks
