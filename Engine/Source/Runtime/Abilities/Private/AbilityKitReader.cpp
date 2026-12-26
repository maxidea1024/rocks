#include "AbilityKitReader.h"

#include "AttributeFields.h"
#include "BrokenAssetReference.h"

#include <Abilities/AbilityDefinition.generated.h>
#include <Abilities/AbilityEffect.generated.h>
#include <Abilities/AbilityKit.generated.h>
#include <Abilities/AbilityKit.h>
#include <Abilities/AttributeKey.h>
#include <Abilities/AttributeSet.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeRegistry.h>
#include <Tags/TagDictionary.h>
#include <Tags/TagValues.h>

namespace rocks {

namespace {

// 두 묶음에 같은 수치가 있는지다. 같거나 상속으로 이어졌거나 같은 기반에서 수치를 물려받았으면
// 그렇다.
bool SharesAttribute(const TypeLease& left, const TypeLease& right) noexcept {
    for (const FieldSchema& field : left.Schema().fields) {
        if (!detail::IsAttributeField(field)) {
            continue;
        }

        for (const FieldSchema& other : right.Schema().fields) {
            if (other.id == field.id) {
                return true;
            }
        }
    }

    return false;
}

} // namespace

Result<void> AbilityKitReader::Read(ObjectHandle kit, AbilityKitTemplate& out) noexcept {
    auto borrowed = assets_.Resolve<AbilityKit>(access_, kit);
    if (!borrowed) {
        return Result<void>::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    const AbilityKit& source = *data.Value();
    out.asset = source.Id();
    part_ = Part::AttributeSet;
    for (usize index = 0; index < source.attributeSets.Size(); ++index) {
        item_ = static_cast<uint32>(index);
        if (auto read = ReadSet(source.attributeSets[index], out); !read) {
            return read;
        }
    }

    part_ = Part::Effect;
    for (usize index = 0; index < source.effects.Size(); ++index) {
        item_ = static_cast<uint32>(index);
        if (auto read = ReadEffect(source.effects[index], out); !read) {
            return read;
        }
    }

    part_ = Part::Ability;
    for (usize index = 0; index < source.abilities.Size(); ++index) {
        item_ = static_cast<uint32>(index);
        if (auto read = ReadAbility(source.abilities[index], out); !read) {
            return read;
        }
    }

    return Result<void>::Success();
}

Result<void> AbilityKitReader::ReadSet(const AttributeSetEntry& source,
                                       AbilityKitTemplate& out) noexcept {
    if (source.set.IsNull()) {
        return Add(Kind::MissingSet);
    }

    TypeRegistry& types = assets_.Types();
    const TypeId id = source.set.Id();
    const auto type = types.AcquireDerivedClass(id, TypeIdOf<AttributeSet>());
    if (!type) {
        switch (type.Error()) {
        case ErrorCode::NotFound:
            return Add(Kind::UnknownSet);
        case ErrorCode::InvalidArgument:
            return Add(Kind::NotAnAttributeSet);
        default:
            return Result<void>::Failure(type.Error());
        }
    }

    if (HasFlag(type.Value().Schema().flags, TypeFlags::Abstract)) {
        if (auto added = Add(Kind::AbstractSet); !added) {
            return added;
        }
    }

    for (const AbilityKitTemplate::Set& earlier : out.sets) {
        const auto known = types.Acquire(earlier.type);
        if (!known) {
            return Result<void>::Failure(known.Error());
        }

        if (type.Value().IsA(earlier.type) || known.Value().IsA(id) ||
            SharesAttribute(type.Value(), known.Value())) {
            if (auto added = Add(Kind::RepeatedSet); !added) {
                return added;
            }

            break;
        }
    }

    NamePool* const names = assets_.Names();
    if (names == nullptr && !source.initial.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (const AttributeInitial& initial : source.initial) {
        // 이 pool에 없는 이름이면 빈 채로 두어 없는 수치가 된다.
        NameLease name;
        if (auto acquired = names->Acquire(initial.attribute)) {
            name = Move(acquired.Value());
        }

        if (!AttributeKey::Find(type.Value().Schema(), name.View()).IsValid()) {
            if (auto added = Add(Kind::UnknownAttribute); !added) {
                return added;
            }
        }

        if (!math::IsFinite(initial.value)) {
            if (auto added = Add(Kind::InitialNotFinite); !added) {
                return added;
            }
        }
    }

    auto set = out.sets.TryEmplaceBack(allocator_);
    if (!set) {
        return Result<void>::Failure(set.Error());
    }

    set.Value()->type = id;
    return set.Value()->initial.TryAppend(source.initial.View());
}

template <class T>
Result<Optional<uint32>> AbilityKitReader::Link(ObjectHandle asset, Kind unreadable,
                                                Array<ObjectHandle>& linked) noexcept {
    using Linked = Result<Optional<uint32>>;
    const auto refuse = [&](Kind kind) noexcept {
        auto added = Add(kind);
        return added ? Linked::Success({}) : Linked::Failure(added.Error());
    };
    if (asset.IsNull()) {
        return refuse(unreadable);
    }

    auto borrowed = assets_.Resolve<T>(access_, asset);
    if (!borrowed) {
        return detail::IsBrokenReference(borrowed.Error()) ? refuse(unreadable)
                                                           : Linked::Failure(borrowed.Error());
    }

    auto data = borrowed.Value().Get();
    if (!data) {
        return Linked::Failure(data.Error());
    }

    if (data.Value()->Id() == AssetId{}) {
        return refuse(Kind::NotMainAsset);
    }

    const uint32 place = static_cast<uint32>(linked.Size());
    auto added = linked.TryPushBack(asset);
    return added ? Linked::Success(Optional<uint32>(place)) : Linked::Failure(added.Error());
}

Result<void> AbilityKitReader::CheckLevel(float level) noexcept {
    return math::IsFinite(level) ? Result<void>::Success() : Add(Kind::LevelNotFinite);
}

Result<void> AbilityKitReader::ReadEffect(const AbilityKitEffect& source,
                                          AbilityKitTemplate& out) noexcept {
    if (auto checked = CheckLevel(source.level); !checked) {
        return checked;
    }

    const auto effect =
        Link<AbilityEffect>(source.effect.Handle(), Kind::UnreadableEffect, effects_);
    if (!effect) {
        return Result<void>::Failure(effect.Error());
    }

    return effect.Value().HasValue()
               ? out.effects.TryPushBack({.effect = effect.Value().Value(), .level = source.level})
               : Result<void>::Success();
}

Result<void> AbilityKitReader::ReadAbility(const AbilityKitAbility& source,
                                           AbilityKitTemplate& out) noexcept {
    if (auto checked = CheckLevel(source.level); !checked) {
        return checked;
    }

    const tags::TagId inputTag = tags::Resolve(dictionary_, source.inputTag);
    if (!inputTag.IsValid() && !(source.inputTag == tags::Tag{})) {
        if (auto added = Add(Kind::UnknownTag); !added) {
            return added;
        }
    }

    const auto ability =
        Link<AbilityDefinition>(source.ability.Handle(), Kind::UnreadableAbility, abilities_);
    if (!ability) {
        return Result<void>::Failure(ability.Error());
    }

    return ability.Value().HasValue()
               ? out.abilities.TryPushBack({.ability = ability.Value().Value(),
                                            .level = source.level,
                                            .inputTag = inputTag})
               : Result<void>::Success();
}

} // namespace rocks
