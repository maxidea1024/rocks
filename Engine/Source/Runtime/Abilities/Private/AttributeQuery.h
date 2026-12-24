#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Tags/TagIdSet.h>

namespace rocks::detail {

// 잡은 수치를 읽을 때의 조건이다(UE FAggregatorEvaluateParameters — Docs/Design/Abilities 3.3절).
// 읽는 효과의 태그로 변경의 태그 조건을 본다. 그래서 "언데드를 때릴 때만 공격력 +10"이 된다.
struct AttributeQuery {
    // 읽는 효과가 잡은 원본과 대상의 태그다.
    const tags::TagIdSet& sourceTags;
    const tags::TagIdSet& targetTags;
    // 변경을 준 효과의 원본과 대상이 이 태그를 모두 가졌을 때만 더한다. null이거나 비면 모두
    // 더한다.
    const tags::TagIdSet* sourceFilter = nullptr;
    const tags::TagIdSet* targetFilter = nullptr;
    // 더하는 마지막 단계다. 범위 밖이면 끝까지다.
    uint8 lastChannel = NumericLimits<uint8>::Max();
};

} // namespace rocks::detail
