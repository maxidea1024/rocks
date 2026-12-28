#include <TerrainTools/Cook/TerrainGrassTypeCook.h>

#include <AssetDatabase/AssetIndex.h>
#include <Core/Error.h>
#include <TargetProfiles/TargetProfile.h>
#include <Terrain/Grass/TerrainGrassType.generated.h>

namespace rocks {

CookDependencyRule TerrainGrassTypeCookProcessor::ClassifyCookDependency(
    const AssetIndexEntry&, const TargetProfile& profile,
    const PackageDependencyEntry& dependency) const noexcept {
    return dependency.kind == PackageDependencyKind::Soft && !profile.graphicsBackends.IsEmpty()
               ? CookDependencyRule::Follow
               : CookDependencyRule::Default;
}

Result<void> TerrainGrassTypeCookProcessor::Cook(CookContext& context) const noexcept {
    return WriteCookedPackage(context, 0);
}

Result<void> RegisterTerrainGrassTypeCookProcessor(void* state,
                                                   CookProcessorTable& table) noexcept {
    if (state == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return table.Register(GeneratedType<TerrainGrassType>::Id(),
                          *static_cast<const TerrainGrassTypeCookProcessor*>(state));
}

} // namespace rocks
