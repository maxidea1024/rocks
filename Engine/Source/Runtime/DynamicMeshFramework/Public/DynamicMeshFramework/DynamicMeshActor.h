#pragma once

#include <DynamicMeshFramework/DynamicMeshComponent.h>
#include <Meta/Annotations.h>
#include <Object/SubobjectDefaultsContext.h>
#include <World/Actor.h>

namespace rocks {

// 편집할 수 있는 메시를 놓는 Actor다(UE ADynamicMeshActor — Docs/Design/DynamicMesh 6.6절). 뿌리가
// DynamicMeshComponent다. 움직일 수 있고(Movable), 모든 것과 부딪치며(profile "BlockAll"), 겹침
// 이벤트는 내지 않는다. 처음 메시는 비어 있고, 삼각형이나 단순 형상을 충돌에 넣기 전에는 아무것도
// 맞지 않는다.
//
// 사용 예(깎을 수 있는 정육면체를 놓는다):
//   auto rock = world.SpawnActor<DynamicMeshActor>(SpawnParams::At(place));
//   world.With<DynamicMeshActor>(rock.Value(), [&](DynamicMeshActor& actor) noexcept {
//       component = actor.DynamicMeshComponentHandle();
//   });
//   world.With<DynamicMeshComponent>(component, [](DynamicMeshComponent& mesh) noexcept {
//       mesh.SetComplexAsSimpleCollision(true);
//       return mesh.ResetMeshToCube();
//   });
//
// UE의 계산용 메시 풀(GetComputeMeshPool)은 없다. 여기서는 메시가 GC 객체가 아니라 값이라, 계산할
// 메시를 지역 변수로 둔다(DMD37).
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Dynamic Mesh Actor")
class ROCKS_DYNAMICMESHFRAMEWORK_API DynamicMeshActor : public Actor {
    ROCKS_GENERATED_BODY()

public:
    explicit DynamicMeshActor(Allocator& allocator) noexcept : Actor(allocator) {
    }

    // 뿌리 컴포넌트다(UE GetDynamicMeshComponent). 파괴되면 null이다.
    ObjectHandle DynamicMeshComponentHandle() const noexcept {
        return dynamicMeshComponent.Handle();
    }

    static Result<void> InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept;

protected:
    ROCKS_PROPERTY(Subobject, Root) ObjectRef<DynamicMeshComponent> dynamicMeshComponent;
};

} // namespace rocks
