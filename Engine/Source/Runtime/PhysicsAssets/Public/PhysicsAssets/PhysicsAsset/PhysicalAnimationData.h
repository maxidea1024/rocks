#pragma once

#include <Core/Text/Name.h>
#include <Meta/Annotations.h>

namespace rocks {

// physical animation 구동 값이다(UE FPhysicalAnimationData — PhysicalAnimationComponent.h:17–66,
// 기본값은 UE 생성자). physical animation 컴포넌트(CM14)가 body를 애니메이션 쪽으로 끄는 drive에
// 쓴다. 세기·힘 한도는 0 이상이다(0 = 끔). physics asset의 body 프로필이 이 값을 담는다.
//
// 사용 예:
//   PhysicalAnimationData data;
//   data.orientationStrength = 1000.0f;
//   data.angularVelocityStrength = 100.0f;
ROCKS_STRUCT()
struct PhysicalAnimationData {
    ROCKS_GENERATED_BODY()

    // 구동할 body 이름이다(UE BodyName — 컴포넌트 API가 채운다).
    ROCKS_PROPERTY() Name bodyName;
    // 목표가 부모 body 기준(참)인지 월드 기준(거짓)인지다.
    ROCKS_PROPERTY(Edit, Category = "Physical Animation",
                   Help = "Whether the drive targets are in local space or world space.")
    bool isLocalSimulation = true;
    ROCKS_PROPERTY(Edit, Category = "Physical Animation", Min = 0,
                   Help = "Strength used to correct orientation error.")
    float orientationStrength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Physical Animation", Min = 0,
                   Help = "Strength used to correct angular velocity error.")
    float angularVelocityStrength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Physical Animation", Min = 0,
                   Help = "Strength used to correct linear position error. World space only.")
    float positionStrength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Physical Animation", Min = 0,
                   Help = "Strength used to correct linear velocity error. World space only.")
    float velocityStrength = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Physical Animation", Min = 0,
                   Help = "Max force used to correct linear errors.")
    float maxLinearForce = 0.0f;
    ROCKS_PROPERTY(Edit, Category = "Physical Animation", Min = 0,
                   Help = "Max force used to correct angular errors.")
    float maxAngularForce = 0.0f;
};

} // namespace rocks
