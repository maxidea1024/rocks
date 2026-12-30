#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <TerrainTools/Sculpt/TerrainRamp.h>

namespace rocks {

class TerrainChangeSink;
class World;

// World에 놓인 지형의 edit layer 하나에 경사로를 만든다(Docs/Design/Terrain 8.9.5절 — UE
// FLandscapeToolRamp::ApplyRamp). combinesLayers면 아래 layer까지 합친 높이가 경사로가 되고, 아니면
// 이 layer의 값만 본다. 선택 영역은 보지 않는다.
//
// 바꾼 값은 sink가 기록하고 병합은 예약만 한다. 병합 처리(TerrainWorldMerge::Process)와 undo 묶음은
// 부르는 쪽이 한다.
//
// 사용 예:
//   TerrainRamp ramp;
//   ramp.start = Vec3d(10.0, 10.0, 0.0);
//   ramp.end = Vec3d(40.0, 10.0, 50.0);
//   ramp.halfWidth = 4.0;
//   auto changed = AddTerrainRamp(world, terrainGuid, layerGuid, ramp, true, sink);
//
// 결과는 달라진 정점의 사각형(max는 들지 않는다)이다. 두 점의 XY가 같거나 경사로가 지형 밖이면 비어
// 있고 기록과 예약도 없다. 오류:
// - 유효하지 않은 경사로(TerrainRamp::IsValid) InvalidArgument
// - World의 다른 편집이 진행 중이면 Busy
// - 지형, 주인, layer가 없으면 NotFound
// - 고칠 수 없는 layer PermissionDenied(까닭은 CheckTerrainToolLayer)
// - 할당 실패 OutOfMemory
// - 읽기, 기록, 예약의 오류(Error 로그)
// 병합 예약이 실패한 때를 빼면 지형은 그대로다. 그때는 부르는 쪽이 기록을 되돌린다. 게임 스레드
// 전용이다.
ROCKS_TERRAINTOOLS_API Result<IntRect> AddTerrainRamp(World& world, const Guid& terrainGuid,
                                                      const Guid& layerGuid,
                                                      const TerrainRamp& ramp, bool combinesLayers,
                                                      TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
