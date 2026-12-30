#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PoseRetarget/RootHeightSource.h>
#include <PoseRetarget/RootMotionSource.h>

namespace rocks {

// 대상의 루트 본을 정하는 step의 설정이다(Docs/Design/PoseRetarget 4.4절 — UE
// FIKRetargetRootMotionOpSettings). 골반과 사슬은 제자리에 남으므로 보통 목록의 마지막에 둔다.
//
//   RootMotionStepSettings settings;
//   settings.motion = RootMotionSource::FollowTargetPelvis; // 루트가 멈춰 있는 클립에서 만든다
//   settings.height = RootHeightSource::Ground;
ROCKS_STRUCT()
struct RootMotionStepSettings {
    ROCKS_GENERATED_BODY()

    // 비우면 rig의 루트와 골반이다.
    ROCKS_PROPERTY(Edit, Category = "Bones") Name sourceRoot;
    ROCKS_PROPERTY(Edit, Category = "Bones") Name targetRoot;
    ROCKS_PROPERTY(Edit, Category = "Bones") Name targetPelvis;

    ROCKS_PROPERTY(Edit, Category = "Root")
    RootMotionSource motion = RootMotionSource::CopySourceRoot;
    ROCKS_PROPERTY(Edit, Category = "Root") RootHeightSource height = RootHeightSource::CopySource;
    // 골반이 돈 만큼 루트도 돌린다.
    ROCKS_PROPERTY(Edit, Category = "Root",
                   EnableIf = "motion == RootMotionSource::FollowTargetPelvis")
    bool turnsWithPelvis = false;
    // 리타깃 pose에서 골반과 루트가 떨어진 거리를 지킨다. 거짓이면 골반의 자리다.
    ROCKS_PROPERTY(Edit, Category = "Root",
                   EnableIf = "motion == RootMotionSource::FollowTargetPelvis")
    bool keepsPelvisOffset = true;
    // 골반과 사슬에 들지 않은 본(IK 본, 카메라 본)을 루트와 함께 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Root") bool movesOtherChildren = true;

    // 메시의 원점을 중심으로 돌린 뒤 옮긴다.
    ROCKS_PROPERTY(Edit, Category = "Offset", Units = "Centimeters")
    Vec3 globalOffset = Vec3::Zero();
    ROCKS_PROPERTY(Edit, Category = "Offset") Quatd globalRotationOffset = Quatd::Identity();
};

} // namespace rocks
