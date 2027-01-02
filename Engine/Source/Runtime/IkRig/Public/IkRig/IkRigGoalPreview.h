#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <IkRig/IkRigGoalPreviewMode.h>
#include <Meta/Annotations.h>

namespace rocks {

// 편집기가 rig를 시험할 때 목표에 주는 값과 목표를 그리는 모양이다(Docs/Design/IkRig 6.3절). 게임은
// 쓰지 않는다.
ROCKS_STRUCT()
struct IkRigGoalPreview {
    ROCKS_GENERATED_BODY()

    // 기준 자세의 본에서 벗어난 만큼이다. 메시의 축으로 적는다. 0과 항등이면 본의 자리다.
    ROCKS_PROPERTY(Edit, Category = "Goal") Vec3d positionOffset = Vec3d::Zero();
    // 본의 회전에 앞에서 곱한다. 크기가 1이어야 한다.
    ROCKS_PROPERTY(Edit, Category = "Goal") Quatd rotationOffset = Quatd::Identity();
    // 입력 자세와 섞는 정도다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Goal", Min = 0, Max = 1) float positionAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Goal", Min = 0, Max = 1) float rotationAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Goal")
    IkRigGoalPreviewMode mode = IkRigGoalPreviewMode::Additive;
    // 에셋의 IkRigPreviewSettings::goalSize와 goalThickness에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Viewport Goal Settings", Min = 0)
    float sizeMultiplier = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "Viewport Goal Settings", Min = 0)
    float thicknessMultiplier = 0.7f;
};

} // namespace rocks
