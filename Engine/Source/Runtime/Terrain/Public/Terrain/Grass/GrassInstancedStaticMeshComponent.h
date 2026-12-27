#pragma once

#include <Meta/Annotations.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks {

// 지형 grass의 한 구역을 그리는 인스턴스 컴포넌트다(Docs/Design/Terrain 6.8.4절 — UE
// UGrassInstancedStaticMeshComponent). TerrainGrassSystem이 만들어 TerrainGrassActor에 넣고
// 지운다. 저장하지 않는다. 충돌과 내비게이션에 들어가지 않는다. 직접 만들거나 고치지 않는다.
//
// 인스턴스 컴포넌트 가운데 grass만 고를 때 이 타입으로 찾는다. 예:
//   (void)world.With<GrassInstancedStaticMeshComponent>(
//       component, [&](GrassInstancedStaticMeshComponent& grass) noexcept {
//           count += grass.GetInstanceCount();
//       });
//
// 스레드: World의 게임 스레드 전용이다.
ROCKS_CLASS(DisplayName = "Grass Instanced Static Mesh", HiddenInPicker)
class ROCKS_TERRAIN_API GrassInstancedStaticMeshComponent final
    : public InstancedStaticMeshComponent {
    ROCKS_GENERATED_BODY()

public:
    explicit GrassInstancedStaticMeshComponent(Allocator& allocator) noexcept;
};

} // namespace rocks
