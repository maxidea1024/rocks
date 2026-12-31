#pragma once

#include <ControlRigAnimation/ControlRigLinkDirection.h>
#include <ControlRigAnimation/ControlRigLinkSpace.h>
#include <Core/Text/Name.h>
#include <Meta/Annotations.h>
#include <Object/ObjectRefs.h>
#include <World/Actor.h>

namespace rocks {

// 스켈레탈 메시와 rig에 이름이 같은 본과 커브를 모두 잇는다(Docs/Design/ControlRig 12.2절, UE
// AddMappedCompleteSkeletalMesh). 가상 본도 든다. 이름이 다른 본은 ControlRigLink로 적는다. 같은
// 본을 ControlRigLink로도 이으면 그것을 쓴다.
//
// 사용 예(rig가 캐릭터 메시의 자세를 정한다):
//   ControlRigMeshLink link;
//   link.componentName = names.body;
//   (void)rig.AddMeshLink(link);
ROCKS_STRUCT()
struct ControlRigMeshLink {
    ROCKS_GENERATED_BODY()

    // 거짓이면 이 컴포넌트의 Actor에서 찾는다. 참인데 actor가 없으면 올 때까지 기다린다.
    ROCKS_PROPERTY(Edit, Category = "Target", DisplayName = "Use Other Actor",
                   Help = "Looks for the mesh on another actor.")
    bool usesOtherActor = false;
    ROCKS_PROPERTY(Edit, Category = "Target", EnableIf = "usesOtherActor",
                   Help = "Actor that owns the mesh.")
    WeakObjectRef<Actor> actor;
    // Actor 안의 스켈레탈 메시 컴포넌트의 이름이다. 다른 Actor면 비울 수 있고, 그때는 루트다.
    ROCKS_PROPERTY(Edit, Category = "Target",
                   Help = "Name of the skeletal mesh component; empty means the root of the "
                          "other actor.")
    Name componentName;
    ROCKS_PROPERTY(Edit, Category = "Link",
                   Help = "Input moves the rig with the mesh; Output poses the mesh with the rig.")
    ControlRigLinkDirection direction = ControlRigLinkDirection::Output;
    // Component면 본의 메시 기준 자리가 요소의 rig 기준 자리와 같다. World면 세계의 같은 곳이다.
    ROCKS_PROPERTY(Edit, Category = "Link",
                   Help = "World keeps both at the same place; Component copies the transform "
                          "relative to the mesh.")
    ControlRigLinkSpace space = ControlRigLinkSpace::Component;
    ROCKS_PROPERTY(Edit, Category = "Link", DisplayName = "Link Curves",
                   Help = "Also links the curves that have the same name.")
    bool linksCurves = true;
};

} // namespace rocks
