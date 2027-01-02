#include <EnginePlume/EffectComponent.h>

#include "EnginePlumeLog.h"

#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <EnginePlume/EffectComponent.generated.h>
#include <EnginePlume/PlumeCollectionValues.generated.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

// 효과 컴포넌트의 매개변수 컬렉션 override다(Docs/Design/Plume/12-GameplayIntegration/
// 12.12-Pu11a2CollectionRuntime.ko.md 12.12.5·12.12.8절 — UE SetOverrideParameterCollection 무리).
namespace rocks {

namespace {

struct ValuesInfo {
    bool found = false;
    AssetId collection{};
    const World* world = nullptr;
};

ValuesInfo ReadValues(World& world, ObjectHandle handle) noexcept {
    ValuesInfo info;
    if (handle.IsNull()) {
        return info;
    }

    (void)world.With<PlumeCollectionValues>(handle, [&](PlumeCollectionValues& values) noexcept {
        info.found = true;
        info.collection = values.Collection();
        info.world = values.OwnerWorld();
    });
    return info;
}

} // namespace

Result<void>
EffectComponent::SetCollectionOverride(WeakObjectRef<PlumeCollectionValues> values) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    World& world = GetWorld();
    const ValuesInfo info = ReadValues(world, values.Handle());
    if (!info.found || info.world != &world) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 같은 컬렉션의 것이 있으면 바꾼다(지운 값의 자리는 빈 채로 남아 있을 수 있다).
    for (usize index = 0; index < collectionOverrides_.Size(); ++index) {
        const ObjectHandle existing = collectionOverrides_[index];
        if (existing == values.Handle()) {
            return Result<void>::Success();
        }

        const ValuesInfo held = ReadValues(world, existing);
        if (held.found && held.collection == info.collection) {
            if (auto set = world.Objects().SetReferenceAt(
                    world.Access(), Handle(), collectionOverrides_, index, values.Handle());
                !set) {
                return set;
            }

            return RebindEffectCollections();
        }
    }

    if (auto added = world.Objects().AddReference(world.Access(), Handle(), collectionOverrides_,
                                                  values.Handle());
        !added) {
        return added;
    }

    return RebindEffectCollections();
}

Result<void>
EffectComponent::RemoveCollectionOverride(WeakObjectRef<PlumeCollectionValues> values) noexcept {
    if (!HasWorld()) {
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    // IndexOf는 없으면 Size()다.
    const usize found = values.Handle().IsNull() ? collectionOverrides_.Size()
                                                 : collectionOverrides_.IndexOf(values.Handle());
    if (found >= collectionOverrides_.Size()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    World& world = GetWorld();
    if (auto removed = world.Objects().RemoveReferenceAt(world.Access(), Handle(),
                                                         collectionOverrides_, found);
        !removed) {
        return removed;
    }

    return RebindEffectCollections();
}

void EffectComponent::ClearCollectionOverrides() noexcept {
    if (!HasWorld() || collectionOverrides_.IsEmpty()) {
        return;
    }

    World& world = GetWorld();
    if (auto cleared =
            world.Objects().ClearReferences(world.Access(), Handle(), collectionOverrides_);
        !cleared) {
        Log::Warning(LogEnginePlume, "Effect collection overrides were not cleared ({Error})",
                     ErrorCodeName(cleared.Error()));
        return;
    }

    (void)RebindEffectCollections();
}

WeakObjectRef<PlumeCollectionValues>
EffectComponent::CollectionOverride(AssetId collection) const noexcept {
    if (!HasWorld()) {
        return WeakObjectRef<PlumeCollectionValues>();
    }

    World& world = GetWorld();
    for (ObjectHandle handle : collectionOverrides_.View()) {
        const ValuesInfo info = ReadValues(world, handle);
        if (info.found && info.collection == collection) {
            return WeakObjectRef<PlumeCollectionValues>(handle);
        }
    }

    return WeakObjectRef<PlumeCollectionValues>();
}

Result<void> EffectComponent::CollectionsOfEffect(World& world, ObjectHandle component,
                                                  Array<ObjectHandle>& out) noexcept {
    ErrorCode failed = ErrorCode::None;
    auto opened = world.With<EffectComponent>(component, [&](EffectComponent& effect) noexcept {
        for (ObjectHandle handle : effect.collectionOverrides_.View()) {
            if (handle.IsNull()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(handle); !pushed) {
                failed = pushed.Error();
                return;
            }
        }
    });
    if (!opened) {
        return opened;
    }

    return failed == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failed);
}

Result<void> EffectComponent::RebindEffectCollections() noexcept {
    // 인스턴스가 없으면(활성 전) 목록만 바뀌고 활성화가 해석한다(12.12.8절).
    PlumeWorldSubsystem* subsystem = Subsystem();
    if (subsystem == nullptr || effect_.IsNull()) {
        return Result<void>::Success();
    }

    // 실패하면 subsystem이 Error 로그를 남기고 인스턴스를 완료한다.
    return subsystem->RebindEffectCollections(effect_);
}

} // namespace rocks
