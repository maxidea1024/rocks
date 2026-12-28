#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainChangeSink;
class World;
struct TerrainLayerOpsStack;

// 모든 component의 모든 edit layer에서 from의 weight 평면을 to로 옮긴다(Docs/Design/Terrain
// 8.10.4절). to가 null이면 뺀다. to의 평면이 이미 있으면 두 weight를 더해 255에서 자르고 from을
// 뺀다. spline layer는 건너뛰고 그 갱신을 요청한다. 기록이 모두 성공한 뒤에 바꾸고, 바뀌면 지형
// 전체의 weight 병합을 예약한다. 결과는 바뀌었는지다. from은 null이 아니고 to와 다르다(계약). 오류:
// 진행 중 편집 Busy, 묶음 열기, 기록, 병합 예약의 오류(Error 로그). 예:
//   auto moved = TerrainMoveWeightPlanes(world, stack, oldInfo, newInfo, sink, "layer info
//   change");
Result<bool> TerrainMoveWeightPlanes(World& world, const TerrainLayerOpsStack& stack,
                                     const AssetId& from, const AssetId& to,
                                     TerrainChangeSink& sink, StringView operation) noexcept;

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
