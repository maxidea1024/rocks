#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class TerrainChangeSink;
class World;
struct TerrainSettings;

// 새로 생긴 지형 패치의 처음 설정이다(Docs/Design/Terrain 15.7절 "처음 붙이기" — UE
// ULandscapePatchComponent::OnComponentCreated). 에디터가 패치를 만든 Transaction을 닫기 직전에
// 부른다. World의 게임 스레드에서 부른다.
class ROCKS_TERRAINTOOLS_API TerrainPatchPlacement {
public:
    TerrainPatchPlacement() = delete;

    // created 가운데 World에 등록된 패치만 설정하고 설정한 수를 돌려준다. 다른 객체, 이미 지운
    // 객체, 저장하지 않는 Actor(끌어 놓기의 미리 보기)의 패치는 건너뛴다.
    //
    // - 처음 놓인 패치(IsPlaced가 거짓): TerrainPatchBinding::Bind로 붙이고, 우선순위를
    //   PriorityInitialization대로 정하고, 원 패치면 소유 Actor의 경계 바닥 가운데로 옮겨 그 경계를
    //   덮는 반지름을 준 뒤 IsPlaced를 참으로 쓴다. 경계가 없으면 크기와 자리는 그대로다. 붙일
    //   지형이 없거나 layer 수가 상한이면 Warning을 남기고 나머지를 한다.
    // - 복사본(IsPlaced가 참): 붙이고 우선순위를 정한다. 크기와 자리는 그대로다. 이미 붙은 곳이
    //   맞으면 붙이기는 아무것도 쓰지 않는다. 여럿이면 원래 우선순위가 낮은 것부터 한다. 붙은
    //   지형의 주인도 created에 있으면(지형과 함께 복제) 우선순위를 그대로 둔다: 다시 정하면
    //   패치끼리의 앞뒤가 바뀌어 땅의 모양이 달라진다(19장 TND72).
    //
    // 오류: 패치 하나의 실패는 원인 Error를 남기고 나머지를 계속한 뒤 첫 오류를 돌려준다. 실패한 새
    // 패치는 IsPlaced가 거짓으로 남는다.
    //
    // 사용 예:
    //   auto placed = TerrainPatchPlacement::PlaceCreated(world, created.View(), settings, sink);
    static Result<usize> PlaceCreated(World& world, Span<const ObjectHandle> created,
                                      const TerrainSettings& settings,
                                      TerrainChangeSink& sink) noexcept;
};

} // namespace rocks

#endif // ROCKS_WITH_EDITOR_DATA
