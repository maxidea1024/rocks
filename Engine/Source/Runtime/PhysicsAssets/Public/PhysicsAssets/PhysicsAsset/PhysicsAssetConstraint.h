#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <PhysicsAssets/PhysicsAsset/ConstraintProfile.h>
#include <PhysicsAssets/PhysicsAsset/ConstraintProfileValues.h>

namespace rocks {

// physics asset의 뼈 사이 constraint 하나다(UE UPhysicsConstraintTemplate·FConstraintInstance —
// Docs/Design/PhysicsModule 9.3절). frame은 각 뼈 공간이고 scale 1이다(UE Pos·PriAxis·SecAxis —
// 컴포넌트가 뼈 scale을 위치·한계에 곱해 장면에 넘긴다). 두 뼈 가운데 메시에 없는 뼈가 있거나
// body가 없으면 그 constraint는 만들지 않는다(UE와 같다).
//
// 사용 예:
//   PhysicsAssetConstraint joint(allocator);
//   joint.jointName = spine;
//   joint.childBone = spine;
//   joint.parentBone = pelvis;
//   joint.defaults.limits.swing1 = ConstraintMotion::Limited;
ROCKS_STRUCT()
struct PhysicsAssetConstraint {
    ROCKS_GENERATED_BODY()

    explicit PhysicsAssetConstraint(Allocator& allocator) noexcept : profiles(allocator) {
    }

    // constraint 이름이다(UE JointName — 보통 자식 뼈 이름, 에셋 안에서 하나).
    ROCKS_PROPERTY(Edit, Category = "Constraint") Name jointName;
    // 자식 뼈다(UE ConstraintBone1).
    ROCKS_PROPERTY(Edit, Category = "Constraint") Name childBone;
    // 부모 뼈다(UE ConstraintBone2).
    ROCKS_PROPERTY(Edit, Category = "Constraint") Name parentBone;
    // 자식 뼈 공간 frame이다(UE Pos1·PriAxis1·SecAxis1 — cm, scale 1).
    ROCKS_PROPERTY(Edit, Category = "Constraint") Transform childFrame;
    // 부모 뼈 공간 frame이다(UE Pos2·PriAxis2·SecAxis2).
    ROCKS_PROPERTY(Edit, Category = "Constraint") Transform parentFrame;
    // 기본 값이다(UE DefaultInstance의 프로필 값).
    ROCKS_PROPERTY(Edit, Category = "Constraint") ConstraintProfileValues defaults;
    // 이름 붙은 값이다(UE ProfileHandles — 같은 이름 두 번 불가).
    ROCKS_PROPERTY(Edit, Category = "Constraint") Array<ConstraintProfile> profiles;
    // 선형 한계에 컴포넌트 scale(가장 작은 축 절대값)을 곱할지다(UE FConstraintInstance::
    // bScaleLinearLimits — 9.9.11절). 프로필 값이 아니라 constraint 칸이라 프로필을 바꿔도
    // 그대로다.
    ROCKS_PROPERTY(Edit, Category = "Constraint") bool scaleLinearLimits = true;
};

} // namespace rocks
