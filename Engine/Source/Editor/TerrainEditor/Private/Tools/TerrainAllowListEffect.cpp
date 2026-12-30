// component의 허용 목록을 고치는 붓(Docs/Design/Terrain 8.10.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainAllowListEffect.h"
#include "TerrainToolTable.h"
#include "TerrainToolTarget.h"

#include <Core/Error.h>
#include <TerrainTools/World/TerrainLayerAllowList.h>
#include <TerrainTools/World/TerrainPaintValues.h>

namespace rocks {

TerrainAllowListEffect::TerrainAllowListEffect(TerrainToolTarget& target, const AssetId& layerInfo,
                                               bool isAllowed) noexcept
    : target_(target), terrainGuid_(target.TerrainGuid()), layerGuid_(target.EditLayer()),
      layerInfo_(layerInfo), isAllowed_(isAllowed),
      stroke_(TerrainPaintTool::Paint, target.TerrainGuid(), target.EditLayer(), layerInfo) {
}

StringView TerrainAllowListEffect::Title() const noexcept {
    return TerrainPaintTitle(TerrainPaintTool::Paint);
}

Result<void> TerrainAllowListEffect::Apply(const TerrainBrushInput& input,
                                           TerrainChangeSink& sink) noexcept {
    World& world = target_.GetWorld();
    if (auto found = stroke_.FindComponents(world, input.values, input.paint, input.brush,
                                            input.positions, components_);
        !found) {
        return found;
    }

    auto changed = ChangeTerrainLayerAllowList(world, terrainGuid_, components_.View(), layerInfo_,
                                               isAllowed_, layerGuid_, sink);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
