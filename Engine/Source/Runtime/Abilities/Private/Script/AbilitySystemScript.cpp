#include "AbilitySystemScript.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Script/AbilityScriptEffectQuery.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagQueryBuilder.h>
#include <Tags/TagRequirements.h>

namespace rocks::detail {

namespace {

// chosen 가운데 하나라도 가졌으면 맞는 조건이다. 비면 out은 그대로다.
Result<void> ReadAnyTags(const tags::TagSet& chosen, Allocator& allocator,
                         tags::ResolvedTagRequirements& out) noexcept {
    if (chosen.tags.IsEmpty()) {
        return Result<void>::Success();
    }

    tags::TagRequirements requirements(allocator);
    if (auto made = tags::TryMakeTagQuery(tags::TagQueryExpressionType::AnyTagsMatch,
                                          chosen.tags.View(), requirements.query);
        !made) {
        return made;
    }

    const auto unknown = out.Read(requirements);
    if (!unknown) {
        return Result<void>::Failure(unknown.Error());
    }

    return unknown.Value() == 0 ? Result<void>::Success()
                                : Result<void>::Failure(ErrorCode::InvalidArgument);
}

} // namespace

Result<AbilityEffectQuery>
AbilitySystemScript::EffectQuery(const AbilitySystemComponent& component,
                                 const AbilityScriptEffectQuery& query) noexcept {
    using Read = Result<AbilityEffectQuery>;
    auto made = component.MakeEffectQuery();
    if (!made) {
        return made;
    }

    // 패키지 안의 하위 객체는 효과가 아니다.
    if (!query.effectAsset.objectPath.IsEmpty()) {
        return Read::Failure(ErrorCode::InvalidArgument);
    }

    World& world = component.GetWorld();
    Allocator& allocator = world.Objects().ObjectAllocator();
    AbilityEffectQuery& read = made.Value();
    struct TagSlot {
        const tags::TagSet& from;
        tags::ResolvedTagRequirements& to;
    };

    const TagSlot slots[] = {{query.owningTags, read.owningTags},
                             {query.assetTags, read.assetTags},
                             {query.sourceTags, read.sourceTags}};
    for (const TagSlot& slot : slots) {
        if (auto copied = ReadAnyTags(slot.from, allocator, slot.to); !copied) {
            return Read::Failure(copied.Error());
        }
    }

    if (!query.attribute.IsNull()) {
        const auto key = Key(world, query.attribute);
        if (!key) {
            return Read::Failure(key.Error());
        }

        read.attribute = key.Value();
    }

    read.effect = query.effectAsset.asset;
    read.instigator = query.instigator.Handle();
    read.sourceObject = query.sourceObject.Handle();
    read.all = query.matchAll;
    return made;
}

} // namespace rocks::detail
