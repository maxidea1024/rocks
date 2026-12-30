#pragma once

#include <Tags/TagQueryExpressionType.h>

namespace rocks::tags {

// 질의 식 종류의 뜻이다: 견준 답이 stopOn이면 바로 결과가 !start이고, 끝까지 아니면 start다.
struct TagQueryRule {
    bool known = false;
    // 안쪽 식을 견준다(거짓이면 태그).
    bool expressions = false;
    bool exact = false;
    bool stopOn = false;
    bool start = false;
};

constexpr TagQueryRule TagQueryRuleOf(TagQueryExpressionType type) noexcept {
    switch (type) {
    case TagQueryExpressionType::AnyTagsMatch:
        return {.known = true, .stopOn = true, .start = false};
    case TagQueryExpressionType::AllTagsMatch:
        return {.known = true, .stopOn = false, .start = true};
    case TagQueryExpressionType::NoTagsMatch:
        return {.known = true, .stopOn = true, .start = true};
    case TagQueryExpressionType::AnyExprMatch:
        return {.known = true, .expressions = true, .stopOn = true, .start = false};
    case TagQueryExpressionType::AllExprMatch:
        return {.known = true, .expressions = true, .stopOn = false, .start = true};
    case TagQueryExpressionType::NoExprMatch:
        return {.known = true, .expressions = true, .stopOn = true, .start = true};
    case TagQueryExpressionType::AnyTagsExactMatch:
        return {.known = true, .exact = true, .stopOn = true, .start = false};
    case TagQueryExpressionType::AllTagsExactMatch:
        return {.known = true, .exact = true, .stopOn = false, .start = true};
    case TagQueryExpressionType::None:
        break;
    }

    return {};
}

} // namespace rocks::tags
