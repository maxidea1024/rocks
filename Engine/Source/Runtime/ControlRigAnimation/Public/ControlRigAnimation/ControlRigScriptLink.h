#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRigAnimation/ControlRigLinkDirection.h>
#include <ControlRigAnimation/ControlRigLinkSpace.h>
#include <Core/Math/Transform.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// Sparks가 ControlRigComponent에 주는 잇기다(Docs/Design/ControlRig 12.6절). ControlRigLink와 같고,
// Sparks에는 Name이 없어 이름만 문자열이다. 이름은 대소문자를 가리지 않는다.
//
// 사용 예(Sparks — rig의 본 arm이 팔 메시를 움직인다):
//   _ = rig.AddLink(ControlRigScriptLink(ComponentName: "ArmMesh", Element: "arm"));
ROCKS_STRUCT(ScriptType)
struct ControlRigScriptLink {
    ROCKS_GENERATED_BODY()

    explicit ControlRigScriptLink(Allocator& allocator) noexcept
        : componentName(allocator), bone(allocator), element(allocator) {
    }

    // null이면 이 컴포넌트의 Actor다. Sparks의 Actor는 예약된 이름이라 OtherActor로 보인다.
    ROCKS_PROPERTY(Transient, ScriptWritable, ScriptName = "OtherActor")
    WeakObjectRef<Actor> actor;
    ROCKS_PROPERTY(Transient, ScriptWritable) String componentName;
    ROCKS_PROPERTY(Transient, ScriptWritable) String bone;
    ROCKS_PROPERTY(Transient, ScriptWritable) int32 instance = -1;
    ROCKS_PROPERTY(Transient, ScriptWritable) RigElementKind elementKind = RigElementKind::Bone;
    ROCKS_PROPERTY(Transient, ScriptWritable) String element;
    ROCKS_PROPERTY(Transient, ScriptWritable)
    ControlRigLinkDirection direction = ControlRigLinkDirection::Output;
    ROCKS_PROPERTY(Transient, ScriptWritable)
    ControlRigLinkSpace space = ControlRigLinkSpace::World;
    ROCKS_PROPERTY(Transient, ScriptWritable) Transform offset;
    ROCKS_PROPERTY(Transient, ScriptWritable) float weight = 1.0f;
};

} // namespace rocks
