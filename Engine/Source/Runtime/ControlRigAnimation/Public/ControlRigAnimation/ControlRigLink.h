#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRigAnimation/ControlRigLinkDirection.h>
#include <ControlRigAnimation/ControlRigLinkSpace.h>
#include <Core/Math/Transform.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// rig의 요소 하나와 컴포넌트 하나를 잇는다(Docs/Design/ControlRig 12.2절, UE
// FControlRigComponentMappedElement).
//
// 사용 예(rig의 본 arm이 팔 메시를 움직인다):
//   ControlRigLink link;
//   link.componentName = names.armMesh;
//   link.element = names.arm;
//   link.direction = ControlRigLinkDirection::Output;
//   if (auto added = rig.AddLink(link); !added) { ... }
ROCKS_STRUCT()
struct ControlRigLink {
    ROCKS_GENERATED_BODY()

    // 거짓이면 이 컴포넌트의 Actor에서 찾는다. 참인데 actor가 없으면 올 때까지 기다린다.
    ROCKS_PROPERTY(Edit, Category = "Target", DisplayName = "Use Other Actor",
                   Help = "Looks for the component on another actor.")
    bool usesOtherActor = false;
    ROCKS_PROPERTY(Edit, Category = "Target", EnableIf = "usesOtherActor",
                   Help = "Actor that owns the component.")
    WeakObjectRef<Actor> actor;
    // Actor 안의 컴포넌트 이름이다. 다른 Actor면 비울 수 있고, 그때는 루트다.
    ROCKS_PROPERTY(Edit, Category = "Target",
                   Help = "Name of the component; empty means the root of the other actor.")
    Name componentName;
    // 스켈레탈 메시의 본이다. 비면 컴포넌트 자신이다. elementKind가 Curve면 메시의 커브 이름이고,
    // 비면 요소와 같은 이름이다. 본이나 커브를 출력으로 이으면 그 메시는 재생하던 것 대신 rig의
    // 자세를 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Target", DisplayName = "Bone or Curve",
                   Help = "Bone of a skeletal mesh, or its curve when the element is a curve; "
                          "empty means the component, or the curve named like the element.")
    Name bone;
    // 0 이상이면 인스턴스 메시의 그 번호다. 처음 이을 때의 인스턴스를 기억하므로, 다른 것을 지워
    // 번호가 밀려도 같은 것을 움직인다.
    ROCKS_PROPERTY(Edit, Category = "Target", Min = -1,
                   Help = "Index of an instance of an instanced mesh; -1 means the component.")
    int32 instance = -1;
    ROCKS_PROPERTY(Edit, Category = "Rig", Help = "Kind of the rig element.")
    RigElementKind elementKind = RigElementKind::Bone;
    ROCKS_PROPERTY(Edit, Category = "Rig", Help = "Name of the rig element.")
    Name element;
    ROCKS_PROPERTY(Edit, Category = "Link",
                   Help = "Input moves the element with the component; Output moves the component "
                          "with the element.")
    ControlRigLinkDirection direction = ControlRigLinkDirection::Output;
    ROCKS_PROPERTY(Edit, Category = "Link",
                   Help = "World keeps both at the same place; Component copies the relative "
                          "transform.")
    ControlRigLinkSpace space = ControlRigLinkSpace::World;
    // 움직이는 쪽의 축에서 잰다: 입력이면 요소 = offset × 컴포넌트, 출력이면 컴포넌트 = offset ×
    // 요소다. 크기도 옮기므로 크기가 2인 메시를 출력으로 이으면 offset의 크기도 2로 둔다.
    ROCKS_PROPERTY(Edit, Category = "Link",
                   Help = "Placed on the axes of the side that is followed.")
    Transform offset;
    // 0이면 잇지 않은 것과 같다. 1보다 작으면 이 잇기가 바꾸기 전의 자리와 섞는다. 0에서 1 밖의
    // 값은 끊어서 쓴다.
    ROCKS_PROPERTY(Edit, Category = "Link", Min = 0.0, Max = 1.0,
                   Help = "How much of the linked transform is used.")
    float weight = 1.0f;
};

} // namespace rocks
