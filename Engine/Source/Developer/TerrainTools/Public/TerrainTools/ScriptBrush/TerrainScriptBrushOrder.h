#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/World/TerrainEditLayerRefusal.h>

namespace rocks {

class World;

// edit layer 하나에 붙은 스크립트 brush의 차례다(Docs/Design/Terrain 18.9절). 앞의 것이 먼저
// 그리고, 뒤의 것은 앞의 결과를 받아 그린다. World의 게임 스레드에서 부르고, 부르는 동안 brush나
// 지형을 빌리고 있지 않아야 한다.
//
// 사용 예(첫 brush를 맨 뒤로):
//   Array<ObjectHandle> brushes(allocator);
//   if (auto listed = TerrainScriptBrushOrder::List(world, terrain, layer, brushes);
//       listed && brushes.Size() > 1) {
//       auto moved = TerrainScriptBrushOrder::Move(world, brushes[0], brushes.Size() - 1);
//   }
class ROCKS_TERRAINTOOLS_API TerrainScriptBrushOrder {
public:
    TerrainScriptBrushOrder() = delete;

    // 지형의 주인 terrain의 layer에 붙은 brush를 그리는 차례로 out에 담는다. 숨긴 것도 들고, 다른
    // 레벨에 있는 것은 들지 않는다. layer가 지형에 없으면 비었다. 오류: brush를 읽지 못한 오류,
    // 할당 실패(out은 일부만 찼을 수 있다).
    static Result<void> List(World& world, ObjectHandle terrain, const Guid& layer,
                             Array<ObjectHandle>& out) noexcept;

    // brush의 차례를 바꿀 수 있는지다. layer가 잠겼으면 Locked다(UE의 끌기와 같다). 오류: brush가
    // 붙지 않았거나 그 지형이나 layer가 없으면 NotFound, 읽기 오류.
    static Result<TerrainEditLayerRefusal> CanMove(World& world, ObjectHandle brush) noexcept;

    // brush를 그 layer의 index번째로 옮긴다(빼고 다시 넣는다 — UE ReorderLayerBrush). layer의 brush
    // 번호를 0부터 다시 매기고, 바뀐 것만 EditObjects(출처 Tool)로 쓴다. 결과는 차례가
    // 바뀌었는지다.
    //
    // 오류: 오류는 CanMove와 같고, 잠긴 layer는 InvalidArgument와 Warning, index가 brush의 수
    // 이상이면 InvalidArgument와 Error, 쓰기의 실패는 원인 Error와 그 오류다(Transaction을 연 쪽이
    // 취소한다).
    static Result<bool> Move(World& world, ObjectHandle brush, usize index) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
