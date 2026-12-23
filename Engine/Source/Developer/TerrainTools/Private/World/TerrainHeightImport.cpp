// 높이 한 장을 지형에 넣기(Docs/Design/Terrain 8.9.8절 TN7g2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainImportMap.h"
#include "TerrainSculptAccess.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Optional.h>
#include <Terrain/World/TerrainMergeKind.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/Sculpt/TerrainLayerHeights.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainHeightImport.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<IntRect> HeightImportFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "Heights could not be imported into terrain {Terrain}: failed to {What}: {Error}",
               terrain, what, ErrorCodeName(error));
    return Result<IntRect>::Failure(error);
}

} // namespace

Result<IntRect> ImportTerrainHeights(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                                     const TerrainHeightImage& image,
                                     const TerrainImportPlacement& placement,
                                     TerrainChangeSink& sink) noexcept {
    using ImportResult = Result<IntRect>;
    if (!image.IsValid()) {
        return ImportResult::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = TerrainSculptAccess::Check(world, terrainGuid, layerGuid); !checked) {
        return ImportResult::Failure(checked.Error());
    }

    // 위 검사가 subsystem과 지형이 있음을 확인했다.
    const Optional<TerrainBrushSpace> space =
        TerrainBrushSpace::Of(*world.GetSubsystem<TerrainWorldSubsystem>(), terrainGuid);
    if (!space) {
        return ImportResult::Failure(ErrorCode::NotFound);
    }

    if (placement.transform != TerrainImportTransform::Original &&
        !space->VertexSize().HasValue()) {
        return HeightImportFailed(terrainGuid, "cover its vertices", ErrorCode::CapacityExceeded);
    }

    const IntRect target = placement.TargetRect(image.size, space->extent);
    if (target.IsEmpty()) {
        return ImportResult::Success(IntRect());
    }

    IntRect changed;
    {
        auto opened = TerrainWorldEdit::Open(world, terrainGuid,
                                             TerrainSculptAccess::Inclusive(target), sink);
        if (!opened) {
            return HeightImportFailed(terrainGuid, "open the terrain", opened.Error());
        }

        auto heights = TerrainLayerHeights::Read(opened.Value(), layerGuid, target, false);
        if (!heights) {
            return HeightImportFailed(terrainGuid, "read the heights", heights.Error());
        }

        const TerrainImportMap map(image, placement, space->extent);
        if (auto filled = map.Fill(heights.Value().Grid()); !filled) {
            return ImportResult::Failure(filled.Error());
        }

        auto written = heights.Value().Write(opened.Value());
        if (!written) {
            return HeightImportFailed(terrainGuid, "write the heights", written.Error());
        }

        changed = written.Value();
    }

    if (changed.IsEmpty()) {
        return ImportResult::Success(changed);
    }

    if (auto requested = TerrainSculptAccess::RequestMerges(world, terrainGuid, changed,
                                                            TerrainMergeKind::Heightmap);
        !requested) {
        return HeightImportFailed(terrainGuid, "request the merge of a changed component",
                                  requested.Error());
    }

    return ImportResult::Success(changed);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
