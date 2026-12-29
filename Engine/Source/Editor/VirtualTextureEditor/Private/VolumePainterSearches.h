#pragma once

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "VolumePainterQuery.h"
#include "VolumePainterSearch.h"
#include "VolumePainterState.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Result.h>
#include <Object/ObjectHandle.h>

namespace rocks {

class World;

} // namespace rocks

namespace rocks::editor {

// 볼륨마다의 찾기를 기억하고, 한 차례에 볼 Actor의 수를 나눠 준다(Docs/Design/VirtualTexture
// 9.1.3절). 행을 다시 만들어도 찾던 것을 이어 간다. 볼륨을 많이 골라도 한 차례의 일은 늘지 않는다.
//
// 사용 예:
//   painters.BeginRound();
//   for (볼륨마다) { auto state = painters.Step(world, volume, query); }
class VolumePainterSearches {
public:
    // 이보다 많아지면 가장 오래전에 더한 것을 잊는다. Inspector가 한꺼번에 받는 대상의 상한과 같다.
    static constexpr usize Capacity = 1024;
    // 한 차례에 모든 찾기가 보는 Actor의 상한이다. 찾아 둔 Actor를 확인하는 것은 세지 않는다.
    static constexpr usize ActorsPerRound = 500;

    VolumePainterSearches() noexcept;

    // 새 차례다. World가 바뀌었을 수 있으면 부른다. actorsPerRound는 시험이 줄인다.
    void BeginRound(usize actorsPerRound = ActorsPerRound) noexcept;

    // volume의 찾기를 잇는다. 훑은 횟수가 가장 적은 것부터 몫을 준다. 몫이 없으면 앞의 답이다.
    // 오류: VolumePainterSearch::Step의 것, 할당 실패.
    Result<VolumePainterState> Step(World& world, ObjectHandle volume,
                                    const VolumePainterQuery& query) noexcept;

private:
    struct Entry {
        ObjectHandle volume;
        VolumePainterSearch search;
    };

    // volume의 찾기다. 처음이면 만든다. 다음 Find까지 유효하다.
    Result<VolumePainterSearch*> Find(ObjectHandle volume) noexcept;

    Array<Entry> entries_;
    // 앞에서 찾은 칸의 다음이다. 볼륨은 차례마다 같은 순서로 온다.
    usize nextEntry_ = 0;
    // 이 차례의 Actor다. 처음 쓸 때 모은다.
    Array<ObjectHandle> actors_;
    bool areActorsListed_ = false;
    usize budget_ = 0;
    // 찾지 못한 것들의 가장 적은 훑은 횟수다. 앞 차례의 것보다 많이 훑은 찾기는 기다린다.
    uint32 fewestPasses_ = NumericLimits<uint32>::Max();
    uint32 nextFewestPasses_ = NumericLimits<uint32>::Max();
};

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
