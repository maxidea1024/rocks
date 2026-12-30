// 지형 전체의 높이를 한 장으로 읽기(Docs/Design/Terrain 8.9.8절 TN7g2).
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <TerrainTools/World/TerrainHeightExport.h>
#include <TerrainTools/World/TerrainImageReader.h>

namespace rocks {

namespace {

// layerGuid가 null이면 병합한 높이다.
Result<void> ReadHeightExport(World& world, const Guid& terrainGuid, const Guid* layerGuid,
                              TerrainHeightImage& image) noexcept {
    image.Clear();
    auto reader = TerrainImageReader::Open(world, terrainGuid, layerGuid);
    return reader ? reader.Value().ReadHeights(reader.Value().Extent(), image)
                  : Result<void>::Failure(reader.Error());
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
