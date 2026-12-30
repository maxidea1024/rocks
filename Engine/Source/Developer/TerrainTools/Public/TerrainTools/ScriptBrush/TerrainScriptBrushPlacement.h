#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>
#include <TerrainTools/ScriptBrush/TerrainScriptBrushPlace.h>

namespace rocks {

class World;

// 새로 생긴 스크립트 brush의 처음 설정이다(Docs/Design/Terrain 18.9절). 에디터가 brush를 만든
// Transaction을 닫기 직전에 부른다. World의 게임 스레드에서 부른다.
class ROCKS_TERRAINTOOLS_API TerrainScriptBrushPlacement {
public:
    TerrainScriptBrushPlacement() = delete;

    // created 가운데 World에 등록된 brush만 설정하고 설정한 수를 돌려준다. 다른 객체, 이미 지운
    // 객체, 저장하지 않는 Actor(끌어 놓기의 미리 보기)는 건너뛴다.
    //
    // - 처음 놓인 brush(IsPlaced가 거짓): 편집 World의 스크립트 구간을 열고
    //   TerrainBrush::CallPlaced를 부른 뒤 place에 붙이고 IsPlaced를 참으로 쓴다. 스크립트의 실패,
    //   붙이지 못한 까닭, 아무것도 바꾸지 않는 brush는 Warning을 남기고 나머지를 한다. 스크립트가
    //   바꾼 자기 필드는 따로 기록하지 않는다: 만들기의 undo가 없애기 직전의 저장 필드를 담고
    //   redo가 그 값으로 다시 만든다. 저장하지 않는 필드는 redo 뒤 처음 값이다.
    // - 복사본(IsPlaced가 참): 원본의 지형과 layer에 붙이고 맨 뒤에 둔다. 여럿이면 원래 순서대로다.
    //   그곳에 붙일 수 없으면(다른 레벨에 붙여 넣었다) 처음 놓인 것처럼 고른다. 붙지 않은 brush의
    //   복사본은 붙지 않은 채로 둔다.
    //
    // 오류: brush 하나의 실패는 원인 Error를 남기고 나머지를 계속한 뒤 첫 오류를 돌려준다.
    //
    // 사용 예(지형 모드에서 고른 layer에 붙인다):
    //   auto placed = TerrainScriptBrushPlacement::PlaceCreated(
    //       world, created.View(), {.terrain = owner, .layer = selectedLayer});
    static Result<usize> PlaceCreated(World& world, Span<const ObjectHandle> created,
                                      const TerrainScriptBrushPlace& place) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
