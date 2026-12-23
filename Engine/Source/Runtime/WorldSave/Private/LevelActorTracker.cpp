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

// 저장 필드가 있는 객체를 기준과 함께 적는다. saved는 되돌린 필드를 가린다(없으면 null).
Result<void> LevelActorTracker::TrackObject(World& world, ObjectHandle actor, ObjectHandle object,
                                            const Guid& entity, const SavedActor* restored,
                                            TrackedActor& out) noexcept {
    ObjectRegistry& objects = world.Objects();
    auto type = objects.AcquireType(world.Access(), object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!HasSavedFields(type.Value())) {
        return Result<void>::Success();
    }

    TrackedObject tracked(allocator_);
    tracked.type = type.Value().Schema().id;
    if (object != actor) {
        if (auto path = objects.GetObjectPath(world.Access(), object, tracked.path); !path) {
            return path;
        }

        // 이름 없는 Component는 다시 찾을 수 없다.
        if (tracked.path.IsEmpty()) {
            return Result<void>::Success();
        }
    }

    auto record = EncodeSavedFields(allocator_, objects, world.Access(), object,
                                    SavedObjectName{entity, tracked.path.View()});
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    if (auto hashed = HashSavedFields(allocator_, record.Value().View(), tracked.baseline);
        !hashed) {
        return hashed;
    }

    const SavedObject* applied =
        restored != nullptr ? restored->Find(tracked.path.View(), tracked.type) : nullptr;
    if (applied != nullptr) {
        for (SavedFieldHash& field : tracked.baseline) {
            field.restored = applied->applied.Contains(field.field);
        }
    }

    return out.objects.TryPushBack(Move(tracked));
}

Result<void> LevelActorTracker::Track(World& world, ObjectHandle actor, const Guid& entity,
                                      SavedActorArrival& arrival) noexcept {
    Array<ObjectHandle> handles(allocator_);
    if (auto listed = ListObjects(world, actor, handles); !listed) {
        return listed;
    }

    const SavedActor* restored = saved_.actors.Find(entity);
    TrackedActor tracked(allocator_);
    ErrorCode failure = ErrorCode::None;
    for (const ObjectHandle object : handles) {
        // 객체 하나를 담지 못해도 나머지는 담는다.
        if (auto added = TrackObject(world, actor, object, entity, restored, tracked); !added) {
            failure = added.Error();
        }
    }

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

    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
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
    for (const TrackedObject& object : actor.objects) {
        auto captured = CaptureObject(world, handle, entity, object, next);
        if (!captured) {
            return Result<void>::Failure(captured.Error());
        }

        if (!captured.Value() && before != nullptr) {
            if (auto kept = KeepObject(*before, object.path.View(), object.type, next); !kept) {
                return kept;
            }
        }
    }

    // 지금 레벨에 없는 객체의 기록이다. 콘텐츠를 잠시 뺀 빌드에서 잃지 않게 그대로 둔다.
    if (before != nullptr) {
        for (const SavedObject& object : before->objects) {
            bool known = false;
            for (const TrackedObject& tracked : actor.objects) {
                known = known || object.Matches(tracked.path.View(), tracked.type);
            }

            if (known) {
                continue;
            }

            if (auto kept = KeepObject(*before, object.path.View(), object.type, next); !kept) {
                return kept;
            }
        }
    }

    CaptureRoot(world, handle, entity, before, actor, next);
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

// 객체 하나의 달라진 값을 out에 넣는다. 읽지 못했으면 거짓이고 실패는 할당뿐이다.
Result<bool> LevelActorTracker::CaptureObject(World& world, ObjectHandle actor, const Guid& entity,
                                              const TrackedObject& tracked,
                                              SavedActor& out) noexcept {
    using Out = Result<bool>;
    ObjectRegistry& objects = world.Objects();
    ObjectHandle object = actor;
    if (!tracked.path.IsEmpty()) {
        auto found = objects.FindObject(world.Access(), actor, tracked.path.View());
        if (!found) {
            // 게임이 지운 Component다. 지운 사실은 담지 않는다.
            return found.Error() == ErrorCode::OutOfMemory ? Out::Failure(found.Error())
                                                           : Out::Success(false);
        }

        object = found.Value();
        // 게임이 파괴를 요청해 곧 사라질 Component다. 지운 것과 같다.
        if (world.IsPendingDestroy(object)) {
            return Out::Success(false);
        }
    }

    auto record = EncodeSavedFields(allocator_, objects, world.Access(), object,
                                    SavedObjectName{entity, tracked.path.View()});
    if (!record) {
        if (record.Error() == ErrorCode::OutOfMemory) {
            return Out::Failure(record.Error());
        }

        Log::Error(LogWorldSave,
                   "The values of {Object} in actor {Entity} could not be saved: {Error}",
                   tracked.path.View(), entity, ErrorCodeName(record.Error()));
        return Out::Success(false);
    }

    auto changed = KeepChangedFields(allocator_, record.Value().View(), tracked.baseline.View());
    if (!changed) {
        return Out::Failure(changed.Error());
    }

    if (changed.Value().IsEmpty()) {
        return Out::Success(true);
    }

    SavedObject entry(allocator_);
    entry.type = tracked.type;
    entry.record = Move(changed.Value());
    if (auto named = entry.path.TryAssign(tracked.path.View()); !named) {
        return Out::Failure(named.Error());
    }

    if (auto pushed = out.objects.TryPushBack(Move(entry)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return Out::Success(true);
}

Result<void> LevelActorTracker::KeepObject(const SavedActor& from, StringView path, TypeId type,
                                           SavedActor& out) noexcept {
    const SavedObject* object = from.Find(path, type);
    if (object == nullptr) {
        return Result<void>::Success();
    }

    SavedObject copy(allocator_);
    copy.type = object->type;
    if (auto named = copy.path.TryAssign(object->path.View()); !named) {
        return named;
    }

    if (auto copied = copy.record.TryAppend(object->record.View()); !copied) {
        return copied;
    }

    return out.objects.TryPushBack(Move(copy));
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
