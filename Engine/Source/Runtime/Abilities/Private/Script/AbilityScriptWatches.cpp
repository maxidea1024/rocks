#include "../AbilitySystemState.h"
#include "AbilityScriptLog.h"
#include "AbilityScriptValues.h"
#include "AbilityScriptWatches.h"

#include <Abilities/AbilitySystemComponent.h>
#include <Abilities/Script/AbilityEventWatch.generated.h>
#include <Abilities/Script/AbilityPreload.generated.h>
#include <Abilities/Script/AbilityScriptEvent.generated.h>
#include <Abilities/Script/AttributeWatch.generated.h>
#include <Abilities/Script/TagWatch.generated.h>
#include <Core/Move.h>
#include <Object/ObjectRegistry.h>
#include <World/World.h>

namespace rocks::detail {

namespace {

// 듣는 쪽이 있을 때만 watch의 event를 보낸다. send는 event를 보낼 문맥을 받는다.
template <class T, class Send>
void SendFromWatch(World& world, ObjectHandle watch, const Send& send) noexcept {
    (void)world.With<T>(watch, [&](T& object) noexcept {
        send(object, EventContext{world.Objects(), world.Access(), watch});
    });
}

} // namespace

AbilityScriptWatches::AbilityScriptWatches(AbilitySystemState& owner, Allocator& allocator) noexcept
    : owner_(owner), allocator_(&allocator), attributes_(allocator), tags_(allocator),
      events_(allocator), preloads_(allocator) {
}

template <class T, class Key, class Matches, class Setup>
Result<WeakObjectRef<T>> AbilityScriptWatches::FindOrAdd(List<T, Key>& list, const Key& key,
                                                         const Matches& matches,
                                                         const Setup& setup) noexcept {
    using Found = Result<WeakObjectRef<T>>;
    if (closed_) {
        return Found::Failure(ErrorCode::NotReady);
    }

    for (const Entry<T, Key>& entry : list) {
        if (matches(entry.key)) {
            return Found::Success(WeakObjectRef<T>(entry.object.Handle()));
        }
    }

    // 등록한 뒤에는 실패하지 않게 자리를 먼저 잡는다.
    if (auto reserved = list.TryEnsureCapacity(list.Size() + 1); !reserved) {
        return Found::Failure(reserved.Error());
    }

    World& world = owner_.Component().GetWorld();
    auto object = world.Objects().NewObject<T>(world.Access(), TypeIdOf<T>());
    if (!object) {
        return Found::Failure(object.Error());
    }

    const ObjectHandle handle = object.Value().Handle();
    Entry<T, Key> added{key, Move(object.Value()), {}};
    auto ready = world.With<T>(
        handle, [&](T& value) noexcept { return setup(value, world, handle, added.watch); });
    if (!ready) {
        return Found::Failure(ready.Error());
    }

    (void)list.TryPushBack(Move(added));
    return Found::Success(WeakObjectRef<T>(handle));
}

Result<WeakObjectRef<AttributeWatch>>
AbilityScriptWatches::WatchAttribute(const AttributeKey& attribute) noexcept {
    return FindOrAdd<AttributeWatch>(
        attributes_, attribute, [&](const AttributeKey& key) noexcept { return key == attribute; },
        [&](AttributeWatch& object, World& world, ObjectHandle handle,
            AbilityWatchHandle& watch) noexcept -> Result<void> {
            auto function = AbilitySystemComponent::AttributeWatcher::TryCreate(
                *allocator_, [&world, handle](const AttributeChange& change) noexcept {
                    SendFromWatch<AttributeWatch>(
                        world, handle,
                        [&](AttributeWatch& target, const EventContext& context) noexcept {
                            target.valueChanged.Broadcast(context, change.old, change.now);
                        });
                });
            if (!function) {
                return Result<void>::Failure(function.Error());
            }

            auto added = owner_.Component().WatchAttribute(attribute, Move(function.Value()));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            watch = Move(added.Value());
            object.state_ = owner_.SharedFromThis();
            object.attribute_ = attribute;
            return Result<void>::Success();
        });
}

Result<WeakObjectRef<TagWatch>> AbilityScriptWatches::WatchTag(tags::TagId tag) noexcept {
    return FindOrAdd<TagWatch>(
        tags_, tag, [&](tags::TagId key) noexcept { return key == tag; },
        [&](TagWatch& object, World& world, ObjectHandle handle,
            AbilityWatchHandle& watch) noexcept -> Result<void> {
            auto function = AbilitySystemComponent::TagWatcher::TryCreate(
                *allocator_, [&world, handle](const TagCountChange& change) noexcept {
                    SendFromWatch<TagWatch>(
                        world, handle, [&](TagWatch& target, const EventContext& context) noexcept {
                            target.countChanged.Broadcast(context, static_cast<int32>(change.old),
                                                          static_cast<int32>(change.now));
                        });
                });
            if (!function) {
                return Result<void>::Failure(function.Error());
            }

            auto added =
                owner_.Component().WatchTag(tag, TagWatchKind::Count, Move(function.Value()));
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            watch = Move(added.Value());
            object.state_ = owner_.SharedFromThis();
            object.tag_ = tag;
            return Result<void>::Success();
        });
}

Result<WeakObjectRef<AbilityEventWatch>> AbilityScriptWatches::WatchEvent(tags::TagId tag,
                                                                          bool exact) noexcept {
    return FindOrAdd<AbilityEventWatch>(
        events_, EventWatchKey{tag, exact},
        [&](const EventWatchKey& key) noexcept { return key.tag == tag && key.exact == exact; },
        [&](AbilityEventWatch&, World& world, ObjectHandle handle,
            AbilityWatchHandle& watch) noexcept -> Result<void> {
            auto function = AbilitySystemComponent::EventWatcher::TryCreate(
                *allocator_, [&world, handle](const AbilityEventData& data) noexcept {
                    SendFromWatch<AbilityEventWatch>(
                        world, handle,
                        [&](AbilityEventWatch& target, const EventContext& context) noexcept {
                            if (!target.received.IsBound()) {
                                return;
                            }

                            AbilityScriptEvent received(world.Objects().ObjectAllocator());
                            if (auto made =
                                    AbilityScriptValues::FromEvent(world, data, {}, received);
                                !made) {
                                WarnAbilityScript("AbilityEventWatch", "Received", made.Error());
                                return;
                            }

                            target.received.Broadcast(context, received);
                        });
                });
            if (!function) {
                return Result<void>::Failure(function.Error());
            }

            auto added = owner_.Component().WatchEvents(tag, Move(function.Value()), exact);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            watch = Move(added.Value());
            return Result<void>::Success();
        });
}

Result<void> AbilityScriptWatches::Load(AbilityPreload& object, World& world, ObjectHandle handle,
                                        const SoftObjectRef<AbilityEffect>& effect) noexcept {
    auto lease = owner_.Component().Preload(effect);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    if (!lease.Value().IsFinished()) {
        // 부르는 동안 객체를 빌려 쓰는 중이 아니다.
        auto function = AbilityTemplateLease::Finished::TryCreate(
            *allocator_, [&world, handle](ErrorCode) noexcept {
                SendFromWatch<AbilityPreload>(
                    world, handle,
                    [](AbilityPreload& target, const EventContext& context) noexcept {
                        target.finished.Broadcast(context);
                    });
            });
        if (!function) {
            return Result<void>::Failure(function.Error());
        }

        if (auto asked = lease.Value().OnFinished(Move(function.Value())); !asked) {
            return asked;
        }
    }

    object.lease_ = Move(lease.Value());
    object.state_ = owner_.SharedFromThis();
    return Result<void>::Success();
}

Result<WeakObjectRef<AbilityPreload>>
AbilityScriptWatches::Preload(const SoftObjectRef<AbilityEffect>& effect) noexcept {
    using Found = Result<WeakObjectRef<AbilityPreload>>;
    // 같은 에셋이면 같은 객체이므로 다른 하위 객체를 먼저 거른다.
    if (!effect.objectPath.IsEmpty()) {
        return Found::Failure(ErrorCode::InvalidArgument);
    }

    World& world = owner_.Component().GetWorld();
    auto found = FindOrAdd<AbilityPreload>(
        preloads_, effect.asset, [&](AssetId key) noexcept { return key == effect.asset; },
        [&](AbilityPreload& object, World&, ObjectHandle handle, AbilityWatchHandle&) noexcept {
            return Load(object, world, handle, effect);
        });
    if (!found) {
        return found;
    }

    // 앞서 읽지 못한 것이면 다시 읽는다.
    const ObjectHandle handle = found.Value().Handle();
    const auto loaded = world.With<AbilityPreload>(handle, [&](AbilityPreload& object) noexcept {
        return object.IsFinished() && !object.IsReady() ? Load(object, world, handle, effect)
                                                        : Result<void>::Success();
    });
    return loaded ? Move(found) : Found::Failure(loaded.Error());
}

void AbilityScriptWatches::Forget(ObjectHandle object) noexcept {
    for (usize index = 0; index < preloads_.Size(); ++index) {
        if (preloads_[index].object.Handle() == object) {
            (void)preloads_.TryRemoveAt(index);
            return;
        }
    }
}

void AbilityScriptWatches::Close() noexcept {
    closed_ = true;
    if (!preloads_.IsEmpty()) {
        // 스크립트가 객체를 아직 가리켜도 읽어 둔 것은 놓는다.
        World& world = owner_.Component().GetWorld();
        for (const Entry<AbilityPreload, AssetId>& entry : preloads_) {
            (void)world.With<AbilityPreload>(
                entry.object.Handle(),
                [](AbilityPreload& object) noexcept { object.lease_.Reset(); });
        }
    }

    attributes_.Clear();
    tags_.Clear();
    events_.Clear();
    preloads_.Clear();
}

} // namespace rocks::detail
