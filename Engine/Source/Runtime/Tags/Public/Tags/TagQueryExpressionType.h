#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::tags {

// 태그 질의 식의 종류다(UE EGameplayTagQueryExprType — 값 순서 그대로, Docs/Design/
// TagDictionary.ko.md 8절). Tags 식은 태그를, Expr 식은 안쪽 식을 견준다. "가진다"는 하위 태그를
// 가진 것도 포함하고, Exact만 그 태그 자신을 가져야 한다.
ROCKS_ENUM()
enum class TagQueryExpressionType : uint8 {
    // 정하지 않은 식이다(질의에 쓰면 깨진 질의다).
    None = 0,
    // 하나라도 가지면 참이다(빈 목록은 거짓).
    AnyTagsMatch,
    // 모두 가지면 참이다(빈 목록은 참).
    AllTagsMatch,
    // 하나도 가지지 않으면 참이다(빈 목록은 참).
    NoTagsMatch,
    // 안쪽 식이 하나라도 참이면 참이다(빈 목록은 거짓).
    AnyExprMatch,
    // 안쪽 식이 모두 참이면 참이다(빈 목록은 참).
    AllExprMatch,
    // 안쪽 식이 하나도 참이 아니면 참이다(빈 목록은 참).
    NoExprMatch,
    // 하나라도 그 태그 자신을 가지면 참이다(빈 목록은 거짓).
    AnyTagsExactMatch,
    // 모두 그 태그 자신을 가지면 참이다(빈 목록은 참).
    AllTagsExactMatch
};

} // namespace rocks::tags
