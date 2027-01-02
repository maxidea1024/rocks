#include "LevelActorTracker.h"
#include "ActorCapture.h"
#include "WorldSaveLog.h"

#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::world_save {

namespace {

bool SameTransform(const Transform& a, const Transform& b) noexcept {
    return a.translation == b.translation && a.scale == b.scale && a.rotation.x == b.rotation.x &&
           a.rotation.y == b.rotation.y && a.rotation.z == b.rotation.z &&
           a.rotation.w == b.rotation.w;
}

} // namespace

Result<void> LevelActorTracker::Track(World& world, ObjectHandle actor, const Guid& entity,
                                      SavedActorArrival& arrival) noexcept {
    const SavedActor* restored = saved_.actors.Find(entity);
    TrackedActor tracked(allocator_);
    auto listed = TrackSavedObjects(allocator_, world, actor, entity, restored, tracked.objects);
    if (!tracked.objects.IsEmpty()) {
        auto level =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.GetLevel(); });
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        tracked.level = level.Value();
        tracked.hasRoot = MeasureFreeRoot(world, actor, tracked.root);
        if (restored != nullptr && restored->hasRoot) {
            if (tracked.hasRoot) {
                arrival.placeRoot = true;
                arrival.rootWorld = restored->rootWorld;
                tracked.rootRestored = true;
            } else {
                Log::Warning(LogWorldSave,
                             "Actor {Entity} has a saved position, but its root is now attached "
                             "or not movable. The level's position is kept",
                             entity);
            }
        }

        auto entities = levels_.FindOrAddWith(tracked.level, [this]() noexcept {
            return Result<Array<Guid>>::Success(Array<Guid>(allocator_));
        });
        if (!entities) {
            return Result<void>::Failure(entities.Error());
        }

        if (auto pushed = entities.Value().value->TryPushBack(entity); !pushed) {
            return pushed;
        }

        if (auto inserted = live_.InsertOrAssign(entity, Move(tracked)); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    return Move(listed);
}

// 지금 값을 담는다. 담지 못한 객체는 앞서 담은 값을 그대로 둔다.
Result<void> LevelActorTracker::CaptureActor(World& world, const Guid& entity,
                                             TrackedActor& actor) noexcept {
    const ObjectHandle handle = world.FindActorByEntityId(entity);
    if (handle.IsNull()) {
        return Result<void>::Success();
    }

    SavedActor* before = saved_.actors.Find(entity);
    SavedActor next(allocator_);
    const auto isUsed = CaptureTrackedObjects(allocator_, world, handle, entity,
                                              actor.objects.View(), before, next);
    if (!isUsed) {
        return Result<void>::Failure(isUsed.Error());
    }

    if (isUsed.Value()) {
        CaptureRoot(world, handle, entity, before, actor, next);
    } else if (before != nullptr && before->hasRoot && !next.IsEmpty()) {
        // 지금 레벨에 없는 객체의 기록만 이어 간다. 자리도 그 기록의 것이다.
        next.hasRoot = true;
        next.rootWorld = before->rootWorld;
    }

    if (next.IsEmpty()) {
        saved_.actors.Erase(entity);
        return Result<void>::Success();
    }

    if (before != nullptr) {
        *before = Move(next);
        return Result<void>::Success();
    }

    auto inserted = saved_.actors.InsertOrAssign(entity, Move(next));
    return inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
}

void LevelActorTracker::CaptureRoot(World& world, ObjectHandle handle, const Guid& entity,
                                    const SavedActor* before, TrackedActor& actor,
                                    SavedActor& out) noexcept {
    Transform now;
    const bool measured = MeasureFreeRoot(world, handle, now);
    if (measured != actor.hasRoot) {
        // 부모가 다르면 위치의 뜻이 달라진다. 부착은 담지 않으므로 위치도 담지 않는다.
        if (!actor.rootWarned) {
            actor.rootWarned = true;
            Log::Warning(LogWorldSave,
                         "The root of actor {Entity} was attached, detached or removed during "
                         "play. That is not saved, so its position is not saved either",
                         entity);
        }

        return;
    }

    if (measured && (actor.rootRestored || !SameTransform(now, actor.root))) {
        out.hasRoot = true;
        out.rootWorld = now;
    } else if (!measured && before != nullptr && before->hasRoot) {
        // 이번 빌드의 레벨이 루트를 붙이거나 굳혀 되돌리지 못한 자리다. 레벨이 다시 바뀌면 쓴다.
        out.hasRoot = true;
        out.rootWorld = before->rootWorld;
    }
}

void LevelActorTracker::CaptureLevel(World& world, ObjectHandle level) noexcept {
    Array<Guid>* entities = levels_.Find(level);
    if (entities == nullptr) {
        return;
    }

    const Array<Guid> leaving = Move(*entities);
    levels_.Erase(level);
    for (const Guid& entity : leaving) {
        TrackedActor* actor = live_.Find(entity);
        if (actor == nullptr || actor->level != level) {
            continue;
        }

        if (auto captured = CaptureActor(world, entity, *actor); !captured) {
            Log::Error(LogWorldSave,
                       "The state of actor {Entity} could not be kept while its level leaves "
                       "the world: {Error}",
                       entity, ErrorCodeName(captured.Error()));
        }

        live_.Erase(entity);
    }
}

Result<void> LevelActorTracker::CaptureAll(World& world) noexcept {
    ErrorCode failure = ErrorCode::None;
    live_.ForEach([&](const Guid& entity, TrackedActor& actor) noexcept {
        if (failure != ErrorCode::None) {
            return;
        }

        if (auto captured = CaptureActor(world, entity, actor); !captured) {
            failure = captured.Error();
        }
    });
    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

} // namespace rocks::world_save
