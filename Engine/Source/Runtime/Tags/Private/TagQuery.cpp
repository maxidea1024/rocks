#include "TagQueryRules.h"

#include <Core/Diagnostics/Log.h>
#include <Tags/TagIdSet.h>
#include <Tags/TagQuery.h>
#include <Tags/TagValues.h>

// 태그 질의 판정이다(UE FQueryEvaluator — Docs/Design/TagDictionary.ko.md 8절).
namespace rocks::tags {

namespace {

constexpr LogCategory LogTagQuery{"Tags"};

// 질의를 앞에서부터 한 번 훑어 답과 모양을 함께 낸다. 답이 정해져도 끝까지 읽어야 다음 식의 자리를
// 안다. has(tag, exact)는 태그를 가졌는지다.
template <class Has>
class TagQueryWalk {
public:
    TagQueryWalk(const TagQuery& query, Has& has) noexcept : query_(query), has_(has) {
    }

    // 빈 질의가 아니어야 한다.
    bool Run() noexcept {
        const bool answer = Expression(false, 1);
        wellFormed_ = wellFormed_ && expressionAt_ == query_.expressions.Size() &&
                      tagAt_ == query_.tags.Size();
        return wellFormed_ && answer;
    }

    bool IsWellFormed() const noexcept {
        return wellFormed_;
    }

private:
    bool Broken() noexcept {
        wellFormed_ = false;
        return false;
    }

    // skip이면 자리만 옮긴다.
    bool Expression(bool skip, usize depth) noexcept {
        if (expressionAt_ == query_.expressions.Size() || depth > MaxTagQueryDepth) {
            return Broken();
        }

        const TagQueryExpression& expression = query_.expressions[expressionAt_++];
        const TagQueryRule rule = TagQueryRuleOf(expression.type);
        // 남은 것보다 큰 수는 바로 깨진 것이다(손상된 수만큼 돌지 않는다).
        const usize left = rule.expressions ? query_.expressions.Size() - expressionAt_
                                            : query_.tags.Size() - tagAt_;
        if (!rule.known || expression.count > left) {
            return Broken();
        }

        bool stopped = false;
        for (uint32 index = 0; index < expression.count && wellFormed_; ++index) {
            const bool answer = rule.expressions ? Expression(skip || stopped, depth + 1)
                                                 : NextTag(skip || stopped, rule.exact);
            stopped = stopped || answer == rule.stopOn;
        }

        return stopped ? !rule.start : rule.start;
    }

    bool NextTag(bool skip, bool exact) noexcept {
        const Tag& tag = query_.tags[tagAt_++];
        return !skip && has_(tag, exact);
    }

    const TagQuery& query_;
    Has& has_;
    usize expressionAt_ = 0;
    usize tagAt_ = 0;
    bool wellFormed_ = true;
};

template <class Has>
bool Evaluate(const TagQuery& query, Has&& has) noexcept {
    if (query.IsEmpty()) {
        return false;
    }

    TagQueryWalk walk(query, has);
    const bool answer = walk.Run();
    if (!walk.IsWellFormed()) {
        Log::Error(LogTagQuery,
                   "The tag query is malformed ({Expressions} expressions, {Tags} tags) and "
                   "matches nothing",
                   query.expressions.Size(), query.tags.Size());
    }

    return answer;
}

} // namespace

bool IsWellFormed(const TagQuery& query) noexcept {
    if (query.IsEmpty()) {
        return true;
    }

    auto has = [](const Tag&, bool) noexcept { return false; };
    TagQueryWalk walk(query, has);
    (void)walk.Run();
    return walk.IsWellFormed();
}

bool MatchesQuery(const TagQuery& query, const TagIdSet& set) noexcept {
    return Evaluate(query, [&](const Tag& tag, bool exact) noexcept {
        const TagId id = Resolve(set.Dictionary(), tag);
        return exact ? set.HasExact(id) : set.Has(id);
    });
}

bool MatchesQuery(const TagDictionary& dictionary, const TagQuery& query,
                  const TagSet& tags) noexcept {
    return Evaluate(query, [&](const Tag& tag, bool exact) noexcept {
        const TagId id = Resolve(dictionary, tag);
        return exact ? HasTagExact(dictionary, tags, id) : HasTag(dictionary, tags, id);
    });
}

} // namespace rocks::tags
