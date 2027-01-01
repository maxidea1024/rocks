// edit layer를 고칠 수 없는 까닭(Docs/Design/Terrain 8.9.3절).
#include "TerrainLayerBlock.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Tools/TerrainToolTarget.h"

#include <Core/Optional.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/Terrain.h>
#include <Terrain/EditLayers/TerrainEditLayer.generated.h>
#include <Terrain/EditLayers/TerrainEditLayer.h>
#include <Terrain/World/TerrainInfo.h>
#include <TerrainTools/Spline/TerrainSplineLayerUpdate.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>
#include <World/World.h>

namespace rocks {

TerrainEditBlock TerrainOwnerBlock(const TerrainToolTarget& target) noexcept {
    const TerrainInfo* const info = target.Info();
    if (info == nullptr) {
        return TerrainEditBlock::NoTerrain;
    }

    if (!target.HasOwner()) {
        return TerrainEditBlock::NoOwner;
    }

    return editor::IsPlacedPrefabObject(target.GetWorld(), info->Owner())
               ? TerrainEditBlock::PlacedPrefab
               : TerrainEditBlock::None;
}

TerrainEditBlock TerrainLayerBlock(const TerrainToolTarget& target) noexcept {
    const Result<TerrainEditLayerRefusal> refusal = target.CheckEditLayer();
    if (!refusal) {
        return TerrainEditBlock::NoLayer;
    }

    return TerrainLayerBlockOf(refusal.Value());
}

TerrainEditBlock TerrainSplineLayerBlock(const TerrainToolTarget& target) noexcept {
    if (const TerrainEditBlock owner = TerrainOwnerBlock(target); owner != TerrainEditBlock::None) {
        return owner;
    }

    World& world = target.GetWorld();
    const ObjectHandle terrain = target.Info()->Owner();
    const auto found = TerrainSplineLayerUpdate::FindLayer(world, terrain);
    if (!found) {
        return TerrainEditBlock::NoLayer;
    }

    if (!found.Value()) {
        return TerrainEditBlock::None;
    }

    const Guid wanted = *found.Value();
    TerrainEditBlock block = TerrainEditBlock::NoLayer;
    const auto check = [&](TerrainEditLayer& layer) noexcept {
        if (layer.guid == wanted) {
            block = !layer.visible ? TerrainEditBlock::SplinesHidden
                    : layer.locked ? TerrainEditBlock::SplinesLocked
                                   : TerrainEditBlock::None;
        }
    };
    // 읽지 못한 layer가 찾는 것이면 NoLayer로 남는다.
    (void)world.With<Terrain>(terrain, [&](Terrain& owner) noexcept {
        for (const ObjectHandle layer : owner.editLayers.View()) {
            if (!layer.IsNull()) {
                (void)world.With<TerrainEditLayer>(layer, check);
            }
        }
    });
    return block;
}

TerrainEditBlock TerrainLayerBlockOf(TerrainEditLayerRefusal refusal) noexcept {
    switch (refusal) {
    case TerrainEditLayerRefusal::None:
        return TerrainEditBlock::None;
    case TerrainEditLayerRefusal::Hidden:
        return TerrainEditBlock::LayerHidden;
    case TerrainEditLayerRefusal::Locked:
        return TerrainEditBlock::LayerLocked;
    case TerrainEditLayerRefusal::ReservedForSplines:
        return TerrainEditBlock::LayerSplines;
    default:
        return TerrainEditBlock::LayerUnsupported;
    }
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
