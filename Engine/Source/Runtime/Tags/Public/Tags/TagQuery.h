#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Meta/Annotations.h>
#include <Tags/Tag.h>
#include <Tags/TagQueryExpression.h>

namespace rocks::tags {

class TagDictionary;
class TagIdSet;

// 질의 식을 겹칠 수 있는 깊이다(뿌리가 1).
inline constexpr usize MaxTagQueryDepth = 32;

// 저장하는 태그 질의다(UE FGameplayTagQuery — Docs/Design/TagDictionary.ko.md 8절). "Team.Red이고
// Status.Stunned는 아님" 같은 조건을 데이터로 둔다. 비면 어느 집합에도 맞지 않는다.
//
// 식은 뿌리부터 앞 순서로 늘어놓고, 태그는 Tags 식이 나오는 순서로 이어 붙인다. 손으로 채우지 말고
// TagQueryBuilder(Tags/TagQueryBuilder.h)로 만든다.
//
// 사용 예:
//   ROCKS_PROPERTY(Edit, Category = "Rule") tags::TagQuery targets;
//   if (MatchesQuery(targets, state)) { ... }        // state는 TagIdSet
ROCKS_STRUCT()
struct TagQuery {
    ROCKS_GENERATED_BODY()

    explicit TagQuery(Allocator& allocator) noexcept : expressions(allocator), tags(allocator) {
    }

    bool IsEmpty() const noexcept {
        return expressions.IsEmpty() && tags.IsEmpty();
    }

    ROCKS_PROPERTY(Edit, Category = "Query") Array<TagQueryExpression> expressions;
    ROCKS_PROPERTY(Edit, Category = "Query") Array<Tag> tags;
};

// 비었거나 모양이 맞는 질의인지다: 식의 종류를 알고, 수가 식·태그와 꼭 맞고, 깊이가
// MaxTagQueryDepth 이하다. 데이터를 받는 쪽(컴파일·적재)이 확인한다.
ROCKS_TAGS_API bool IsWellFormed(const TagQuery& query) noexcept;

// set이 질의에 맞는지다(UE FGameplayTagQuery::Matches). 사전에 없는 태그는 아무도 갖지 않은 것으로
// 본다. 빈 질의는 거짓이다. 깨진 질의는 Error를 남기고 거짓이다. 질의의 태그마다 사전에서 id를
// 찾는다. 스레드: set·query를 바꾸지 않는 동안 함께 읽어도 된다.
ROCKS_TAGS_API bool MatchesQuery(const TagQuery& query, const TagIdSet& set) noexcept;

// 저장 값 tags로 견준다. 질의의 태그마다 tags를 모두 훑으므로 큰 집합은 TagIdSet으로 바꿔 견준다.
ROCKS_TAGS_API bool MatchesQuery(const TagDictionary& dictionary, const TagQuery& query,
                                 const TagSet& tags) noexcept;

} // namespace rocks::tags
