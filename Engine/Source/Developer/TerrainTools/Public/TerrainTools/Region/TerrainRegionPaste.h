#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <TerrainTools/Brush/TerrainBrushPosition.h>
#include <TerrainTools/Region/TerrainRegionPasteOptions.h>

namespace rocks {

class TerrainChangeSink;
class TerrainInfo;
class World;
struct TerrainRegionClip;
struct TerrainSculptValues;
struct TerrainStrokeBrush;

// 복사본을 World에 놓인 지형에 붙인다(Docs/Design/Terrain 8.9.7절 — UE
// FLandscapeToolStrokePaste::Apply). edit layer 하나의 높이와, 복사본이 가진 칠 layer의 weight를
// 바꾼다. 다른 edit layer와 alpha는 건드리지 않는다.
//
// - brush가 덮는 정점만 바꾼다. Region 붓은 options.box 전체이고 세기를 보지 않는다. 다른 붓은 붓
//   값 × values.strength이고 1에서 멈춘다. 선택 영역의 설정(values.usesRegion)은 모두에 듣는다.
// - 정점마다 둘레의 네 샘플을 섞는다. 샘플이 없거나 덜 복사된 만큼은 지금 값이다.
// - Raise와 Lower가 막은 정점은 weight도 그대로다.
// - 이 지형의 목록에 없는 칠 layer는 건너뛴다(CountMissingTerrainRegionLayers).
//
// 바꾼 값은 sink가 기록하고 병합은 예약만 한다. 병합 처리(TerrainWorldMerge::Process)와 undo 묶음은
// 부르는 쪽이 한다.
//
// 사용 예(상자 전체 붙이기):
//   TerrainStrokeBrush brush;
//   brush.kind = TerrainBrushKind::Region;
//   TerrainRegionPasteOptions options;
//   options.box = box;
//   auto changed = PasteTerrainRegion(world, terrainGuid, layerGuid, *clip, options, values, brush,
//                                     {}, sink);
//
// 결과는 달라진 정점의 사각형(max는 들지 않는다)이다. 달라진 것이 없으면 비어 있고 기록과 예약도
// 없다. 오류:
// - 유효하지 않은 상자, 설정, 붓, 자리와 빈 복사본 InvalidArgument
// - World의 다른 편집이 진행 중이면 Busy
// - 지형, 주인, layer가 없으면 NotFound
// - 고칠 수 없는 layer PermissionDenied(까닭은 CheckTerrainToolLayer)
// - 할당 실패 OutOfMemory
// - 읽기, 기록, 예약의 오류(Error 로그)
// 칠 layer를 하나씩 쓰므로, 도중에 실패하면 앞의 것은 이미 바뀌어 있다. 부르는 쪽이 기록을
// 되돌린다. 게임 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<IntRect>
PasteTerrainRegion(World& world, const Guid& terrainGuid, const Guid& layerGuid,
                   const TerrainRegionClip& clip, const TerrainRegionPasteOptions& options,
                   const TerrainSculptValues& values, const TerrainStrokeBrush& brush,
                   Span<const TerrainBrushPosition> positions, TerrainChangeSink& sink) noexcept;

// 복사본의 칠 layer 가운데 이 지형의 목록에 없어 붙지 않는 것의 수다. 구멍은 늘 붙는다. 도구가
// 붙이기를 시작할 때 한 번 알리는 데 쓴다.
ROCKS_TERRAINTOOLS_API usize
CountMissingTerrainRegionLayers(const TerrainInfo& info, const TerrainRegionClip& clip) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
