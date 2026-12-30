#include "TagQueryRules.h"

#include <Tags/TagQueryBuilder.h>

// 태그 질의 만들기다(Docs/Design/TagDictionary.ko.md 8절).
namespace rocks::tags {

TagQueryBuilder::TagQueryBuilder(TagQuery& query) noexcept : query_(query) {
    query_.expressions.Clear();
    query_.tags.Clear();
}

TagQueryBuilder& TagQueryBuilder::Begin(TagQueryExpressionType type) noexcept {
    if (error_ != ErrorCode::None) {
        return *this;
    }

    const bool root = query_.expressions.IsEmpty();
    // 뿌리는 하나이고, 안쪽 식은 열려 있는 Expr 식에만 든다.
    const bool placed =
        root ||
        (depth_ != 0 && TagQueryRuleOf(query_.expressions[open_[depth_ - 1]].type).expressions);
    if (!TagQueryRuleOf(type).known || !placed || depth_ == MaxTagQueryDepth) {
        Fail(ErrorCode::InvalidArgument);
        return *this;
    }

    const uint32 index = static_cast<uint32>(query_.expressions.Size());
    if (auto pushed = query_.expressions.TryPushBack(TagQueryExpression{type, 0}); !pushed) {
        Fail(pushed.Error());
        return *this;
    }

    if (!root) {
        ++query_.expressions[open_[depth_ - 1]].count;
    }

    open_[depth_++] = index;
    return *this;
}

TagQueryBuilder& TagQueryBuilder::Add(const Tag& tag) noexcept {
    return Add(Span<const Tag>(&tag, 1));
}

TagQueryBuilder& TagQueryBuilder::Add(Span<const Tag> tags) noexcept {
    if (error_ != ErrorCode::None) {
        return *this;
    }

    if (depth_ == 0 || TagQueryRuleOf(query_.expressions[open_[depth_ - 1]].type).expressions) {
        Fail(ErrorCode::InvalidArgument);
        return *this;
    }

    for (const Tag& tag : tags) {
        if (tag.id == Guid{}) {
            Fail(ErrorCode::InvalidArgument);
            return *this;
        }

        if (auto pushed = query_.tags.TryPushBack(tag); !pushed) {
            Fail(pushed.Error());
            return *this;
        }

        ++query_.expressions[open_[depth_ - 1]].count;
    }

    return *this;
}

TagQueryBuilder& TagQueryBuilder::End() noexcept {
    if (error_ != ErrorCode::None) {
        return *this;
    }

    if (depth_ == 0) {
        Fail(ErrorCode::InvalidArgument);
        return *this;
    }

    --depth_;
    return *this;
}

Result<void> TagQueryBuilder::Finish() noexcept {
    if (error_ == ErrorCode::None && depth_ != 0) {
        Fail(ErrorCode::InvalidArgument);
    }

    return error_ == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(error_);
}

void TagQueryBuilder::Fail(ErrorCode code) noexcept {
    error_ = code;
    query_.expressions.Clear();
    query_.tags.Clear();
}

Result<void> TryMakeTagQuery(TagQueryExpressionType type, Span<const Tag> tags,
                             TagQuery& query) noexcept {
    return TagQueryBuilder(query).Begin(type).Add(tags).End().Finish();
}

} // namespace rocks::tags
