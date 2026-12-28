#pragma once

#include <ControlRigAnimation/ControlRigLinkDirection.h>
#include <ControlRigAnimation/ControlRigLinkSpace.h>
#include <Core/Memory/Allocator.h>
#include <Core/Text/String.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// Sparks가 ControlRigComponent에 주는 메시 잇기다(Docs/Design/ControlRig 12.6절).
// ControlRigMeshLink와 같고 이름만 문자열이다.
//
// 사용 예(Sparks — rig가 캐릭터 메시의 자세를 정한다):
//   _ = rig.AddMeshLink(ControlRigScriptMeshLink(ComponentName: "Body"));
ROCKS_STRUCT(ScriptType)
struct ControlRigScriptMeshLink {
    ROCKS_GENERATED_BODY()

    explicit ControlRigScriptMeshLink(Allocator& allocator) noexcept : componentName(allocator) {
    }

    // null이면 이 컴포넌트의 Actor다. Sparks의 Actor는 예약된 이름이라 OtherActor로 보인다.
    ROCKS_PROPERTY(Transient, ScriptWritable, ScriptName = "OtherActor")
    WeakObjectRef<Actor> actor;
    ROCKS_PROPERTY(Transient, ScriptWritable) String componentName;
    ROCKS_PROPERTY(Transient, ScriptWritable)
    ControlRigLinkDirection direction = ControlRigLinkDirection::Output;
    ROCKS_PROPERTY(Transient, ScriptWritable)
    ControlRigLinkSpace space = ControlRigLinkSpace::Component;
    ROCKS_PROPERTY(Transient, ScriptWritable) bool linksCurves = true;
};

} // namespace rocks
