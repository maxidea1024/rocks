// 칠 layer의 weight를 고치는 붓(Docs/Design/Terrain 8.10.3절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainPaintEffect.h"
#include "TerrainToolTable.h"
#include "TerrainToolTarget.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/World/TerrainBlendPeers.h>
#include <TerrainTools/World/TerrainPaintRules.h>
#include <TerrainTools/World/TerrainPaintValues.h>

namespace rocks {

TerrainPaintEffect::TerrainPaintEffect(TerrainToolTarget& target, TerrainPaintTool tool,
                                       const AssetId& layerInfo,
                                       const TerrainPaintRules& rules) noexcept
    : target_(target), tool_(tool), layerInfo_(layerInfo),
      stroke_(tool, target.TerrainGuid(), target.EditLayer(), layerInfo) {
    stroke_.SetRules(rules);
}

Result<void> TerrainPaintEffect::CollectPeers(TerrainPaintLayerSource& layers) noexcept {
    if (tool_ != TerrainPaintTool::Paint) {
        return Result<void>::Success();
    }

    const TerrainInfo* info = target_.Info();
    if (info == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    Array<AssetId> peers(TerrainAllocator());
    if (auto collected = CollectTerrainBlendPeers(*info, layers, layerInfo_, peers); !collected) {
        return collected;
    }

    return stroke_.SetPeers(peers.View());
}

StringView TerrainPaintEffect::Title() const noexcept {
    return TerrainPaintTitle(tool_);
}

Result<void> TerrainPaintEffect::Apply(const TerrainBrushInput& input,
                                       TerrainChangeSink& sink) noexcept {
    const usize count = input.positions.Size();
    const bool isControl = count > 0 && input.positions[count - 1].isAlternate;
    auto changed = stroke_.Apply(target_.GetWorld(), input.values, input.paint, input.brush,
                                 input.positions, input.paint.IsExclusive(isControl), sink);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
