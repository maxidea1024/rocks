#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// 골반을 옮기는 step의 설정이다(Docs/Design/PoseRetarget 3.1절 — UE
// FIKRetargetPelvisMotionOpSettings).
ROCKS_STRUCT()
struct PelvisRetargetSettings {
    ROCKS_GENERATED_BODY()

    // 비우면 rig의 골반이다.
    ROCKS_PROPERTY(Edit, Category = "Pelvis") Name sourceBone;
    ROCKS_PROPERTY(Edit, Category = "Pelvis") Name targetBone;

    // 0이면 키 비율로 줄인 움직임, 1이면 원본이 움직인 거리 그대로다. 축마다 적는다. 키가 작은
    // 캐릭터의 위아래 흔들림을 살리려면 Z만 올린다.
    ROCKS_PROPERTY(Edit, Category = "Pelvis", Min = 0) Vec3 blendToAbsolute = Vec3::Zero();

    // 0이면 리타깃 pose의 회전이다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Rotation", Min = 0, Max = 1) float rotationAlpha = 1.0f;
    // 본의 축으로 더 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Rotation") Quatd localRotationOffset = Quatd::Identity();
    // 메시의 축으로 더 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Rotation") Quatd globalRotationOffset = Quatd::Identity();

    // 0이면 리타깃 pose의 자리다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Translation", Min = 0, Max = 1) float translationAlpha = 1.0f;
    // 본의 축으로 더 옮긴다(cm).
    ROCKS_PROPERTY(Edit, Category = "Translation", Units = "Centimeters")
    Vec3 localOffset = Vec3::Zero();
    // 메시의 축으로 더 옮긴다(cm).
    ROCKS_PROPERTY(Edit, Category = "Translation", Units = "Centimeters")
    Vec3 globalOffset = Vec3::Zero();
    // 리타깃 pose에서 벗어난 수평 거리에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Translation") float scaleHorizontal = 1.0f;
    // 바닥에서 잰 높이에 곱한다.
    ROCKS_PROPERTY(Edit, Category = "Translation") float scaleVertical = 1.0f;
    // 원본의 골반이 있는 자리로 섞는다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Translation", Min = 0, Max = 1) float blendToSource = 0.0f;
    // blendToSource에 축마다 곱한다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Translation", Min = 0, Max = 1)
    Vec3 blendToSourceWeights = Vec3::One();

    // 앉거나 엎드릴 때 가랑이의 높이를 비율로 맞춘다(0–1).
    ROCKS_PROPERTY(Edit, Category = "Floor Constraint", Min = 0, Max = 1)
    float floorConstraintWeight = 0.0f;
    // 골반 본에서 가랑이까지 내려가는 거리다(cm, 양수).
    ROCKS_PROPERTY(Edit, Category = "Floor Constraint", Units = "Centimeters",
                   EnableIf = "floorConstraintWeight != 0")
    float sourceCrotchOffset = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Floor Constraint", Units = "Centimeters",
                   EnableIf = "floorConstraintWeight != 0")
    float targetCrotchOffset = 0.0f;
    // 바닥에서 멀수록 위의 맞추기를 줄인다.
    ROCKS_PROPERTY(Edit, Category = "Floor Constraint", EnableIf = "floorConstraintWeight != 0")
    bool usesGroundFalloff = false;
    // 맞추기가 시작되는 높이다. 이 위에서는 맞추지 않고, 바닥에 닿으면 다 맞춘다. 리타깃 pose의
    // 골반 높이에 대한 비율이다(0.1–1).
    ROCKS_PROPERTY(Edit, Category = "Floor Constraint", Min = 0.1, Max = 1,
                   EnableIf = "usesGroundFalloff")
    float groundFalloffPercent = 0.9f;

    // 이 step이 고친 만큼을 IK 목표도 따라가는 정도다(0–1).
    ROCKS_PROPERTY(Edit, Category = "IK", Min = 0, Max = 1, DisplayName = "Affect IK Horizontal")
    float affectIkHorizontal = 1.0f;
    ROCKS_PROPERTY(Edit, Category = "IK", Min = 0, Max = 1, DisplayName = "Affect IK Vertical")
    float affectIkVertical = 0.0f;
};

} // namespace rocks
