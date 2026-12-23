#pragma once

#include <Base/Compiler.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Result.h>

namespace rocks {

class World;

// World에 놓인 지형 전체의 높이를 한 장으로 읽는다(Docs/Design/Terrain 8.9.8절 — UE
// ULandscapeInfo::ExportHeightmap). 크기는 모든 component를 덮는 정점 사각형이고, component가 없는
// 정점은 가장 가까운 component의 끝 값이다. 높이 파일로 쓰거나 다른 지형에 넣는 데 쓴다.
//
// 사용 예:
//   TerrainHeightImage image;
//   if (auto read = ReadTerrainMergedHeights(world, terrainGuid, image); read) {
//       report = TerrainHeightFile::Write(files, path, format, image);
//   }
//
// 오류(image는 빈다):
// - 지형이나 주인, layer가 없으면 NotFound
// - 한 변이 TerrainFileSize의 상한보다 길면 CapacityExceeded(Error 로그)
// - 할당 실패 OutOfMemory
// - 편집 소스를 여는 TerrainWorldEdit::Open의 오류(Error 로그)
// 게임 스레드 전용이다.

// edit layer 하나의 값이다. 보임, alpha, 다른 layer는 보지 않는다.
ROCKS_TERRAINTOOLS_API Result<void> ReadTerrainLayerHeights(World& world, const Guid& terrainGuid,
                                                            const Guid& layerGuid,
                                                            TerrainHeightImage& image) noexcept;

// 모든 edit layer를 병합한 높이다. 마지막 병합의 결과이므로, 예약된 병합이 있으면 먼저
// TerrainWorldMerge::Process를 부른다.
ROCKS_TERRAINTOOLS_API Result<void> ReadTerrainMergedHeights(World& world, const Guid& terrainGuid,
                                                             TerrainHeightImage& image) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
