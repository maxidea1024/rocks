// 같은 섞기 묶음의 칠 layer(Docs/Design/Terrain 8.10.2절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/World/TerrainBlendPeers.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>

namespace rocks {

namespace {

// 읽지 못하면 Warning을 남기고 거짓이다.
bool BlendPeersRead(const TerrainInfo& info, TerrainPaintLayerSource& source,
                    const AssetId& layerInfo, TerrainPaintLayerBlend& out) noexcept {
    auto found = source.Find(layerInfo, out);
    if (!found) {
        Log::Warning(LogTerrainTools,
                     "Terrain {Terrain} paint layer {Layer} is left out of exclusive painting "
                     "because its layer info could not be read: {Error}",
                     info.TerrainGuid(), layerInfo.value, ErrorCodeName(found.Error()));
    }

    return found.IsOk();
}

} // namespace

Result<void> CollectTerrainBlendPeers(const TerrainInfo& info, TerrainPaintLayerSource& source,
                                      const AssetId& layerInfo, Array<AssetId>& out) noexcept {
    out.Clear();
    TerrainPaintLayerBlend chosen;
    if (layerInfo.IsNull() || !BlendPeersRead(info, source, layerInfo, chosen) || chosen.hole ||
        chosen.blendMethod == TerrainLayerBlendMethod::None) {
        return Result<void>::Success();
    }

    for (usize index = 0; index < info.LayerCount(); ++index) {
        const AssetId& other = info.LayerAt(index).layerInfo;
        TerrainPaintLayerBlend blend;
        if (other.IsNull() || other == layerInfo || out.Contains(other) ||
            !BlendPeersRead(info, source, other, blend)) {
            continue;
        }

        if (blend.hole || blend.blendMethod != chosen.blendMethod ||
            blend.blendGroup != chosen.blendGroup) {
            continue;
        }

        if (auto added = out.TryPushBack(other); !added) {
            out.Clear();
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
