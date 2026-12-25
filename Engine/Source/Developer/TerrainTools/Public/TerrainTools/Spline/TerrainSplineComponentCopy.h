#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Math/Transform.h>
#include <Core/Result.h>

namespace rocks {

class SplineComponent;
struct TerrainSplineNetwork;

// segment 하나를 지나는 길을 spline 하나로 복사한다(Docs/Design/Terrain 8.13.8절 — UE
// ULandscapeSplinesComponent::CopyToSplineComponent). 지형 spline은 실행할 때 없으므로, 길을 따라
// 움직이는 것이 쓸 spline을 편집 중에 만들 때 쓴다.
//
// - 길은 segment의 양쪽으로 갈림길(셋 이상이 이어진 점)이나 끝까지다. 손상된 segment 앞에서도
//   멈춘다. 번호가 가장 작은 segment를 시작에서 끝으로 지난다. 처음 자리로 돌아오면 닫힌 spline이고
//   그 segment가 처음이다. 갈림길을 거쳐 돌아온 것도 그렇다.
// - World에서 곡선이 같다. 점의 메시에서 들어온 socket과 나가는 socket의 자리가 다르면 점을 둘 두고
//   그 사이를 곧게 잇는다. 폭과 roll은 옮기지 않는다.
// - spline에 있던 점은 없어진다. spline은 어디에 놓였어도 되고, 자기 배율에 0이 없어야 한다.
//
// componentToWorld는 network가 있는 TerrainSplinesComponent의 것이다(TerrainSplineEdit의 것과
// 같다).
//
// 사용 예:
//   auto edit = TerrainSplineEdit::Open(world, terrain, nullptr);
//   ...
//   CopyTerrainSpline(edit.Value().Network(), edit.Value().ComponentToWorld(), segment, spline);
//
// 오류: InvalidArgument(없는 segment, 점이 없는 segment, 유한하지 않은 값), 할당 실패. 실패하면
// spline은 그대로다. 게임 스레드 전용이다(spline의 규칙).
ROCKS_TERRAINTOOLS_API Result<void> CopyTerrainSpline(const TerrainSplineNetwork& network,
                                                      const Transform& componentToWorld,
                                                      uint32 segment,
                                                      SplineComponent& spline) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
