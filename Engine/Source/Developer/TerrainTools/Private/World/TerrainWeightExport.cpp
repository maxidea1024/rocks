// 지형 전체에서 칠 layer 하나의 weight를 한 장으로 읽기(Docs/Design/Terrain 8.10.6절 TN8e1).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainTools/World/TerrainImageReader.h>
#include <TerrainTools/World/TerrainWeightExport.h>

namespace rocks {

namespace {

// layerGuid가 null이면 병합한 weight다.
Result<void> ReadWeightExport(World& world, const Guid& terrainGuid, const Guid* layerGuid,
                              const AssetId& layerInfo, TerrainWeightImage& image) noexcept {
    image.Clear();
    auto reader = TerrainImageReader::Open(world, terrainGuid, layerGuid);
    return reader ? reader.Value().ReadWeights(layerInfo, reader.Value().Extent(), image)
                  : Result<void>::Failure(reader.Error());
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
