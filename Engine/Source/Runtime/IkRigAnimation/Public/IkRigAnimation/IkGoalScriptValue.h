#pragma once

#include <Core/Math/Quaternion.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <IkRig/IkGoalSpace.h>
#include <Meta/Annotations.h>

namespace rocks {

// Sparks가 IkRigComponent에 주는 목표다(Docs/Design/IkRig 5.3절). C++의 IkGoal과 같고, Sparks에는
// Name이 없어 이름만 문자열이다. 이름은 대소문자를 가리지 않는다.
//
// 사용 예(Sparks — 왼손을 손잡이에 둔다):
//   var hand = IkGoal(Name: "LeftHand");
//   hand.PositionSpace = IkGoalSpace.World;
//   hand.Position = handle.WorldLocation();
//   hand.RotationAlpha = 0.0;   // 손의 회전은 애니메이션 그대로
//   _ = rig.SetGoal(hand);
ROCKS_STRUCT(ScriptType, Name = "IkGoal")
struct IkGoalScriptValue {
    ROCKS_GENERATED_BODY()

    explicit IkGoalScriptValue(Allocator& allocator) noexcept
        : name(allocator), sourceBone(allocator) {
    }

    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal") String name;
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal") Vec3d position = Vec3d::Zero();
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal") Quatd rotation;
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal")
    IkGoalSpace positionSpace = IkGoalSpace::Component;
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal")
    IkGoalSpace rotationSpace = IkGoalSpace::Component;
    // 입력 pose의 본에서 목표까지 가는 비율이다(0–1).
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal") float positionAlpha = 1.0f;
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal") float rotationAlpha = 1.0f;
    // 비어 있지 않으면 입력 pose에서 이 본의 위치와 회전이 목표다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal") String sourceBone;
    // 거짓이면 이 목표가 없는 것처럼 푼다.
    ROCKS_PROPERTY(Edit, ScriptWritable, Category = "Goal") bool isEnabled = true;
};

} // namespace rocks
