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

namespace {

// 알린 변화가 이만큼 쌓이고 큐의 반을 넘으면 앞에서 버린다.
constexpr usize MinDroppedInitStateChanges = 1024;

// 알림이 끝난 큐가 이보다 크면 저장소를 돌려준다.
constexpr usize MaxKeptInitStateChanges = 256;

} // namespace

// --- 감시 ---

bool ActorInitStates::Matches(const InitStateWatch& watch, Name feature,
                              tags::TagId state) const noexcept {
    return (watch.feature.IsNone() || watch.feature == feature) &&
           IsAtOrAfter(state, watch.required);
}

ActorInitStates::PendingChange ActorInitStates::MakeChange(ObjectHandle actor,
                                                           const FeatureRecord& feature) noexcept {
    PendingChange change;
    change.actor = actor;
    change.feature = feature.name;
    change.featureSerial = feature.serial;
    change.implementer = feature.implementer;
    change.state = feature.state;
    return change;
}

Result<void> ActorInitStates::QueueChange(PendingChange&& change) noexcept {
    change.serial = nextSerial_++;
    change.depth = depth_;
    return changes_.TryPushBack(Move(change));
}

Result<void> ActorInitStates::QueueReached(ObjectHandle actor,
                                           const SharedPtr<InitStateWatch>& watch) noexcept {
    const FeatureActor* record = actors_.Find(actor);
    if (record == nullptr) {
        return Result<void>::Success();
    }

    for (const FeatureRecord& feature : record->features) {
        if (!Matches(*watch, feature.name, feature.state)) {
            continue;
        }

        PendingChange change = MakeChange(actor, feature);
        change.only = watch;
        if (auto queued = QueueChange(Move(change)); !queued) {
            return queued;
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
        if (auto queued = QueueReached(actor, watch); !queued) {
            // 이미 넣은 알림은 풀린 감시라 건너뛴다. 처리기 밖이면 지금 비운다.
            Release(watch);
            ProcessChanges();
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
            if (!record.chain->Matches(actorClass)) {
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
        if (auto queued = QueueReached(key.actor, watch); !queued) {
            Release(watch);
            ProcessChanges();
            return Output::Failure(queued.Error());
        }
    }

    ProcessChanges();
    return made;
}

bool ActorInitStates::IsWatching(const InitStateWatch& watch) const noexcept {
    if (watch.removed || watch.actor.IsNull()) {
        return !watch.removed;
    }

    // 지우지 않고 사라진 Actor의 기록은 나중에야 버린다(PruneActors).
    return world_ != nullptr &&
           (world_->HasActor(watch.actor) || world_->IsEndedForRegeneration(watch.actor));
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
    ++run_;
    usize dropped = 0;
    // 처리기가 큐에 더하거나 World를 닫아 비울 수 있으므로 하나씩 꺼낸다.
    while (nextChange_ < changes_.Size()) {
        const PendingChange change = Move(changes_[nextChange_++]);
        DropAnnounced();
        FeatureRecord* const feature = FindChanged(change);
        if (feature == nullptr || (change.only && change.only->removed)) {
            continue;
        }

        if (feature->announcedRun != run_) {
            feature->announcedRun = run_;
            feature->announced = 0;
        }

        if (feature->announced == MaxInitStateChangesPerFeature ||
            change.depth == MaxInitStateChangeDepth) {
            if (dropped++ == 0) {
                const Result<NameLease> name = ReadName(change.feature);
                Log::Error(LogModularGameplay,
                           "Init state handlers keep changing feature {Feature} of actor #{Actor}; "
                           "its further changes are not announced",
                           TextOf(name), change.actor.slot);
            }

            continue;
        }

        ++feature->announced;
        depth_ = change.depth + 1;
        Deliver(change);
    }

    if (dropped > 1) {
        Log::Error(LogModularGameplay, "{Count} init state changes were not announced", dropped);
    }

    changes_.Clear();
    if (changes_.Capacity() > MaxKeptInitStateChanges) {
        changes_.Empty();
    }

    nextChange_ = 0;
    depth_ = 0;
    processing_ = false;
}

void ActorInitStates::DropAnnounced() noexcept {
    if (nextChange_ >= MinDroppedInitStateChanges && nextChange_ * 2 >= changes_.Size()) {
        (void)changes_.TryRemoveAt(0, nextChange_);
        nextChange_ = 0;
    }
}

FeatureRecord* ActorInitStates::FindChanged(const PendingChange& change) noexcept {
    FeatureActor* record = actors_.Find(change.actor);
    if (record == nullptr || !world_->HasActor(change.actor) ||
        world_->IsDestroyRequested(change.actor)) {
        return nullptr;
    }

    FeatureRecord* feature = FindFeature(*record, change.feature);
    return feature != nullptr && feature->serial == change.featureSerial ? feature : nullptr;
}

Result<void> ActorInitStates::CollectWatches(const PendingChange& change,
                                             Array<SharedPtr<InitStateWatch>>& out) const noexcept {
    if (change.only) {
        return out.TryPushBack(change.only);
    }

    const FeatureActor& record = *actors_.Find(change.actor);
    const auto collect = [&](const Array<SharedPtr<InitStateWatch>>& list) noexcept {
        for (const SharedPtr<InitStateWatch>& watch : list) {
            if (watch->serial < change.serial && Matches(*watch, change.feature, change.state)) {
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
    Array<SharedPtr<InitStateWatch>> watches(allocator_);
    if (auto collected = CollectWatches(change, watches); !collected) {
        const Result<NameLease> name = ReadName(change.feature);
        Log::Error(LogModularGameplay,
                   "Watchers were not told that feature {Feature} of actor #{Actor} changed its "
                   "init state: {Error}",
                   TextOf(name), change.actor.slot, ErrorCodeName(collected.Error()));
        return;
    }

    for (const SharedPtr<InitStateWatch>& watch : watches) {
        // 앞의 처리기가 Actor나 기능을 지웠으면 남은 감시도 부르지 않는다.
        if (FindChanged(change) == nullptr) {
            return;
        }

        if (!watch->removed) {
            watch->handler(InitStateChange{*world_, change.actor, change.feature,
                                           LiveImplementer(change.implementer), change.state});
        }
    }
}

} // namespace rocks::detail
