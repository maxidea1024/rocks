#pragma once

#include <Base/Compiler.h>
#include <TerrainTools/Files/TerrainSampleImage.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <TerrainTools/World/TerrainImportPlacement.h>

namespace rocks {

class TerrainChangeSink;
class World;

// 높이 한 장을 World에 놓인 지형의 edit layer 하나에 넣는다(Docs/Design/Terrain 8.9.8절 — UE
// FLandscapeImportHelper와 FEdModeLandscape::ImportData).
//
// - 크기가 지형과 다르면 placement가 정한 대로 맞춘다. 물어보는 것은 부르는 쪽 몫이다.
// - component가 없는 정점은 건너뛴다. 선택 영역은 보지 않는다.
// - layer의 값이 파일의 값이 된다. 다른 edit layer와 섞인 높이가 파일과 같다는 뜻은 아니다.
//
// 바꾼 값은 sink가 기록하고 높이 병합은 예약만 한다. 병합 처리(TerrainWorldMerge::Process)와 undo
// 묶음은 부르는 쪽이 한다.
//
// 사용 예:
//   TerrainImportPlacement placement;
//   placement.transform = TerrainImportTransform::Original;
//   placement.position = IntVec2(63, 0);
//   auto changed = ImportTerrainHeights(world, terrainGuid, layerGuid, image, placement, sink);
//
// 결과는 달라진 정점의 사각형(max는 들지 않는다)이다. 파일이 지형에 닿지 않거나 값이 모두 같으면
// 비어 있고 기록과 예약도 없다. 오류:
// - 크기와 값의 수가 맞지 않는 image InvalidArgument
// - Original이 아닌데 지형의 한 변이 TerrainFileSize의 상한보다 길면 CapacityExceeded(Error 로그)
// - World의 다른 편집이 진행 중이면 Busy
// - 지형, 주인, layer가 없으면 NotFound
// - 고칠 수 없는 layer PermissionDenied(까닭은 CheckTerrainToolLayer)
// - 할당 실패 OutOfMemory
// - 읽기, 기록, 예약의 오류(Error 로그)
// 게임 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<IntRect> ImportTerrainHeights(World& world, const Guid& terrainGuid,
                                                            const Guid& layerGuid,
                                                            const TerrainHeightImage& image,
                                                            const TerrainImportPlacement& placement,
                                                            TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
