#include "ChildActorTracker.h"
#include "ActorCapture.h"
#include "WorldSaveLog.h"

#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::world_save {

namespace {

// actor와 그 위의 부모가 모두 남아 있는지다.
bool IsStaying(World& world, ObjectHandle actor, const HashSet<ObjectHandle>& leaving) noexcept {
    if (actor.IsNull()) {
        return false;
    }

    for (ObjectHandle above = actor; !above.IsNull(); above = world.ParentActorOf(above)) {
        if (world.IsPendingDestroy(above) || leaving.Contains(above)) {
            return false;
        }
    }

    return true;
}

// 깨어나기를 마쳤고 더 기다릴 시작이 없는지다. 꺼진 Actor는 켤 때까지 시작하지 않는다.
bool IsSettled(World& world, ObjectHandle actor) noexcept {
    auto state = world.GetActorState(actor);
    if (!state || state.Value() != ActorState::Initialized) {
        return state && state.Value() == ActorState::Playing;
    }

    auto enabled =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.IsEnabled(); });
    return enabled && !enabled.Value();
}

} // namespace

SavedChild* ChildActorTracker::FindWaiting(const SavedChildActor& child) noexcept {
    SavedChild* saved = saved_.children.Find(child.entity);
    // 부모가 컴포넌트의 클래스를 바꾸면 앞 클래스의 자식이 먼저 왔다 간다. 맞는 것을 기다린다.
    if (saved == nullptr || saved->state != SavedChildState::Waiting || saved->type != child.type) {
        return nullptr;
    }

    if (child.parent == child.root) {
        return saved;
    }

    // 부모가 기록과 다른 자식이면 그 자손도 기록의 것이 아니다.
    const SavedChild* parent = saved_.children.Find(child.parent);
    return parent != nullptr && parent->state == SavedChildState::Used ? saved : nullptr;
}

Result<void> ChildActorTracker::Apply(ConstructionContext& transaction,
                                      const SavedChildActor& child) noexcept {
    SavedChild* saved = FindWaiting(child);
    return saved != nullptr
               ? ApplySavedActor(allocator_, transaction, child.actor, child.entity, saved->values)
               : Result<void>::Success();
}

void ChildActorTracker::Track(World& world, const SavedChildActor& child) noexcept {
    SavedChild* restored = FindWaiting(child);
    if (restored != nullptr) {
        restored->state = SavedChildState::Used;
    }

    if (auto tracked = TrackValues(world, child, restored); !tracked) {
        Log::Error(LogWorldSave,
                   "Some values of child actor {Entity} will not be saved with the world: {Error}",
                   child.entity, ErrorCodeName(tracked.Error()));
    }

    if (restored != nullptr) {
        NotifyRestoredObjects(world, child.actor, restored->values);
    }
}

Result<void> ChildActorTracker::TrackValues(World& world, const SavedChildActor& child,
                                            const SavedChild* restored) noexcept {
    auto level = world.GetActorLevel(child.actor);
    if (!level) {
        return Result<void>::Failure(level.Error());
    }

    TrackedChild tracked(allocator_);
    tracked.level = level.Value();
    tracked.parent = child.parent;
    tracked.root = child.root;
    tracked.rootFromLevel = child.rootFromLevel;
    tracked.type = child.type;
    auto listed =
        TrackSavedObjects(allocator_, world, child.actor, child.entity,
                          restored != nullptr ? &restored->values : nullptr, tracked.objects);
    auto inserted = live_.InsertOrAssign(child.entity, Move(tracked));
    return inserted ? Move(listed) : Result<void>::Failure(inserted.Error());
}

void ChildActorTracker::End(const Guid& entity, bool failed) noexcept {
    live_.Erase(entity);
    SavedChild* saved = saved_.children.Find(entity);
    if (saved != nullptr && saved->state == SavedChildState::Used) {
        saved->state = failed ? SavedChildState::Waiting : SavedChildState::Ended;
    }
}

Result<void> ChildActorTracker::DropStale(World& world,
                                          const HashSet<ObjectHandle>& leaving) noexcept {
    Array<Guid> stale(allocator_);
    ErrorCode failure = ErrorCode::None;
    saved_.children.ForEach([&](const Guid& entity, SavedChild& saved) noexcept {
        bool drop = saved.state == SavedChildState::Ended;
        if (!drop) {
            // 쓴 기록의 자식은 처음 값을 적지 못했어도(할당 실패) 살아 있으면 기록을 지킨다.
            const bool used = saved.state == SavedChildState::Used;
            const ObjectHandle actor =
                used || live_.Contains(entity) ? world.FindActorByEntityId(entity) : ObjectHandle{};
            const bool stays = IsStaying(world, actor, leaving);
            // 부모나 자식이 시작했으면 지금 자식은 부모가 고른 것이다. 기다리던 기록은 더 오지 않을
            // 클래스의 것이다.
            drop = used ? !stays
                        : stays && (IsSettled(world, actor) ||
                                    IsSettled(world, world.ParentActorOf(actor)));
        }

        if (!drop) {
            return;
        }

        if (auto pushed = stale.TryPushBack(entity); !pushed) {
            failure = pushed.Error();
        }
    });
    if (failure != ErrorCode::None) {
        return Result<void>::Failure(failure);
    }

    for (const Guid& entity : stale) {
        saved_.children.Erase(entity);
    }

    return Result<void>::Success();
}

Result<void> ChildActorTracker::DropRootless(World& world, ObjectHandle leavingLevel,
                                             const HashSet<ObjectHandle>& leaving) noexcept {
    HashSet<Guid> returning(allocator_);
    ErrorCode failure = ErrorCode::None;
    for (const SavedSpawn& spawn : saved_.spawned) {
        spawn.actors.ForEach([&](const Guid& entity, const SavedActor&) noexcept {
            if (auto added = returning.Add(entity); !added) {
                failure = added.Error();
            }
        });
    }

    Array<Guid> stale(allocator_);
    saved_.children.ForEach([&](const Guid& entity, const SavedChild& saved) noexcept {
        if (saved.rootFromLevel || returning.Contains(saved.root)) {
            return;
        }

        const ObjectHandle root = world.FindActorByEntityId(saved.root);
        auto level = world.GetActorLevel(root);
        if (level && level.Value() != leavingLevel && IsStaying(world, root, leaving)) {
            return;
        }

        if (auto pushed = stale.TryPushBack(entity); !pushed) {
            failure = pushed.Error();
        }
    });
    if (failure != ErrorCode::None) {
        return Result<void>::Failure(failure);
    }

    for (const Guid& entity : stale) {
        saved_.children.Erase(entity);
    }

    return Result<void>::Success();
}

bool ChildActorTracker::HasWaitingAbove(World& world, ObjectHandle child) const noexcept {
    for (ObjectHandle actor = child; !actor.IsNull(); actor = world.ParentActorOf(actor)) {
        const SavedChild* saved = saved_.children.Find(world.GetEntityId(actor));
        if (saved != nullptr && saved->state == SavedChildState::Waiting) {
            return true;
        }
    }

    return false;
}

// 지금 값을 담는다. 달라진 것이 없고 자손도 없으면 기록을 두지 않는다.
Result<void> ChildActorTracker::Capture(World& world, const Guid& entity, TrackedChild& child,
                                        const HashSet<ObjectHandle>& leaving) noexcept {
    const ObjectHandle actor = world.FindActorByEntityId(entity);
    if (!IsStaying(world, actor, leaving) || HasWaitingAbove(world, actor)) {
        return Result<void>::Success();
    }

    SavedChild next(allocator_);
    next.parent = child.parent;
    next.root = child.root;
    next.rootFromLevel = child.rootFromLevel;
    next.type = child.type;
    next.state = SavedChildState::Used;
    const SavedChild* before = saved_.children.Find(entity);
    auto captured =
        CaptureTrackedObjects(allocator_, world, actor, entity, child.objects.View(),
                              before != nullptr ? &before->values : nullptr, next.values);
    if (!captured) {
        return Result<void>::Failure(captured.Error());
    }

    if (next.values.IsEmpty() && !saved_.children.HasUnder(entity)) {
        // 자손이 나중에 담길 수 있다. 자손의 기록은 부모의 기록이 있어야 읽힌다.
        Array<ObjectHandle> below(allocator_);
        if (auto listed = world.CollectChildActors(actor, false, below); !listed) {
            return Move(listed);
        }

        if (below.IsEmpty()) {
            saved_.children.Erase(entity);
            return Result<void>::Success();
        }
    }

    return saved_.children.Set(entity, Move(next));
}

void ChildActorTracker::CaptureLevel(World& world, ObjectHandle level,
                                     const HashSet<ObjectHandle>& leaving) noexcept {
    if (live_.IsEmpty() && saved_.children.Count() == 0) {
        return;
    }

    if (auto dropped = DropStale(world, leaving); !dropped) {
        Log::Error(LogWorldSave,
                   "Child actors that the game destroyed may come back with their values: {Error}",
                   ErrorCodeName(dropped.Error()));
    }

    live_.ForEach([&](const Guid& entity, TrackedChild& child) noexcept {
        if (child.level != level) {
            return;
        }

        if (auto captured = Capture(world, entity, child, leaving); !captured) {
            Log::Error(LogWorldSave,
                       "The state of child actor {Entity} could not be kept while its level "
                       "leaves the world: {Error}",
                       entity, ErrorCodeName(captured.Error()));
        }
    });
    // 레벨이 다시 올라오면 쓴다.
    saved_.children.ForEach([&](const Guid& entity, SavedChild& saved) noexcept {
        if (saved.state != SavedChildState::Used) {
            return;
        }

        auto home = world.GetActorLevel(world.FindActorByEntityId(entity));
        if (home && home.Value() == level) {
            saved.state = SavedChildState::Waiting;
        }
    });
    (void)live_.EraseIf(
        [&](const Guid&, const TrackedChild& child) noexcept { return child.level == level; });
}

Result<void> ChildActorTracker::CaptureAll(World& world,
                                           const HashSet<ObjectHandle>& leaving) noexcept {
    if (auto dropped = DropStale(world, leaving); !dropped) {
        return dropped;
    }

    ErrorCode failure = ErrorCode::None;
    live_.ForEach([&](const Guid& entity, TrackedChild& child) noexcept {
        if (failure != ErrorCode::None) {
            return;
        }

        if (auto captured = Capture(world, entity, child, leaving); !captured) {
            failure = captured.Error();
        }
    });
    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

} // namespace rocks::world_save
