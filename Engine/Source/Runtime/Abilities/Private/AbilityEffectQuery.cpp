#include "EffectQueryMatch.h"
#include "EffectSpecState.h"

#include <Abilities/AbilityEffectQuery.h>

namespace rocks {

AbilityEffectQuery AbilityEffectQuery::All(const tags::TagDictionary& dictionary,
                                           Allocator& allocator) noexcept {
    AbilityEffectQuery query(dictionary, allocator);
    query.all = true;
    return query;
}

bool AbilityEffectQuery::IsEmpty() const noexcept {
    return !all && owningTags.IsEmpty() && assetTags.IsEmpty() && sourceTags.IsEmpty() &&
           !attribute.IsValid() && effect.IsNull() && sourceObject.IsNull() && instigator.IsNull();
}

Result<void> AbilityEffectQuery::TryCopyFrom(const AbilityEffectQuery& source) noexcept {
    if (this == &source) {
        return Result<void>::Success();
    }

    // 빈 조건은 사전이 달라도 된다.
    const auto copy = [](tags::ResolvedTagRequirements& to,
                         const tags::ResolvedTagRequirements& from) noexcept {
        return to.IsEmpty() && from.IsEmpty() ? Result<void>::Success() : to.TryCopyFrom(from);
    };
    if (auto copied = copy(owningTags, source.owningTags); !copied) {
        return copied;
    }

    if (auto copied = copy(assetTags, source.assetTags); !copied) {
        return copied;
    }

    if (auto copied = copy(sourceTags, source.sourceTags); !copied) {
        return copied;
    }

    attribute = source.attribute;
    effect = source.effect;
    sourceObject = source.sourceObject;
    instigator = source.instigator;
    all = source.all;
    ignored.Clear();
    return ignored.TryAppend(source.ignored.View());
}

namespace detail {

namespace {

// 효과의 태그 own에 적용 값에만 더한 태그까지 합쳐 견준다. 더한 것이 없으면 할당하지 않는다.
Result<bool> MatchesTags(const tags::ResolvedTagRequirements& conditions, const tags::TagIdSet& own,
                         const tags::TagIdSet& added, const tags::TagIdSet* alsoAdded,
                         Allocator& allocator) noexcept {
    using Matched = Result<bool>;
    if (conditions.IsEmpty()) {
        return Matched::Success(true);
    }

    if (added.IsEmpty() && (alsoAdded == nullptr || alsoAdded->IsEmpty())) {
        return Matched::Success(conditions.Matches(own));
    }

    tags::TagIdSet all(own.Dictionary(), allocator);
    if (auto copied = all.TryCopyFrom(own); !copied) {
        return Matched::Failure(copied.Error());
    }

    const tags::TagIdSet* const more[] = {&added, alsoAdded};
    for (const tags::TagIdSet* const set : more) {
        if (set == nullptr) {
            continue;
        }

        for (const tags::TagId tag : set->Tags()) {
            if (auto joined = all.TryAdd(tag); !joined) {
                return Matched::Failure(joined.Error());
            }
        }
    }

    return Matched::Success(conditions.Matches(all));
}

bool Modifies(const AbilityEffectTemplate& data, const AttributeKey& attribute) noexcept {
    for (const EffectModifierTemplate& modifier : data.modifiers) {
        if (modifier.attribute == attribute) {
            return true;
        }
    }

    return false;
}

} // namespace

bool ReadsOtherDictionary(const AbilityEffectQuery& query,
                          const tags::TagDictionary* dictionary) noexcept {
    const tags::ResolvedTagRequirements* const conditions[] = {&query.owningTags, &query.assetTags,
                                                               &query.sourceTags};
    for (const tags::ResolvedTagRequirements* const condition : conditions) {
        if (!condition->IsEmpty() && &condition->Required().Dictionary() != dictionary) {
            return true;
        }
    }

    return false;
}

Result<bool> MatchesQuery(const AbilityEffectQuery& query, const EffectSpecState& spec,
                          const AbilityEffectHandle& effect, Allocator& allocator) noexcept {
    using Matched = Result<bool>;
    const AbilityEffectTemplate& data = spec.Effect();
    const AbilityEffectContext& context = spec.context;
    if (query.IsEmpty() || (!effect.IsNull() && query.ignored.Contains(effect)) ||
        (!query.effect.IsNull() && !(query.effect == data.asset)) ||
        (!query.sourceObject.IsNull() && !(query.sourceObject == context.sourceObject)) ||
        (!query.instigator.IsNull() && !(query.instigator == context.instigator)) ||
        (query.attribute.IsValid() && !Modifies(data, query.attribute))) {
        return Matched::Success(false);
    }

    if (ReadsOtherDictionary(query, &spec.Effects()->Dictionary())) {
        return Matched::Failure(ErrorCode::InvalidArgument);
    }

    if (!query.sourceTags.IsEmpty() && !query.sourceTags.Matches(spec.SourceTags())) {
        return Matched::Success(false);
    }

    auto matched =
        MatchesTags(query.assetTags, data.assetTags, spec.AddedAssetTags(), nullptr, allocator);
    if (!matched || !matched.Value()) {
        return matched;
    }

    return MatchesTags(query.owningTags, data.owningTags, spec.AddedAssetTags(), &spec.grantedTags,
                       allocator);
}

bool HasAnyOwningTag(const EffectSpecState& spec, const tags::TagIdSet& tags) noexcept {
    return spec.Effect().owningTags.HasAny(tags) || spec.AddedAssetTags().HasAny(tags) ||
           spec.grantedTags.HasAny(tags);
}

} // namespace detail

} // namespace rocks
