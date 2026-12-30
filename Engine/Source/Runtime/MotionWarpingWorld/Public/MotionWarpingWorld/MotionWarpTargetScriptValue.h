#pragma once

#include <Core/Math/Rotator.h>
#include <Core/Math/Vector3.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <MotionWarping/MotionWarpTargetMode.h>
#include <MotionWarpingWorld/MotionWarpOffsetSpace.h>
#include <Object/ObjectRefs.h>
#include <World/SceneComponent.h>

namespace rocks {

// Sparks가 MotionWarpingComponent에 주는 목표다(Docs/Design/MotionWarping 4.3절). C++의
// MotionWarpTarget과 같고, Sparks에는 Name이 없어 이름만 문자열이다. 이름은 대소문자를 가리지
// 않는다.
//
// 사용 예(Sparks — 담 위에 선다):
//   var ledge = MotionWarpTarget(Name: "Ledge");
//   ledge.Location = wall.TopLocation();
//   ledge.Rotation = wall.FacingRotation();
//   _ = warping.SetTarget(ledge);
ROCKS_STRUCT(ScriptType, Name = "MotionWarpTarget")
struct MotionWarpTargetScriptValue {
    ROCKS_GENERATED_BODY()

    explicit MotionWarpTargetScriptValue(Allocator& allocator) noexcept
        : name(allocator), bone(allocator) {
    }

    ROCKS_PROPERTY(Transient, ScriptWritable) String name;
    ROCKS_PROPERTY(Transient, ScriptWritable) Vec3d location = Vec3d::Zero();
    ROCKS_PROPERTY(Transient, ScriptWritable) Rotator<double> rotation;
    ROCKS_PROPERTY(Transient, ScriptWritable)
    MotionWarpTargetMode mode = MotionWarpTargetMode::Warp;
    // 비어 있지 않으면 이 컴포넌트의 자리를 쓴다. location과 rotation은 보지 않는다.
    // Sparks의 Component는 예약된 이름이라 TargetComponent로 보인다.
    ROCKS_PROPERTY(Transient, ScriptWritable, ScriptName = "TargetComponent")
    WeakObjectRef<SceneComponent> component;
    ROCKS_PROPERTY(Transient, ScriptWritable) String bone;
    ROCKS_PROPERTY(Transient, ScriptWritable) bool follows = false;
    ROCKS_PROPERTY(Transient, ScriptWritable)
    MotionWarpOffsetSpace offsetSpace = MotionWarpOffsetSpace::Target;
    ROCKS_PROPERTY(Transient, ScriptWritable) Vec3d locationOffset = Vec3d::Zero();
    ROCKS_PROPERTY(Transient, ScriptWritable) Rotator<double> rotationOffset;
};

} // namespace rocks
