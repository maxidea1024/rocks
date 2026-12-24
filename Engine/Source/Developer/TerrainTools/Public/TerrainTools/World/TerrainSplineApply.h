#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Math/Rect.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/World/TerrainSplineApplyArgs.h>

namespace rocks {

class TerrainChangeSink;
class World;

// SplineComponent의 곡선을 따라 지형을 돋우거나 깎고 칠한다(Docs/Design/Terrain 8.12.7절 — UE
// ALandscapeProxy::EditorApplySpline). 지형 spline(TerrainSplinesComponent)과 달리 한 번 쓰고
// 끝이다: 그 뒤에 곡선을 고쳐도 지형은 따라가지 않는다. 스크립트나 도구가 길을 한꺼번에 놓을 때
// 쓴다.
//
// 저장된 layer의 높이에서 곡선의 높이로 옮기며, 폭 안은 곡선 그대로이고 옆 비탈은 코사인으로
// 이어진다. 칠은 같은 폭과 비탈로 255까지 올린다(layer info의 감쇠 변조는 쓰지 않는다). 닫힌
// spline의 마지막 점에서 첫 점으로 돌아가는 구간은 그리지 않는다.
//
// 바꾼 값은 sink가 기록하고 병합은 예약만 한다. 병합 처리(TerrainWorldMerge::Process)와 undo 묶음은
// 부르는 쪽이 한다.
//
// 사용 예:
//   TerrainSplineApplyArgs args;
//   args.editLayer = roadsLayer;
//   auto changed = ApplySplineToTerrain(world, terrainGuid, splineComponent, args, sink);
//
// 결과는 달라진 정점의 사각형(max는 들지 않는다)이다. spline이 지형에 닿지 않거나 달라진 것이
// 없으면 비어 있고 기록과 예약도 없다. 오류:
// - 유효하지 않은 args, 지형의 칠 layer 목록에 없는 paintLayer(구멍 layer는 된다), 너무 많은 점,
//   유한하지 않은 곡선, 역행렬이 없는 지형은 InvalidArgument
// - World의 다른 편집이 진행 중이면 Busy
// - 지형, 주인, editLayer 이름의 layer가 없으면 NotFound(layer는 Error 로그)
// - spline이 SplineComponent가 아니거나 없으면 그 handle의 오류
// - 고칠 수 없는 layer PermissionDenied(까닭은 CheckTerrainToolLayer)
// - 할당 실패 OutOfMemory
// - 읽기, 기록, 예약의 오류(Error 로그)
// 쓰기나 예약이 도중에 실패하면 앞의 것은 이미 바뀌어 있다. 부르는 쪽이 기록을 되돌린다. 게임
// 스레드 전용이다.
ROCKS_TERRAINTOOLS_API Result<IntRect> ApplySplineToTerrain(World& world, const Guid& terrainGuid,
                                                            ObjectHandle spline,
                                                            const TerrainSplineApplyArgs& args,
                                                            TerrainChangeSink& sink) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
