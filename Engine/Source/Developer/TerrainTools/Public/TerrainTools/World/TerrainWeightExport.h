#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Guid.h>
#include <Core/Result.h>
#include <Object/AssetId.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

namespace rocks {

class World;

// World에 놓인 지형 전체에서 칠 layer 하나의 weight를 한 장으로 읽는다(Docs/Design/Terrain 8.10.6절
// — UE ULandscapeInfo::ExportLayer). 크기는 모든 component를 덮는 정점 사각형이다. component가 없는
// 정점과 칠하지 않은 정점은 0이다. 구멍은 layerInfo가 EngineTerrainHoleLayerId다.
//
// 사용 예:
//   TerrainWeightImage image;
//   if (auto read = ReadTerrainMergedWeights(world, terrainGuid, grassInfo, image); read) {
//       report = TerrainWeightFile::Write(files, path, format, image);
//   }
//
// 오류(image는 빈다): null layerInfo InvalidArgument, 나머지는 ReadTerrainLayerHeights와
// ReadTerrainMergedHeights의 오류. 게임 스레드 전용이다.

// edit layer 하나의 값이다. 보임, alpha, 다른 layer는 보지 않는다.
ROCKS_TERRAINTOOLS_API Result<void> ReadTerrainLayerWeights(World& world, const Guid& terrainGuid,
                                                            const Guid& layerGuid,
                                                            const AssetId& layerInfo,
                                                            TerrainWeightImage& image) noexcept;

// 모든 edit layer를 병합한 값이다. 마지막 병합의 결과이므로, 예약된 병합이 있으면 먼저
// TerrainWorldMerge::Process를 부른다.
ROCKS_TERRAINTOOLS_API Result<void> ReadTerrainMergedWeights(World& world, const Guid& terrainGuid,
                                                             const AssetId& layerInfo,
                                                             TerrainWeightImage& image) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
