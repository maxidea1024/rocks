// Sparks가 부르는 AbilitySystemComponent의 Actor, 수치, 태그, 감시 함수다(Docs/Design/Abilities
// 9.4절).
#include "../AbilitySystemState.h"
#include "AbilityScriptValues.h"
#include "AbilitySystemScript.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/AttributeSet.generated.h>
#include <Tags/TagValues.h>

namespace rocks {

// --- Actor ---

WeakObjectRef<Actor> AbilitySystemComponent::ScriptOwnerActor() const noexcept {
    return WeakObjectRef<Actor>(OwnerActor());
}

WeakObjectRef<Actor> AbilitySystemComponent::ScriptAvatarActor() const noexcept {
    return WeakObjectRef<Actor>(AvatarActor());
}

bool AbilitySystemComponent::ScriptSetActors(WeakObjectRef<Actor> owner,
                                             WeakObjectRef<Actor> avatar) noexcept {
    return detail::AbilitySystemScript::Call("SetActors")
        .Check(SetActors(owner.Handle(), avatar.Handle()));
}

// --- 수치 ---

Optional<AttributeValue>
AbilitySystemComponent::ScriptAttribute(const AttributeRef& attribute) const noexcept {
    const auto key = detail::AbilitySystemScript::Key(GetWorld(), attribute);
    if (!key) {
        detail::AbilitySystemScript::Call("Attribute").Warn(key.Error());
        return {};
    }

    return Attribute(key.Value());
}

Optional<float>
AbilitySystemComponent::ScriptAttributeWithTags(const AttributeRef& attribute,
                                                const tags::TagSet& sourceTags,
                                                const tags::TagSet& targetTags) const noexcept {
    constexpr detail::AbilityScriptCall Call =
        detail::AbilitySystemScript::Call("AttributeWithTags");
    World& world = GetWorld();
    const auto key = detail::AbilitySystemScript::Key(world, attribute);
    const auto source = detail::AbilityScriptValues::ToTags(world, sourceTags);
    const auto target = detail::AbilityScriptValues::ToTags(world, targetTags);
    if (!key || !source || !target) {
        Call.Warn(!key ? key.Error() : !source ? source.Error() : target.Error());
        return {};
    }

    return AttributeWithTags(key.Value(), source.Value(), target.Value());
}

bool AbilitySystemComponent::ScriptSetAttributeBase(const AttributeRef& attribute,
                                                    float value) noexcept {
    const auto key = detail::AbilitySystemScript::Key(GetWorld(), attribute);
    return detail::AbilitySystemScript::Call("SetAttributeBase")
        .Check(key ? SetAttributeBase(key.Value(), value) : Result<void>::Failure(key.Error()));
}

bool AbilitySystemComponent::ScriptApplyToAttribute(const AttributeRef& attribute, AttributeOp op,
                                                    float magnitude) noexcept {
    const auto key = detail::AbilitySystemScript::Key(GetWorld(), attribute);
    return detail::AbilitySystemScript::Call("ApplyToAttribute")
        .Check(key ? ApplyToAttribute(key.Value(), op, magnitude)
                   : Result<void>::Failure(key.Error()));
}

// --- 수치 묶음 ---

WeakObjectRef<AttributeSet>
AbilitySystemComponent::ScriptAddAttributeSet(ClassRef<AttributeSet> type) noexcept {
    const auto added = AddAttributeSet(type.Id());
    if (!added) {
        detail::AbilitySystemScript::Call("AddAttributeSet").Warn(added.Error());
        return {};
    }

    return WeakObjectRef<AttributeSet>(added.Value());
}

WeakObjectRef<AttributeSet>
AbilitySystemComponent::ScriptFindAttributeSet(ClassRef<AttributeSet> type) const noexcept {
    return WeakObjectRef<AttributeSet>(FindAttributeSet(type.Id()));
}

bool AbilitySystemComponent::ScriptRemoveAttributeSet(ClassRef<AttributeSet> type) noexcept {
    return detail::AbilitySystemScript::Call("RemoveAttributeSet")
        .Check(RemoveAttributeSet(type.Id()));
}

// --- 태그 ---

bool AbilitySystemComponent::ScriptHasTag(const tags::Tag& tag) const noexcept {
    return ScriptTagCount(tag) > 0;
}

int32 AbilitySystemComponent::ScriptTagCount(const tags::Tag& tag) const noexcept {
    const auto id = detail::AbilityScriptValues::ToTag(GetWorld(), tag);
    return id ? static_cast<int32>(TagCount(id.Value())) : 0;
}

tags::TagSet AbilitySystemComponent::ScriptOwnedTags() const noexcept {
    tags::TagSet made(*allocator_);
    if (const tags::TagIdSet* const owned = OwnedTags()) {
        (void)detail::AbilitySystemScript::Call("OwnedTags")
            .Check(tags::TryFromTagIdSet(*owned, made));
    }

    return made;
}

bool AbilitySystemComponent::ScriptAddLooseTag(const tags::Tag& tag) noexcept {
    const auto id = detail::AbilityScriptValues::ToTag(GetWorld(), tag);
    return detail::AbilitySystemScript::Call("AddLooseTag")
        .Check(id ? AddLooseTag(id.Value()) : Result<void>::Failure(id.Error()));
}

bool AbilitySystemComponent::ScriptRemoveLooseTag(const tags::Tag& tag) noexcept {
    const auto id = detail::AbilityScriptValues::ToTag(GetWorld(), tag);
    return detail::AbilitySystemScript::Call("RemoveLooseTag")
        .Check(id ? RemoveLooseTag(id.Value()) : Result<void>::Failure(id.Error()));
}

// --- 감시 ---

WeakObjectRef<AttributeWatch>
AbilitySystemComponent::ScriptWatchAttribute(const AttributeRef& attribute) noexcept {
    using Watched = Result<WeakObjectRef<AttributeWatch>>;
    const auto key = detail::AbilitySystemScript::Key(GetWorld(), attribute);
    return detail::AbilitySystemScript::Call("WatchAttribute")
        .Object(!key     ? Watched::Failure(key.Error())
                : state_ ? state_->ScriptWatches().WatchAttribute(key.Value())
                         : Watched::Failure(ErrorCode::NotReady));
}

WeakObjectRef<TagWatch> AbilitySystemComponent::ScriptWatchTag(const tags::Tag& tag) noexcept {
    using Watched = Result<WeakObjectRef<TagWatch>>;
    const auto id = detail::AbilityScriptValues::ToTag(GetWorld(), tag);
    return detail::AbilitySystemScript::Call("WatchTag")
        .Object(!id      ? Watched::Failure(id.Error())
                : state_ ? state_->ScriptWatches().WatchTag(id.Value())
                         : Watched::Failure(ErrorCode::NotReady));
}

WeakObjectRef<AbilityEventWatch> AbilitySystemComponent::ScriptWatchEvent(const tags::Tag& tag,
                                                                          bool exact) noexcept {
    using Watched = Result<WeakObjectRef<AbilityEventWatch>>;
    const auto id = detail::AbilityScriptValues::ToTag(GetWorld(), tag);
    return detail::AbilitySystemScript::Call("WatchEvent")
        .Object(!id      ? Watched::Failure(id.Error())
                : state_ ? state_->ScriptWatches().WatchEvent(id.Value(), exact)
                         : Watched::Failure(ErrorCode::NotReady));
}

WeakObjectRef<AbilityPreload>
AbilitySystemComponent::ScriptPreload(const SoftObjectRef<AbilityEffect>& effect) noexcept {
    return detail::AbilitySystemScript::Call("Preload").Object(
        state_ ? state_->ScriptWatches().Preload(effect)
               : Result<WeakObjectRef<AbilityPreload>>::Failure(ErrorCode::NotReady));
}

} // namespace rocks
