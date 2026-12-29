#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VolumePainterQuery.h"
#include "VolumePainterState.h"

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 볼륨 하나의 범위에 그리는 물체가 있는지를 여러 번에 나눠 찾는다(Docs/Design/VirtualTexture
// 9.1.3절). 찾은 Actor를 기억하므로 있는 동안에는 그것만 본다. 없다는 답은 모두 본 뒤에 한다. 그
// 뒤에도 불러 주면 다시 훑는다. 편집이 아닌 변화(메시를 읽음 등)를 따라가기 위해서다.
//
// 사용 예(여러 볼륨은 VolumePainterSearches가 몫을 나눈다):
//   usize budget = 500;
//   auto state = search.Step(world, query, actors, budget);
//   if (state && state.Value() == VolumePainterState::None) { ... }
class VolumePainterSearch {
public:
    // actors의 다음 것을 budget개까지 보고, 본 만큼 budget에서 뺀다. actors는
    // World::ForEachActor의 차례다. query나 actors의 수가 앞과 다르면 처음부터 찾는다. 읽지 못하는
    // Actor(지우는 중인 것)는 그리지 않는 것으로 본다. 오류: 할당 실패, 물체를 읽지 못함.
    Result<VolumePainterState> Step(World& world, const VolumePainterQuery& query,
                                    Span<const ObjectHandle> actors, usize& budget) noexcept;

    // 처음부터 찾은 뒤로 끝까지 훑은 횟수다. 0이면 아직 답을 모르거나 찾았다.
    uint32 Passes() const noexcept {
        return passes_;
    }

private:
    void Restart() noexcept;

    VolumePainterQuery query_;
    ObjectHandle painter_;
    usize actorCount_ = 0;
    usize nextActor_ = 0;
    uint32 passes_ = 0;
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
