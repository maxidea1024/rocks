#include "../AbilityInstance.h"
#include "AbilityObjectRecord.h"
#include "AbilityScriptValues.h"
#include "FindAbilityWorldSystem.h"

#include <Abilities/Script/AbilityEffectSpecObject.generated.h>
#include <Abilities/Script/AbilityScriptObject.generated.h>
#include <Abilities/Script/AbilityTargets.generated.h>
#include <Abilities/Script/AbilityWorldSystem.generated.h>
#include <Abilities/Script/AbilityWorldSystem.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <Tags/TagValues.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/World.h>

namespace rocks::detail {

// --- 객체 ---

template <class T>
Result<RootRef<AbilityScriptObject>>
AbilityScriptValues::MakeObject(World& world, const SharedPtr<AbilityInstance>& maker) noexcept {
    auto object = world.Objects().NewObject<AbilityScriptObject>(world.Access(), TypeIdOf<T>());
    if (object) {
        (void)world.With<AbilityScriptObject>(object.Value().Handle(),
                                              [&](AbilityScriptObject& value) noexcept {
                                                  value.world_ = &world;
                                                  value.maker_ = maker;
                                              });
    }

    return object;
}

template <class T, class Fill>
Result<WeakObjectRef<T>> AbilityScriptValues::MakeHeld(World& world,
                                                       const SharedPtr<AbilityInstance>& maker,
                                                       Fill&& fill) noexcept {
    using Made = Result<WeakObjectRef<T>>;
    auto object = MakeObject<T>(world, maker);
    if (!object) {
        return Made::Failure(object.Error());
    }

    const ObjectHandle handle = object.Value().Handle();
    auto record = SharedPtr<AbilityObjectRecord>::TryMake(world.Objects().ObjectAllocator(), world,
                                                          Move(object.Value()));
    if (!record) {
        return Made::Failure(record.Error());
    }

    // 능력의 시작이 끝나면 놓는다.
    auto kept =
        maker && maker->commits
            ? maker->scriptObjects.TryPushBack(SharedPtr<AbilityObjectRecord>(record.Value()))
            : Keep(record.Value(), ObjectHandle{});
    if (!kept) {
        return Made::Failure(kept.Error());
    }

    (void)world.With<T>(handle, [&](T& value) noexcept {
        value.record_ = record.Value();
        fill(value);
    });
    return Made::Success(WeakObjectRef<T>(handle));
}

Result<WeakObjectRef<AbilityTargets>>
AbilityScriptValues::Make(World& world, AbilityTargetData&& data,
                          const SharedPtr<AbilityInstance>& maker) noexcept {
    return MakeHeld<AbilityTargets>(
        world, maker, [&](AbilityTargets& targets) noexcept { targets.data_.Emplace(Move(data)); });
}

Result<WeakObjectRef<AbilityEffectSpecObject>>
AbilityScriptValues::Make(World& world, AbilityEffectSpec&& spec,
                          const SharedPtr<AbilityInstance>& maker) noexcept {
    return MakeHeld<AbilityEffectSpecObject>(
        world, maker,
        [&](AbilityEffectSpecObject& object) noexcept { object.owned_.Emplace(Move(spec)); });
}

Result<void> AbilityScriptValues::Keep(const SharedPtr<AbilityObjectRecord>& record,
                                       ObjectHandle owner) noexcept {
    World& world = record->world;
    const ObjectHandle system = FindAbilityWorldSystem(world);
    if (system.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    return world.With<AbilityWorldSystem>(
        system, [&](AbilityWorldSystem& keeper) noexcept { return keeper.Keep(record, owner); });
}

Result<RootRef<AbilityEffectSpecObject>>
AbilityScriptValues::MakeLender(World& world, const SharedPtr<AbilityInstance>& maker) noexcept {
    auto object = world.Objects().NewObject<AbilityEffectSpecObject>(
        world.Access(), TypeIdOf<AbilityEffectSpecObject>());
    if (object) {
        (void)world.With<AbilityEffectSpecObject>(object.Value().Handle(),
                                                  [&](AbilityEffectSpecObject& value) noexcept {
                                                      value.world_ = &world;
                                                      value.maker_ = maker;
                                                  });
    }

    return object;
}

AbilityEffectSpec* AbilityScriptValues::Lend(AbilityEffectSpecObject& object,
                                             AbilityEffectSpec* spec) noexcept {
    AbilityEffectSpec* const previous = object.borrowed_;
    object.borrowed_ = spec;
    return previous;
}

AbilityScriptValues::Targets
AbilityScriptValues::Read(World& world, const WeakObjectRef<AbilityTargets>& targets) noexcept {
    Targets found;
    (void)world.With<AbilityTargets>(targets.Handle(), [&](AbilityTargets& value) noexcept {
        if (value.data_.HasValue()) {
            // held가 객체를 붙잡으므로 data는 옮겨지지 않는다.
            found.data = &value.data_.Value();
            found.held = value.Hold();
        }
    });
    return found;
}

// --- 태그 ---

Result<tags::TagId> AbilityScriptValues::ToTag(const World& world, const tags::Tag& tag) noexcept {
    using Made = Result<tags::TagId>;
    const tags::TagDictionary* const dictionary = world.Tags();
    if (dictionary == nullptr) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    const tags::TagId id = tags::Resolve(*dictionary, tag);
    return id.IsValid() ? Made::Success(id) : Made::Failure(ErrorCode::InvalidArgument);
}

Result<tags::TagIdSet> AbilityScriptValues::ToTags(World& world,
                                                   const tags::TagSet& tags) noexcept {
    using Made = Result<tags::TagIdSet>;
    const tags::TagDictionary* const dictionary = world.Tags();
    if (dictionary == nullptr) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    tags::TagIdSet made(*dictionary, world.Objects().ObjectAllocator());
    const auto unknown = tags::TryToTagIdSet(*dictionary, tags, made);
    if (!unknown) {
        return Made::Failure(unknown.Error());
    }

    return unknown.Value() == 0 ? Made::Success(Move(made))
                                : Made::Failure(ErrorCode::InvalidArgument);
}

// --- struct ---

Result<void> AbilityScriptValues::FromEvent(World& world, const AbilityEventData& event,
                                            const SharedPtr<AbilityInstance>& maker,
                                            AbilityScriptEvent& out) noexcept {
    // 이벤트를 받는 World에는 태그 사전이 있다.
    out.tag = tags::FromTagId(*world.Tags(), event.tag);
    out.magnitude = event.magnitude;
    out.instigator = WeakObjectRef<Actor>(event.instigator);
    out.target = WeakObjectRef<Actor>(event.target);
    out.optionalObject = ToObject(world, event.object);
    out.optionalObject2 = ToObject(world, event.object2);
    const auto copyTags = [](const Optional<tags::TagIdSet>& from, tags::TagSet& to) noexcept {
        return from.HasValue() ? tags::TryFromTagIdSet(from.Value(), to) : Result<void>::Success();
    };
    if (auto copied = copyTags(event.instigatorTags, out.instigatorTags); !copied) {
        return copied;
    }

    if (auto copied = copyTags(event.targetTags, out.targetTags); !copied) {
        return copied;
    }

    if (!event.targetData.HasValue()) {
        return Result<void>::Success();
    }

    auto data = event.targetData.Value().TryClone();
    if (!data) {
        return Result<void>::Failure(data.Error());
    }

    auto targets = Make(world, Move(data.Value()), maker);
    if (!targets) {
        return Result<void>::Failure(targets.Error());
    }

    out.targets = targets.Value();
    return Result<void>::Success();
}

Result<AbilityEventData> AbilityScriptValues::ToEvent(World& world,
                                                      const AbilityScriptEvent& event) noexcept {
    using Made = Result<AbilityEventData>;
    const tags::TagDictionary* const dictionary = world.Tags();
    if (dictionary == nullptr) {
        return Made::Failure(ErrorCode::Unsupported);
    }

    AbilityEventData data;
    data.tag = tags::Resolve(*dictionary, event.tag);
    data.magnitude = event.magnitude;
    data.instigator = event.instigator.Handle();
    data.target = event.target.Handle();
    data.object = event.optionalObject.Handle();
    data.object2 = event.optionalObject2.Handle();
    const auto copyTags = [&](const tags::TagSet& from,
                              Optional<tags::TagIdSet>& to) noexcept -> Result<void> {
        // 비었으면 정하지 않은 것이다.
        if (from.tags.IsEmpty()) {
            return Result<void>::Success();
        }

        auto made = ToTags(world, from);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        to.Emplace(Move(made.Value()));
        return Result<void>::Success();
    };
    if (auto copied = copyTags(event.instigatorTags, data.instigatorTags); !copied) {
        return Made::Failure(copied.Error());
    }

    if (auto copied = copyTags(event.targetTags, data.targetTags); !copied) {
        return Made::Failure(copied.Error());
    }

    if (!event.targets.Handle().IsNull()) {
        const Targets targets = Read(world, event.targets);
        if (targets.data == nullptr) {
            return Made::Failure(ErrorCode::InvalidArgument);
        }

        auto copied = targets.data->TryClone();
        if (!copied) {
            return Made::Failure(copied.Error());
        }

        data.targetData.Emplace(Move(copied.Value()));
    }

    return Made::Success(Move(data));
}

TraceHit AbilityScriptValues::FromHit(const HitResult& hit) noexcept {
    TraceHit made;
    made.hit = hit;
    made.actor = WeakObjectRef<Actor>(hit.actor);
    made.component = WeakObjectRef<PrimitiveComponent>(hit.component);
    return made;
}

HitResult AbilityScriptValues::ToHit(const TraceHit& hit) noexcept {
    // 스크립트를 지난 HitResult에는 handle이 없다. body와 삼각형 안의 자리는 되살리지 못하므로
    // FindCollisionUv는 InvalidArgument다.
    HitResult made = hit.hit;
    made.actor = hit.actor.Handle();
    made.component = hit.component.Handle();
    return made;
}

WeakObjectRef<Object> AbilityScriptValues::ToObject(World& world, ObjectHandle object) noexcept {
    return world.Objects().OwnsHandle(object) ? WeakObjectRef<Object>(object)
                                              : WeakObjectRef<Object>();
}

bool AbilityScriptValues::IsHere(World& world, ObjectHandle object) noexcept {
    return !object.IsNull() && !world.IsDestroyRequested(object) &&
           world.Resolve<Object>(object).IsOk();
}

} // namespace rocks::detail
