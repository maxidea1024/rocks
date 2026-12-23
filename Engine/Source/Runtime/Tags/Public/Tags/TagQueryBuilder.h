#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Result.h>
#include <Tags/Tag.h>
#include <Tags/TagQuery.h>
#include <Tags/TagQueryExpressionType.h>

namespace rocks::tags {

// 태그 질의를 만든다(UE FGameplayTagQueryExpression — Docs/Design/TagDictionary.ko.md 8절). 식을
// Begin으로 열고 End로 닫는다. 첫 오류를 기억하므로 결과는 Finish에서 한 번만 본다.
//
// 사용 예(Team.Red이고 Status.Stunned는 아님):
//   TagQuery query(allocator);
//   auto built = TagQueryBuilder(query)
//                    .Begin(TagQueryExpressionType::AllExprMatch)
//                    .Begin(TagQueryExpressionType::AllTagsMatch).Add(red).End()
//                    .Begin(TagQueryExpressionType::NoTagsMatch).Add(stunned).End()
//                    .End()
//                    .Finish();
class ROCKS_TAGS_API TagQueryBuilder {
public:
    // query를 비우고 채운다. query는 이 builder보다 오래 산다.
    explicit TagQueryBuilder(TagQuery& query) noexcept;

    TagQueryBuilder(const TagQueryBuilder&) = delete;
    TagQueryBuilder& operator=(const TagQueryBuilder&) = delete;

    // 식을 연다. 처음 여는 식이 뿌리이고, 그 뒤는 열려 있는 Expr 식의 안쪽 식이다.
    TagQueryBuilder& Begin(TagQueryExpressionType type) noexcept;

    // 열려 있는 Tags 식에 태그를 더한다.
    TagQueryBuilder& Add(const Tag& tag) noexcept;
    TagQueryBuilder& Add(Span<const Tag> tags) noexcept;

    TagQueryBuilder& End() noexcept;

    // 첫 오류다. 오류면 query는 비어 있다: 할당 실패(OutOfMemory), 잘못 쓴 것(InvalidArgument —
    // None 식, 둘째 뿌리, Tags 식 안의 식, Expr 식의 태그, 빈 Tag, MaxTagQueryDepth 넘침, 닫지
    // 않거나 더 닫은 식). 식을 하나도 열지 않으면 빈 질의로 성공이다.
    Result<void> Finish() noexcept;

private:
    void Fail(ErrorCode code) noexcept;

    TagQuery& query_;
    // 열려 있는 식의 번호다(바깥 식부터).
    uint32 open_[MaxTagQueryDepth]{};
    usize depth_ = 0;
    ErrorCode error_ = ErrorCode::None;
};

// 태그만 견주는 식 하나짜리 질의를 만든다(UE MakeQuery_MatchAnyTags 등).
//
// 사용 예: TryMakeTagQuery(TagQueryExpressionType::AnyTagsMatch, enemies.tags.View(), query)
// 오류: TagQueryBuilder::Finish와 같다(type은 Tags 식이어야 한다).
ROCKS_TAGS_API Result<void> TryMakeTagQuery(TagQueryExpressionType type, Span<const Tag> tags,
                                            TagQuery& query) noexcept;

} // namespace rocks::tags
