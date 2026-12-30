#include <Base/Compiler.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <World/SceneComponent.generated.h>

namespace rocks {

LevelMeshBatchActor::LevelMeshBatchActor(Allocator& allocator) noexcept
    : Actor(allocator)
#if ROCKS_WITH_EDITOR_DATA
      ,
      sourceLevel(allocator)
#endif
{
}

LevelMeshBatchActor::~LevelMeshBatchActor() noexcept = default;

Result<void>
LevelMeshBatchActor::InitSubobjectDefaults(SubobjectDefaultsContext& context) noexcept {
    return context.With(&LevelMeshBatchActor::sceneRoot, [](SceneComponent& root) noexcept {
        root.SetMobility(ComponentMobility::Static);
        return Result<void>::Success();
    });
}

} // namespace rocks
