#pragma once

#include <Base/Types.h>

namespace rocks {

// 상태 태그 맞추기 방식이다(UE UStateTree::EStateGameplayTagQueryMethod — Docs/Design/StateTree
// 5.2절). 시작 상태를 태그로 고를 때(StateTreeStartStateOverride) 쓴다.
enum class StateTreeStateTagMatch : uint8 {
    // 상태 태그가 찾는 태그와 같거나 그 하위 태그면 맞는다(Foo는 Foo와 Foo.Bar 상태를 찾는다).
    // 태그 사전이 필요하다.
    Includes,
    // 같은 태그만 맞는다(사전 없이 안정 id로 비교한다).
    MatchesExact
};

} // namespace rocks
