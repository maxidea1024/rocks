#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>
#include <Tags/TagQueryExpressionType.h>

namespace rocks::tags {

// 태그 질의의 식 하나다(Docs/Design/TagDictionary.ko.md 8절). TagQuery가 식을 뿌리부터 앞 순서로
// 늘어놓으므로 식은 뒤따르는 것의 수만 갖는다.
ROCKS_STRUCT(Atomic)
struct TagQueryExpression {
    ROCKS_GENERATED_BODY()

    ROCKS_PROPERTY(Edit, Category = "Query")
    TagQueryExpressionType type = TagQueryExpressionType::None;
    // Tags 식이면 TagQuery::tags에서 이어 쓰는 태그 수, Expr 식이면 뒤따르는 안쪽 식의 수다.
    ROCKS_PROPERTY(Edit, Category = "Query") uint32 count = 0;

    friend constexpr bool operator==(const TagQueryExpression&,
                                     const TagQueryExpression&) noexcept = default;
};

} // namespace rocks::tags
