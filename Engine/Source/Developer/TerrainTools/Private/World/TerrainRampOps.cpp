// 경사로 만들기(Docs/Design/Terrain 8.9.5절).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainSculptAccess.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Move.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainRampOps.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<IntRect> RampFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools, "Terrain {Terrain} ramp could not {What}: {Error}", terrain, what,
               ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

} // namespace

Result<IntRect> AddTerrainRamp(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                               const TerrainRamp& ramp, bool combinesLayers,
                               TerrainChangeSink& sink) noexcept {
    using RampResult = Result<IntRect>;
    if (!ramp.IsValid()) {
        return RampResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = TerrainSculptAccess::Check(world, terrainGuid, layerGuid); !checked) {
        return RampResult::Failure(checked.Error());
    }

    // 위 검사가 subsystem과 지형이 있음을 확인했다.
    const Optional<TerrainBrushSpace> space =
        TerrainBrushSpace::Of(*world.GetSubsystem<TerrainWorldSubsystem>(), terrainGuid);
    if (!space) {
        return RampResult::Failure(ErrorCode::NotFound);
    }

    const IntRect rect = ramp.Bounds(space->extent);
    if (rect.IsEmpty()) {
        return RampResult::Success(IntRect{});
    }

    IntRect changed;
    {
        auto opened =
            TerrainWorldEdit::Open(world, terrainGuid, TerrainSculptAccess::Inclusive(rect), sink);
        if (!opened) {
            return RampFailed(terrainGuid, "open the terrain", opened.Error());
        }

        auto heights = TerrainLayerHeights::Read(opened.Value(), layerGuid, rect, combinesLayers);
        if (!heights) {
            return RampFailed(terrainGuid, "read the heights", heights.Error());
        }

        ramp.Apply(heights.Value().Grid());
        auto written = heights.Value().Write(opened.Value());
        if (!written) {
            return RampFailed(terrainGuid, "write the new heights", written.Error());
        }

        changed = written.Value();
    }

    if (!changed.IsEmpty()) {
        if (auto requested = TerrainSculptAccess::RequestMerges(world, terrainGuid, changed,
                                                                TerrainMergeKind::Heightmap);
            !requested) {
            return RampFailed(terrainGuid, "request the merge of a changed component",
                              requested.Error());
        }
    }

    return RampResult::Success(changed);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
