// 지형 전체의 높이를 한 장으로 읽기(Docs/Design/Terrain 8.9.8절 TN7g2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainImageExport.h"
#include "TerrainVertexSource.h"

#include <Core/Containers/Array.h>
#include <Terrain/TerrainAllocator.h>
#include <TerrainTools/World/TerrainHeightExport.h>

namespace rocks {

namespace {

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
                    image.values[indexOf(x, y)] =
                        image.values[indexOf(key.x * quads + place.index % (quads + 1),
                                             key.y * quads + place.index / (quads + 1))];
                }
            }
        }
    }

    return Result<void>::Success();
}

// layerGuid가 null이면 병합한 높이다.
Result<void> ReadHeightExport(World& world, const Guid& terrainGuid, const Guid* layerGuid,
                              TerrainHeightImage& image) noexcept {
    const TerrainImageExport out{
        .world = world, .terrain = terrainGuid, .layer = layerGuid, .kind = StringView("heights")};
    return out.Apply(
        image,
        [&](const TerrainEditData& data, const TerrainVertexRect& rect,
            Span<uint16> values) noexcept {
            return layerGuid != nullptr ? data.ReadHeights(*layerGuid, rect, values)
                                        : data.ReadMergedHeights(rect, values);
        },
        HeightExportFillGaps);
}

} // namespace

Result<void> ReadTerrainLayerHeights(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                                     TerrainHeightImage& image) noexcept {
    return ReadHeightExport(world, terrainGuid, &layerGuid, image);
}

Result<void> ReadTerrainMergedHeights(World& world, const Guid& terrainGuid,
                                      TerrainHeightImage& image) noexcept {
    return ReadHeightExport(world, terrainGuid, nullptr, image);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
