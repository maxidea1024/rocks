#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainEditorLayerUse.h"

#include <Core/Containers/Array.h>
#include <Core/Error.h>
#include <Core/Text/Name.h>
#include <Object/ObjectHandle.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Components/TerrainWeightmapAllocation.h>
#include <Terrain/Layers/TerrainPaintLayerBlend.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainInfo.h>
#include <Terrain/World/TerrainInfoLayer.h>
#include <TerrainTools/World/TerrainPaintLayerSource.h>
#include <World/World.h>

namespace rocks {

namespace {

// 배치에 적힌 (layer info, 이름) 짝 하나다.
struct TerrainEditorAllocatedLayer {
    AssetId layerInfo{};
    Name name{};

    bool operator==(const TerrainEditorAllocatedLayer&) const noexcept = default;
};

// info의 모든 component 배치에서 서로 다른 짝을 모은다. 읽지 못하는 component는 건너뛴다(파괴 중).
Result<void> TerrainEditorCollectAllocated(World& world, const TerrainInfo& info,
                                           Array<TerrainEditorAllocatedLayer>& out) noexcept {
    Array<ObjectHandle> components(TerrainAllocator());
    if (auto listed = info.ComponentsInRowMajorOrder(components); !listed) {
        return listed;
    }

    for (const ObjectHandle component : components) {
        Result<void> added = Result<void>::Success();
        (void)world.With<TerrainComponent>(component, [&](TerrainComponent& value) noexcept {
            for (const TerrainWeightmapAllocation& allocation : value.weightmapLayerAllocations) {
                const TerrainEditorAllocatedLayer layer{allocation.layerInfo.asset,
                                                        allocation.layerName};
                if (added && !out.Contains(layer)) {
                    added = out.TryPushBack(layer);
                }
            }
        });
        if (!added) {
            return added;
        }
    }

    return Result<void>::Success();
}

bool TerrainEditorNamesLayerInfo(const AssetId& layerInfo, Span<const AssetId> packages) noexcept {
    if (layerInfo.IsNull()) {
        return false;
    }

    if (packages.IsEmpty()) {
        return true;
    }

    for (const AssetId& package : packages) {
        if (package == layerInfo) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<bool> TerrainEditorUsesLayerInfo(World& world, const TerrainInfo& info,
                                        Span<const AssetId> packages) noexcept {
    // 이름만 있는 자리(null)는 보지 않는다.
    for (usize index = 0; index < info.LayerCount(); ++index) {
        if (TerrainEditorNamesLayerInfo(info.LayerAt(index).layerInfo, packages)) {
            return Result<bool>::Success(true);
        }
    }

    Array<TerrainEditorAllocatedLayer> allocated(TerrainAllocator());
    if (auto collected = TerrainEditorCollectAllocated(world, info, allocated); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    for (const TerrainEditorAllocatedLayer& layer : allocated) {
        if (TerrainEditorNamesLayerInfo(layer.layerInfo, packages)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> TerrainEditorHasStaleLayerNames(World& world, const TerrainInfo& info,
                                             TerrainPaintLayerSource& paintLayers) noexcept {
    Array<TerrainEditorAllocatedLayer> allocated(TerrainAllocator());
    if (auto collected = TerrainEditorCollectAllocated(world, info, allocated); !collected) {
        return Result<bool>::Failure(collected.Error());
    }

    for (const TerrainEditorAllocatedLayer& layer : allocated) {
        TerrainPaintLayerBlend blend;
        auto found = paintLayers.Find(layer.layerInfo, blend);
        if (!found && found.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(found.Error());
        }

        if (found && blend.layerInfo == layer.layerInfo && !(blend.layerName == layer.name)) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
