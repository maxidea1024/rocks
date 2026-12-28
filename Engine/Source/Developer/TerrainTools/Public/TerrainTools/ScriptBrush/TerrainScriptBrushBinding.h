#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushPlace.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushProblem.h>

namespace rocks {

class World;

// 스크립트 brush(TerrainBrush)를 지형의 edit layer에 붙이고 떼고 검사한다(Docs/Design/Terrain
// 18.9절). 에디터는 새 brush를 스스로 붙이므로(TerrainScriptBrushPlacement), 이것은 다른 layer로
// 옮기거나 명령줄에서 만든 brush를 붙일 때 쓴다. World의 게임 스레드에서 부르고, 부르는 동안
// brush나 지형을 빌리고 있지 않아야 한다. 필드 쓰기는 EditObjects(출처 Tool)라 열린 Transaction이
// 기록한다.
//
// 사용 예:
//   auto problem = TerrainScriptBrushBinding::Bind(world, brush, {.terrain = owner, .layer =
//   guid}); if (problem && problem.Value() != TerrainScriptBrushProblem::None) {
//       Log::Warning(LogMine, "{Reason}", TerrainScriptBrushProblemReason(problem.Value()));
//   }
class ROCKS_TERRAINTOOLS_API TerrainScriptBrushBinding {
public:
    TerrainScriptBrushBinding() = delete;

    // brush가 지형에 제대로 붙었는지 본다. World를 바꾸지 않는다. 숨긴 brush의 Unbound는 문제로
    // 보지 않는다. 오류: brush가 World의 스크립트 brush가 아니면 그 읽기 오류, 할당 실패.
    static Result<TerrainScriptBrushProblem> Check(World& world, ObjectHandle brush) noexcept;

    // brush가 가리키는 지형의 주인 Actor다. 가리키지 않거나, 로드되지 않았거나, World에 등록된
    // 지형이 아니면 null이다. 오류는 Check와 같다.
    static Result<ObjectHandle> FindTerrain(World& world, ObjectHandle brush) noexcept;

    // brush를 place에 붙이고 그 layer의 맨 뒤에 둔다. 이미 그 layer의 맨 뒤면 아무것도 쓰지 않는다.
    // 붙일 수 없으면 까닭을 돌려주고 아무것도 바꾸지 않는다: 그 레벨에 지형이 없으면
    // TerrainMissing, 받는 layer가 하나도 없으면 LayerRefusesBrushes다. 로그는 남기지 않는다(까닭은
    // 부르는 쪽이 알린다).
    //
    // 오류: 읽기 오류는 Check와 같고, 필드 쓰기의 실패는 그 오류다(Transaction을 연 쪽이 취소한다).
    static Result<TerrainScriptBrushProblem> Bind(World& world, ObjectHandle brush,
                                                  const TerrainScriptBrushPlace& place) noexcept;

    // brush를 지형에서 뗀다. Actor는 남는다. 이미 붙지 않았으면 아무것도 쓰지 않는다. 오류는 Bind와
    // 같다.
    static Result<void> Detach(World& world, ObjectHandle brush) noexcept;

    // 지형을 새로 만들어 바꿀 때(크기 바꾸기) oldTerrain에 붙은 brush를 모두 newTerrain으로 옮긴다.
    // oldLayers[i]에 붙은 brush는 newLayers[i]에 붙는다. 순서는 그대로다. 둘 다 World에 있는 동안
    // 부른다.
    //
    // 오류: 두 목록의 길이가 다르면 InvalidArgument, brush를 읽거나 쓰지 못하면 원인 Error와 그
    // 오류다. 앞에 옮긴 brush는 되돌리지 않는다.
    static Result<void> Rebind(World& world, ObjectHandle oldTerrain, Span<const Guid> oldLayers,
                               ObjectHandle newTerrain, Span<const Guid> newLayers) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
