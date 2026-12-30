// World에 놓인 지형의 edit layer 읽기(Docs/Design/Terrain 2.7절 TN2d1 세부).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainWorldEditLayers.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Move.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainToolTargetType.h>
#include <Terrain/World/TerrainInfo.h>
#include <World/World.h>

namespace rocks {

namespace {

// edit layer 하나를 묶음 값으로 바꾼다(null 빼기 항목은 InvalidArgument).
Result<void> TerrainWorldEditReadLayer(const TerrainEditLayer& layer,
                                       TerrainWorldEditLayer& out) noexcept {
    if (auto state = MakeTerrainEditLayerState(layer, out.state); !state) {
        return state;
    }

    out.weightAlpha = layer.AlphaForTargetType(TerrainToolTargetType::Weightmap);
    if (auto reserved = out.subtractiveLayers.TryReserve(layer.subtractiveLayers.Size());
        !reserved) {
        return reserved;
    }

    for (const SoftObjectRef<TerrainLayerInfo>& subtractive : layer.subtractiveLayers) {
        if (subtractive.asset.IsNull()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)out.subtractiveLayers.TryPushBack(subtractive.asset);
    }

    return Result<void>::Success();
}

} // namespace

Result<void> ReadTerrainWorldEditLayers(World& world, const TerrainInfo& info,
                                        Array<TerrainWorldEditLayer>& out) noexcept {
    bool layerFailed = false;
    auto read = world.With<Terrain>(info.Owner(), [&](Terrain& owner) noexcept -> Result<void> {
        if (auto reserved = out.TryReserve(owner.editLayers.Size()); !reserved) {
            return reserved;
        }

        for (usize index = 0; index < owner.editLayers.Size(); ++index) {
            const ObjectHandle handle = owner.editLayers[index];
            Result<void> read = Result<void>::Failure(ErrorCode::InvalidArgument);
            if (!handle.IsNull()) {
                read = world.With<TerrainEditLayer>(
                    handle, [&](TerrainEditLayer& layer) noexcept -> Result<void> {
                        TerrainWorldEditLayer entry;
                        if (auto made = TerrainWorldEditReadLayer(layer, entry); !made) {
                            return made;
                        }

                        return out.TryPushBack(Move(entry));
                    });
            }

            if (!read) {
                Log::Error(LogTerrainTools,
                           "Terrain {Terrain} edit layer {Index} could not be read for editing: "
                           "{Error}",
                           info.TerrainGuid(), index, ErrorCodeName(read.Error()));
                layerFailed = true;
                return read;
            }
        }

        return Result<void>::Success();
    });
    if (!read && !layerFailed) {
        Log::Error(LogTerrainTools,
                   "Terrain {Terrain} owner actor could not be read for editing: {Error}",
                   info.TerrainGuid(), ErrorCodeName(read.Error()));
    }

    return read;
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
