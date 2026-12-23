// 구멍을 내는 붓(Docs/Design/Terrain 8.9.6절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainLayerAllowListKeep.h"
#include "TerrainLayerWeights.h"
#include "TerrainPaintBlock.h"
#include "TerrainSculptAccess.h"
#include "TerrainStrokeValues.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <TerrainTools/World/TerrainHoleStroke.h>
#include <TerrainTools/World/TerrainStrokeBrush.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr uint8 HoleWeight = 255;

Result<IntRect> HoleFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain {Terrain} visibility stroke could not {What}: {Error}",
               terrain, what, ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

} // namespace

Result<IntRect> TerrainHoleStroke::Apply(World& world, const TerrainSculptValues& values,
                                         TerrainPaintingRestriction restriction,
                                         const TerrainStrokeBrush& brush,
                                         Span<const TerrainBrushPosition> positions,
                                         TerrainChangeSink& sink) const noexcept {
    using ApplyResult = Result<IntRect>;
    if (auto checked = TerrainSculptAccess::Check(world, terrainGuid_, layerGuid_); !checked) {
        return ApplyResult::Failure(checked.Error());
    }

    TerrainStrokeValues stroke;
    if (auto made = stroke.Evaluate(world, terrainGuid_, values, brush, positions, true); !made) {
        return ApplyResult::Failure(made.Error());
    }

    const TerrainBrushValues& amounts = stroke.amounts;
    if (amounts.IsEmpty()) {
        return ApplyResult::Success(IntRect{});
    }

    const bool usesAllowList = restriction == TerrainPaintingRestriction::AllowList;
    Array<ObjectHandle> painted(TerrainAllocator());
    if (usesAllowList) {
        if (auto found = FindTerrainLayerPainted(world, terrainGuid_, amounts.bounds, layerGuid_,
                                                 EngineTerrainHoleLayerId, painted);
            !found) {
            return HoleFailed(terrainGuid_, "find the painted components", found.Error());
        }
    }

    IntRect changed;
    {
        auto opened = TerrainWorldEdit::Open(world, terrainGuid_,
                                             TerrainSculptAccess::Inclusive(amounts.bounds), sink);
        if (!opened) {
            return HoleFailed(terrainGuid_, "open the terrain", opened.Error());
        }

        auto weights = TerrainLayerWeights::Read(opened.Value(), layerGuid_,
                                                 EngineTerrainHoleLayerId, amounts.bounds);
        if (!weights) {
            return HoleFailed(terrainGuid_, "read the holes", weights.Error());
        }

        const uint8 target = positions[positions.Size() - 1].isInverted ? 0 : HoleWeight;
        for (int32 y = amounts.bounds.min.y; y < amounts.bounds.max.y; ++y) {
            for (int32 x = amounts.bounds.min.x; x < amounts.bounds.max.x; ++x) {
                if (amounts.At(x, y) > 0.0f) {
                    weights.Value().At(x, y) = target;
                }
            }
        }

        if (auto blocked = TerrainPaintBlock::Find(world, opened.Value(), layerGuid_,
                                                   EngineTerrainHoleLayerId, restriction);
            blocked) {
            blocked.Value().Restore(opened.Value(), weights.Value());
        } else {
            return HoleFailed(terrainGuid_, "read the painting restriction", blocked.Error());
        }

        auto written = weights.Value().Write(opened.Value());
        if (!written) {
            return HoleFailed(terrainGuid_, "write the holes", written.Error());
        }

        changed = written.Value();
    }

    if (changed.IsEmpty()) {
        return ApplyResult::Success(changed);
    }

    if (usesAllowList) {
        if (auto kept = KeepTerrainLayerAllowed(world, terrainGuid_, changed, layerGuid_,
                                                EngineTerrainHoleLayerId, painted.View());
            !kept) {
            return HoleFailed(terrainGuid_, "add the holes to the layer allow lists", kept.Error());
        }
    }

    if (auto requested = TerrainSculptAccess::RequestMerges(world, terrainGuid_, changed,
                                                            TerrainMergeKind::Weightmap);
        !requested) {
        return HoleFailed(terrainGuid_, "request the merge of a changed component",
                          requested.Error());
    }

    return ApplyResult::Success(changed);
}

Result<void> TerrainHoleStroke::FindComponents(World& world, const TerrainSculptValues& values,
                                               const TerrainStrokeBrush& brush,
                                               Span<const TerrainBrushPosition> positions,
                                               Array<ObjectHandle>& out) const noexcept {
    out.Clear();
    TerrainStrokeValues stroke;
    if (auto made = stroke.Evaluate(world, terrainGuid_, values, brush, positions, true); !made) {
        return made;
    }

    return stroke.FindComponents(out);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
