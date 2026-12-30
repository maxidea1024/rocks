#pragma once

#include <StateTree/Execution/StateTreeStateTagMatch.h>
#include <Tags/Tag.h>

namespace rocks {

// 시작 상태를 태그로 고르는 인자다(UE FStartParameters::FStateToSelectOverrideArgs —
// Docs/Design/StateTree 5.2절). 맨 위 상태부터 너비 우선으로 찾아 처음 맞는 상태에서 시작한다.
struct StateTreeStartStateOverride {
    // 찾을 태그다. 비어 있으면 찾지 못한 것으로 본다(Start가 Warning 뒤 Failed).
    tags::Tag tag;
    StateTreeStateTagMatch match = StateTreeStateTagMatch::MatchesExact;
};

} // namespace rocks
