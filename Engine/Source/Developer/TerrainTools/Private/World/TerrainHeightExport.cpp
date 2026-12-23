// 지형 전체의 높이를 한 장으로 읽기(Docs/Design/Terrain 8.9.8절 TN7g2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../TerrainToolsLog.h"
#include "TerrainVertexSource.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Guid.h>
#include <Core/Math/IntVector.h>
#include <Core/Optional.h>
#include <Terrain/TerrainAllocator.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Edit/TerrainVertexRect.h>
#include <TerrainTools/Files/TerrainHeightImage.h>
#include <TerrainTools/World/TerrainBrushSpace.h>
#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainWorldEdit.h>
#include <World/World.h>

namespace rocks {

namespace {

Result<void> HeightExportFailed(const Guid& terrain, StringView what, ErrorCode error) noexcept {
    Log::Error(LogTerrainTools,
               "The heights of terrain {Terrain} could not be read: failed to {What}: {Error}",
               terrain, what, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

bool HeightExportHasLayer(const TerrainWorldEdit& edit, const Guid& layerGuid) noexcept {
    for (usize index = 0; index < edit.LayerCount(); ++index) {
        if (edit.LayerAt(index).state.layerGuid == layerGuid) {
            return true;
        }
    }

    return false;
}

// component가 없는 칸을 가장 가까운 component의 값으로 채운다. 값을 가진 정점은 이미 읽었으므로
// 그림 안에서 베낀다.
Result<void> HeightExportFillGaps(const TerrainWorldEdit& edit, IntVec2 first,
                                  TerrainHeightImage& image) noexcept {
    Array<IntVec2> keys(TerrainAllocator());
    if (auto reserved = keys.TryReserve(edit.ComponentCount()); !reserved) {
        return reserved;
    }

    for (usize index = 0; index < edit.ComponentCount(); ++index) {
        (void)keys.TryPushBack(edit.ComponentKey(index)); // 자리를 확보했다
    }

    const int32 quads = edit.ComponentSizeQuads();
    auto source = TerrainVertexSource::Create(quads, keys.View());
    if (!source) {
        return Result<void>::Failure(source.Error());
    }

    const usize width = static_cast<usize>(image.size.width);
    const auto indexOf = [&](int32 x, int32 y) noexcept {
        return static_cast<usize>(y - first.y) * width + static_cast<usize>(x - first.x);
    };
    const IntVec2 firstKey(first.x / quads, first.y / quads);
    const IntVec2 count((image.size.width - 1) / quads, (image.size.height - 1) / quads);
    for (int32 cellY = firstKey.y; cellY < firstKey.y + count.y; ++cellY) {
        for (int32 cellX = firstKey.x; cellX < firstKey.x + count.x; ++cellX) {
            if (source.Value().HasCell(IntVec2(cellX, cellY))) {
                continue;
            }

            for (int32 y = cellY * quads; y <= (cellY + 1) * quads; ++y) {
                for (int32 x = cellX * quads; x <= (cellX + 1) * quads; ++x) {
                    const TerrainVertexPlace place = source.Value().Find(IntVec2(x, y));
                    const IntVec2 key = keys[static_cast<usize>(place.component)];
                    // 이웃과 겹치는 정점은 자기 자리를 읽는다.
                    image.heights[indexOf(x, y)] =
                        image.heights[indexOf(key.x * quads + place.index % (quads + 1),
                                              key.y * quads + place.index / (quads + 1))];
                }
            }
        }
    }

    return Result<void>::Success();
}

// layerGuid가 null이면 병합된 높이다.
Result<void> HeightExportRead(World& world, const Guid& terrainGuid, const Guid* layerGuid,
                              TerrainHeightImage& image) noexcept {
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    const Optional<TerrainBrushSpace> space = subsystem != nullptr
                                                  ? TerrainBrushSpace::Of(*subsystem, terrainGuid)
                                                  : Optional<TerrainBrushSpace>();
    if (!space) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const Optional<TerrainFileSize> size = space->VertexSize();
    if (!size) {
        return HeightExportFailed(terrainGuid, "cover its vertices", ErrorCode::CapacityExceeded);
    }

    const TerrainVertexRect rect{space->extent.min,
                                 IntVec2(space->extent.max.x - 1, space->extent.max.y - 1)};
    TerrainDiscardChangeSink discard;
    auto edit = TerrainWorldEdit::Open(world, terrainGuid, discard);
    if (!edit) {
        return HeightExportFailed(terrainGuid, "open the terrain", edit.Error());
    }

    if (layerGuid != nullptr && !HeightExportHasLayer(edit.Value(), *layerGuid)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    image.size = *size;
    if (auto resized = image.heights.TryResize(size->Count()); !resized) {
        return resized;
    }

    const TerrainEditData& data = edit.Value().Data();
    auto read = layerGuid != nullptr ? data.ReadHeights(*layerGuid, rect, image.heights.View())
                                     : data.ReadMergedHeights(rect, image.heights.View());
    if (!read) {
        return HeightExportFailed(terrainGuid, "read the heights", read.Error());
    }

    return read.Value().skippedVertices > 0
               ? HeightExportFillGaps(edit.Value(), space->extent.min, image)
               : Result<void>::Success();
}

Result<void> HeightExportReadOrClear(World& world, const Guid& terrainGuid, const Guid* layerGuid,
                                     TerrainHeightImage& image) noexcept {
    image.size = {};
    image.heights.Clear();
    Result<void> read = HeightExportRead(world, terrainGuid, layerGuid, image);
    if (!read) {
        image.size = {};
        image.heights.Clear();
    }

    return read;
}

} // namespace

Result<void> ReadTerrainLayerHeights(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                                     TerrainHeightImage& image) noexcept {
    return HeightExportReadOrClear(world, terrainGuid, &layerGuid, image);
}

Result<void> ReadTerrainMergedHeights(World& world, const Guid& terrainGuid,
                                      TerrainHeightImage& image) noexcept {
    return HeightExportReadOrClear(world, terrainGuid, nullptr, image);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
