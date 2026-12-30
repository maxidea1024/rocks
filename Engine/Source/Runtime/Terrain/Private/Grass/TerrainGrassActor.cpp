// 지형 grass를 담는 Actor와 인스턴스 컴포넌트(Docs/Design/Terrain 6.8.4절).
#include <Terrain/Grass/GrassInstancedStaticMeshComponent.generated.h>
#include <Terrain/Grass/GrassInstancedStaticMeshComponent.h>
#include <Terrain/Grass/TerrainGrassActor.generated.h>
#include <Terrain/Grass/TerrainGrassActor.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

GrassInstancedStaticMeshComponent::GrassInstancedStaticMeshComponent(Allocator& allocator) noexcept
    : InstancedStaticMeshComponent(allocator) {
}

TerrainGrassActor::TerrainGrassActor(Allocator& allocator) noexcept : Actor(allocator) {
}

Result<void> TerrainGrassActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&TerrainGrassActor::sceneRoot, [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

} // namespace rocks
