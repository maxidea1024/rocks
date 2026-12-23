#include "ActorInitStates.h"

#include "ModularGameplayLog.h"

#include <Core/Algorithms.h>
#include <Object/NativeClass.h>
#include <Object/TypeRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

// 초기화 상태의 감시와 알림이다(Docs/Design/ModularGameplay 4.4절).
namespace rocks::detail {

// --- 감시 ---

bool ActorInitStates::Matches(const InitStateWatch& watch,
                              const FeatureRecord& feature) const noexcept {
    return (watch.feature.IsNone() || watch.feature == feature.name) &&
           IsAtOrAfter(feature.state, watch.required);
}

Result<void> ActorInitStates::QueueReached(const FeatureActorKey& key,
                                           const SharedPtr<InitStateWatch>& watch) noexcept {
    const FeatureActor* record = actors_.Find(key.actor);
    if (record == nullptr) {
        return Result<void>::Success();
    }

    for (const FeatureRecord& feature : record->features) {
        if (!Matches(*watch, feature)) {
            continue;
        }

        PendingChange change;
        change.actor = key.actor;
        change.actorSerial = key.serial;
        change.feature = feature;
        change.serial = nextSerial_++;
        change.only = watch;
        if (auto pushed = changes_.TryPushBack(Move(change)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<SharedPtr<InitStateWatch>> ActorInitStates::WatchActor(World& world, ObjectHandle actor,
                                                              Name feature, tags::TagId required,
                                                              InitStateHandler&& handler,
                                                              bool callIfReached) noexcept {
    using Output = Result<SharedPtr<InitStateWatch>>;
    if (!handler) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    if (auto checked = CheckActor(world, actor); !checked) {
        return Output::Failure(checked.Error());
    }

    auto made = SharedPtr<InitStateWatch>::TryMake(allocator_, Move(handler), feature, required,
                                                   nextSerial_++);
    if (!made) {
        return made;
    }

    const SharedPtr<InitStateWatch> watch = made.Value();
    watch->actor = actor;
    auto record = FindOrAddActor(actor);
    if (!record) {
        return Output::Failure(record.Error());
    }

    if (auto added = record.Value()->watches.TryPushBack(watch); !added) {
        DropEmptyActor(actor);
        return Output::Failure(added.Error());
    }

    if (callIfReached) {
        if (auto queued = QueueReached({actor, record.Value()->serial}, watch); !queued) {
            // 이미 넣은 알림은 풀린 감시라 건너뛴다.
            Release(watch);
            return Output::Failure(queued.Error());
        }

        ProcessChanges();
    }

    return made;
}

Result<SharedPtr<InitStateWatch>> ActorInitStates::WatchClass(TypeId actorClass, Name feature,
                                                              tags::TagId required,
                                                              InitStateHandler&& handler,
                                                              bool callIfReached) noexcept {
    using Output = Result<SharedPtr<InitStateWatch>>;
    if (!handler || actorClass == TypeId{}) {
        return Output::Failure(ErrorCode::InvalidArgument);
    }

    const TypeId root = ObjectTypeIdOf<Actor>();
    // 아직 등록되지 않은 클래스(스크립트)는 받는다.
    if (auto lease = types_.AcquireDerivedClass(actorClass, root);
        actorClass != root && !lease && lease.Error() != ErrorCode::NotFound) {
        return Output::Failure(lease.Error());
    }

    auto made = SharedPtr<InitStateWatch>::TryMake(allocator_, Move(handler), feature, required,
                                                   nextSerial_++);
    if (!made) {
        return made;
    }

    const SharedPtr<InitStateWatch> watch = made.Value();
    watch->actorClass = actorClass;
    // 부를 Actor를 먼저 모은다. 기록을 만든 순서다.
    Array<FeatureActorKey> keys(allocator_);
    if (callIfReached) {
        for (auto [actor, record] : actors_) {
            if (actorClass != root && !record.chain->classes.Contains(actorClass)) {
                continue;
            }

            if (auto pushed = keys.TryPushBack({actor, record.serial}); !pushed) {
                return Output::Failure(pushed.Error());
            }
        }

        algo::Sort(keys.View(),
                   [](const FeatureActorKey& left, const FeatureActorKey& right) noexcept {
                       return left.serial < right.serial;
                   });
    }

    auto list = classWatches_.FindOrAdd(actorClass, Array<SharedPtr<InitStateWatch>>(allocator_));
    if (!list) {
        return Output::Failure(list.Error());
    }

    if (auto added = list.Value().value->TryPushBack(watch); !added) {
        Release(watch);
        return Output::Failure(added.Error());
    }

    for (const FeatureActorKey& key : keys) {
        if (auto queued = QueueReached(key, watch); !queued) {
            Release(watch);
            return Output::Failure(queued.Error());
        }
    }

    ProcessChanges();
    return made;
}

void ActorInitStates::Release(const SharedPtr<InitStateWatch>& watch) noexcept {
    if (watch->removed) {
        return;
    }

    watch->removed = true;
    const auto remove = [&watch](Array<SharedPtr<InitStateWatch>>& list) noexcept {
        for (usize index = 0; index < list.Size(); ++index) {
            if (list[index].Get() == watch.Get()) {
                (void)list.TryRemoveAt(index);
                return;
            }
        }
    };
    if (!watch->actor.IsNull()) {
        if (FeatureActor* record = actors_.Find(watch->actor)) {
            remove(record->watches);
            DropEmptyActor(watch->actor);
        }

        return;
    }

    if (Array<SharedPtr<InitStateWatch>>* list = classWatches_.Find(watch->actorClass)) {
        remove(*list);
        if (list->IsEmpty()) {
            classWatches_.Erase(watch->actorClass);
        }
    }
}

// --- 알림 ---

void ActorInitStates::ProcessChanges() noexcept {
    if (processing_) {
        return;
    }

    processing_ = true;
    uint32 processed = 0;
    // 처리기가 큐에 더하거나 World를 닫아 비울 수 있으므로 하나씩 꺼낸다.
    while (nextChange_ < changes_.Size()) {
        if (processed == MaxInitStateChangesPerRun) {
            Log::Error(LogModularGameplay,
                       "Init state handlers keep changing states; {Count} pending changes are not "
                       "announced after {Limit} changes (last actor #{Actor})",
                       changes_.Size() - nextChange_, MaxInitStateChangesPerRun,
                       changes_[nextChange_].actor.slot);
            break;
        }

        ++processed;
        const PendingChange change = Move(changes_[nextChange_++]);
        Deliver(change);
    }

    changes_.Clear();
    nextChange_ = 0;
    processing_ = false;
}

Result<void> ActorInitStates::CollectWatches(const PendingChange& change,
                                             Array<SharedPtr<InitStateWatch>>& out) const noexcept {
    if (change.only) {
        return out.TryPushBack(change.only);
    }

    const FeatureActor& record = *actors_.Find(change.actor);
    const auto collect = [&](const Array<SharedPtr<InitStateWatch>>& list) noexcept {
        for (const SharedPtr<InitStateWatch>& watch : list) {
            if (watch->serial < change.serial && Matches(*watch, change.feature)) {
                if (auto pushed = out.TryPushBack(watch); !pushed) {
                    return pushed;
                }
            }
        }

        return Result<void>::Success();
    };
    if (auto collected = collect(record.watches); !collected) {
        return collected;
    }

    if (classWatches_.IsEmpty()) {
        return Result<void>::Success();
    }

    for (const TypeId actorClass : record.chain->classes) {
        if (const Array<SharedPtr<InitStateWatch>>* list = classWatches_.Find(actorClass)) {
            if (auto collected = collect(*list); !collected) {
                return collected;
            }
        }
    }

    const Array<SharedPtr<InitStateWatch>>* all = classWatches_.Find(ObjectTypeIdOf<Actor>());
    return all != nullptr ? collect(*all) : Result<void>::Success();
}

void ActorInitStates::Deliver(const PendingChange& change) noexcept {
    // 앞의 처리기가 Actor를 지웠거나 그 기록을 지웠으면 남은 알림도 없다.
    const auto wanted = [&]() noexcept {
        const FeatureActor* record = actors_.Find(change.actor);
        return record != nullptr && record->serial == change.actorSerial &&
               world_->HasActor(change.actor) && !world_->IsPendingDestroy(change.actor);
    };
    if (!wanted()) {
        return;
    }

    Array<SharedPtr<InitStateWatch>> watches(allocator_);
    if (auto collected = CollectWatches(change, watches); !collected) {
        const Result<NameLease> name = ReadName(change.feature.name);
        Log::Error(LogModularGameplay,
                   "Watchers were not told that feature {Feature} of actor #{Actor} changed its "
                   "init state: {Error}",
                   TextOf(name), change.actor.slot, ErrorCodeName(collected.Error()));
        return;
    }

    for (const SharedPtr<InitStateWatch>& watch : watches) {
        if (!wanted()) {
            return;
        }

        if (!watch->removed) {
            watch->handler(InitStateChange{*world_, change.actor, change.feature.name,
                                           LiveImplementer(change.feature.implementer),
                                           change.feature.state});
        }
    }
}

} // namespace rocks::detail
