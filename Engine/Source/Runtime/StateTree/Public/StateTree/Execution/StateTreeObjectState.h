#pragma once

#include <Base/Types.h>

namespace rocks {

// StateTreeObjectAccess가 본 객체의 상태다(Docs/Design/StateTree 11.11절).
enum class StateTreeObjectState : uint8 {
    // 살아 있다.
    Alive,
    // 없다: 빈 참조, 파괴를 요청했거나 회수한 객체.
    Missing,
    // 볼 수 없었다: 다른 스레드·다른 문맥, 종료한 Registry, GC 중. 있는지 없는지 모른다.
    Denied
};

} // namespace rocks
