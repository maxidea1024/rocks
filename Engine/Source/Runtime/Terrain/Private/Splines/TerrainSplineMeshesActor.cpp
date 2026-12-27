// 지형 spline의 메시를 담는 Actor(Docs/Design/Terrain 8.13.5절).
#include <Base/Compiler.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.generated.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks {

#if ROCKS_WITH_EDITOR_DATA
TerrainSplineMeshesActor::TerrainSplineMeshesActor(Allocator& allocator) noexcept
    : Actor(allocator), meshes(allocator) {
}
#else
TerrainSplineMeshesActor::TerrainSplineMeshesActor(Allocator& allocator) noexcept
    : Actor(allocator) {
}
#endif

Result<void>
TerrainSplineMeshesActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&TerrainSplineMeshesActor::sceneRoot, [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

#if ROCKS_WITH_EDITOR_DATA
ObjectHandle TerrainSplineMeshesActor::PickTarget() const noexcept {
    const auto* subsystem = HasWorld() ? GetWorld().GetSubsystem<TerrainWorldSubsystem>() : nullptr;
    const TerrainInfo* const info =
        subsystem != nullptr ? subsystem->FindInfo(terrainGuid) : nullptr;
    return info != nullptr && !info->Owner().IsNull() ? info->Owner() : Handle();
}

void TerrainSplineMeshesActor::OnFrameworkComponentsRegistered() noexcept {
    auto* subsystem = HasWorld() ? GetWorld().GetSubsystem<TerrainWorldSubsystem>() : nullptr;
    if (subsystem != nullptr) {
        subsystem->RegisterSplineMeshes(*this);
    }
}

void TerrainSplineMeshesActor::OnFrameworkComponentsUnregistering() noexcept {
    auto* subsystem = HasWorld() ? GetWorld().GetSubsystem<TerrainWorldSubsystem>() : nullptr;
    if (subsystem != nullptr) {
        subsystem->UnregisterSplineMeshes(*this);
    }
}
#endif

} // namespace rocks
