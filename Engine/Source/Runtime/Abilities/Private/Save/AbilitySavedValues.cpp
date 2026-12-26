#include "AbilitySavedValues.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagValues.h>
#include <World/World.h>

namespace rocks::detail {

Result<void> AbilitySavedValues::SaveObject(const AbilitySystemComponent& component,
                                            ObjectHandle object, AbilitySavedObject& out) noexcept {
    out.kind = AbilitySavedObjectKind::None;
    World& world = component.GetWorld();
    // 에셋처럼 다른 registry의 객체는 World가 모른다.
    if (!world.Objects().OwnsHandle(object)) {
        return Result<void>::Success();
    }

    if (object == component.Handle()) {
        out.kind = AbilitySavedObjectKind::System;
    } else if (object == component.OwnerActor()) {
        out.kind = AbilitySavedObjectKind::Owner;
    } else if (object == component.AvatarActor()) {
        out.kind = AbilitySavedObjectKind::Avatar;
    } else {
        const auto ref = world.MakeEntityRef(world.Objects().ObjectAllocator(), object);
        if (!ref) {
            // 이미 사라졌거나 Actor 아래의 객체가 아니면 가리킬 수 없다.
            return ref.Error() == ErrorCode::OutOfMemory ? Result<void>::Failure(ref.Error())
                                                         : Result<void>::Success();
        }

        if (auto assigned = out.object.Assign(ref.Value()); !assigned) {
            return assigned;
        }

        out.kind = AbilitySavedObjectKind::World;
    }

    return Result<void>::Success();
}

Result<ObjectHandle> AbilitySavedValues::FindObject(const AbilitySystemComponent& component,
                                                    const AbilitySavedObject& saved) noexcept {
    using Found = Result<ObjectHandle>;
    switch (saved.kind) {
    case AbilitySavedObjectKind::None:
        break;
    case AbilitySavedObjectKind::System:
        return Found::Success(component.Handle());
    case AbilitySavedObjectKind::Owner:
        return Found::Success(component.OwnerActor());
    case AbilitySavedObjectKind::Avatar:
        return Found::Success(component.AvatarActor());
    case AbilitySavedObjectKind::World: {
        World& world = component.GetWorld();
        const auto ref = saved.object.ToRef(world.Objects().ObjectAllocator());
        return ref ? Found::Success(world.Resolve(ref.Value())) : Found::Failure(ref.Error());
    }
    }

    return Found::Success(ObjectHandle{});
}

Result<void> AbilitySavedValues::SaveCallerValues(const AbilitySystemComponent& component,
                                                  const tags::TagDictionary& dictionary,
                                                  Span<const EffectSpecState::CallerValue> values,
                                                  Allocator& allocator,
                                                  Array<AbilitySavedCallerValue>& out) noexcept {
    for (const EffectSpecState::CallerValue& value : values) {
        AbilitySavedCallerValue saved(allocator);
        saved.value = value.value;
        if (value.tag.IsValid()) {
            saved.tag = tags::FromTagId(dictionary, value.tag);
        } else {
            NamePool* const names = component.GetWorld().Objects().Names();
            const auto text = names != nullptr ? names->Acquire(value.name)
                                               : Result<NameLease>::Failure(ErrorCode::NotFound);
            if (!text) {
                // 다른 pool의 이름은 찾는 쪽도 없다.
                continue;
            }

            if (auto assigned = saved.name.TryAssign(text.Value().View()); !assigned) {
                return assigned;
            }
        }

        if (auto added = out.TryPushBack(Move(saved)); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilitySavedValues::ReadCallerValues(const AbilitySystemComponent& component,
                                                  const tags::TagDictionary& dictionary,
                                                  const Array<AbilitySavedCallerValue>& saved,
                                                  Array<EffectSpecState::CallerValue>& out,
                                                  uint32& skippedTags) noexcept {
    for (const AbilitySavedCallerValue& entry : saved) {
        if (!math::IsFinite(entry.value)) {
            continue;
        }

        EffectSpecState::CallerValue value{.value = entry.value};
        if (!(entry.tag == tags::Tag{})) {
            value.tag = tags::Resolve(dictionary, entry.tag);
            if (!value.tag.IsValid()) {
                ++skippedTags;
                continue;
            }
        } else {
            NamePool* const names = component.GetWorld().Objects().Names();
            const auto name = names != nullptr ? names->TryIntern(entry.name.View())
                                               : Result<Name>::Failure(ErrorCode::NotReady);
            if (!name) {
                return Result<void>::Failure(name.Error());
            }

            value.name = name.Value();
        }

        if (auto added = out.TryPushBack(value); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilitySavedValues::ReadTags(const tags::TagSet& saved, tags::TagIdSet& out,
                                          uint32& skippedTags) noexcept {
    const auto unknown = tags::TryToTagIdSet(out.Dictionary(), saved, out);
    if (!unknown) {
        return Result<void>::Failure(unknown.Error());
    }

    skippedTags += unknown.Value();
    return Result<void>::Success();
}

} // namespace rocks::detail
