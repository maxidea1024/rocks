#pragma once

#include <ControlRigAnimation/ControlRigLinkState.h>
#include <Core/Text/Name.h>
#include <Core/Text/String.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;
struct ControlRigLink;
struct ControlRigMeshLink;

namespace detail {

// 잇기가 가리키는 컴포넌트를 찾는 데 쓰는 세 칸이다(Docs/Design/ControlRig 12.2절).
struct ControlRigLinkTarget {
    bool usesOtherActor = false;
    ObjectHandle actor;
    Name componentName;

    friend bool operator==(const ControlRigLinkTarget& left,
                           const ControlRigLinkTarget& right) noexcept {
        return left.usesOtherActor == right.usesOtherActor &&
               (!left.usesOtherActor || left.actor == right.actor) &&
               left.componentName == right.componentName;
    }
};

ControlRigLinkTarget TargetOf(const ControlRigLink& link) noexcept;
ControlRigLinkTarget TargetOf(const ControlRigMeshLink& link) noexcept;

// 등록했고 지우는 중이 아닌 SceneComponent인지다.
bool IsUsableScene(World& world, ObjectHandle component) noexcept;

// component가 이미 쓸 수 있는 것이면 그대로 두고, 아니면 다시 찾는다. self는 rig의 컴포넌트다.
// Linked가 아니면 component는 null이거나(없다) self다(OwnComponent). text는 작업 버퍼다. 할당은
// text가 커질 때만 한다.
ControlRigLinkState FindLinkTarget(World& world, ObjectHandle self,
                                   const ControlRigLinkTarget& target, String& text,
                                   ObjectHandle& component) noexcept;

} // namespace detail
} // namespace rocks
