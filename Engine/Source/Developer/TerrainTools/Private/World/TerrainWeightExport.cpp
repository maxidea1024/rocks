// 지형 전체에서 칠 layer 하나의 weight를 한 장으로 읽기(Docs/Design/Terrain 8.10.6절 TN8e1).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "TerrainImageExport.h"

#include <TerrainTools/World/TerrainWeightExport.h>

namespace rocks {

namespace {

// layerGuid가 null이면 병합한 weight다.
Result<void> ReadWeightExport(World& world, const Guid& terrainGuid, const Guid* layerGuid,
                              const AssetId& layerInfo, TerrainWeightImage& image) noexcept {
    if (layerInfo.IsNull()) {
        image.Clear();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const TerrainImageExport out{
        .world = world, .terrain = terrainGuid, .layer = layerGuid, .kind = StringView("weights")};
    return out.Apply(
        image,
        [&](const TerrainEditData& data, const TerrainVertexRect& rect,
            Span<uint8> values) noexcept {
            return layerGuid != nullptr ? data.ReadWeights(*layerGuid, layerInfo, rect, values)
                                        : data.ReadMergedWeights(layerInfo, rect, values);
        },
        // 없는 component에 칠이 있는 것처럼 보이지 않게 0으로 둔다.
        [](const TerrainWorldEdit&, IntVec2, TerrainWeightImage&) noexcept {
            return Result<void>::Success();
        });
}

} // namespace

Result<void> ReadTerrainLayerWeights(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                                     const AssetId& layerInfo, TerrainWeightImage& image) noexcept {
    return ReadWeightExport(world, terrainGuid, &layerGuid, layerInfo, image);
}

Result<void> ReadTerrainMergedWeights(World& world, const Guid& terrainGuid,
                                      const AssetId& layerInfo,
                                      TerrainWeightImage& image) noexcept {
    return ReadWeightExport(world, terrainGuid, nullptr, layerInfo, image);
}

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
