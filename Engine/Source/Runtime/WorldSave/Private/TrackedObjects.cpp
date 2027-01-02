#include "TrackedObjects.h"
#include "ActorCapture.h"
#include "SavedFieldCapture.h"

#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::world_save {

namespace {

// 저장 필드가 있는 객체를 기준과 함께 적는다. saved는 되돌린 필드를 가린다(없으면 null).
Result<void> TrackObject(Allocator& allocator, World& world, ObjectHandle actor,
                         ObjectHandle object, const Guid& entity, const SavedActor* restored,
                         Array<TrackedObject>& out) noexcept {
    ObjectRegistry& objects = world.Objects();
    auto type = objects.AcquireType(world.Access(), object);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (!HasSavedFields(type.Value())) {
        return Result<void>::Success();
    }

    TrackedObject tracked(allocator);
    tracked.type = type.Value().Schema().id;
    tracked.isUsed = UsesSavedFields(world, object, type.Value());
    if (object != actor) {
        if (auto path = objects.GetObjectPath(world.Access(), object, tracked.path); !path) {
            return path;
        }

        // 이름 없는 Component는 다시 찾을 수 없다.
        if (tracked.path.IsEmpty()) {
            return Result<void>::Success();
        }
    }

    auto record = EncodeSavedFields(allocator, objects, world.Access(), object,
                                    SavedObjectName{entity, tracked.path.View()});
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    if (auto hashed = HashSavedFields(allocator, record.Value().View(), tracked.baseline);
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

    return out.TryPushBack(Move(tracked));
}

// 객체 하나의 달라진 값을 out에 넣는다. 게임이 지운 Component도 Unreadable이다. 실패는 할당뿐이다.
Result<SavedFieldCapture> CaptureObject(Allocator& allocator, World& world, ObjectHandle actor,
                                        const Guid& entity, TrackedObject& tracked,
                                        SavedActor& out) noexcept {
    using Out = Result<SavedFieldCapture>;
    ObjectRegistry& objects = world.Objects();
    ObjectHandle object = actor;
    if (!tracked.path.IsEmpty()) {
        auto found = objects.FindObject(world.Access(), actor, tracked.path.View());
        if (!found) {
            // 게임이 지운 Component다. 지운 사실은 담지 않는다.
            return found.Error() == ErrorCode::OutOfMemory
                       ? Out::Failure(found.Error())
                       : Out::Success(SavedFieldCapture::Unreadable);
        }

        object = found.Value();
        // 파괴를 요청했거나, 파괴했지만 아직 회수하지 않은 Component다. 지운 것과 같다.
        const auto lifecycle = objects.InspectLifecycle(world.Access(), object);
        if (world.IsPendingDestroy(object) || !lifecycle ||
            lifecycle.Value() != ObjectLifecycle::Alive) {
            return Out::Success(SavedFieldCapture::Unreadable);
        }
    }

    Array<uint8> record(allocator);
    auto captured = CaptureSavedFields(allocator, world, object,
                                       SavedObjectName{entity, tracked.path.View()}, record);
    if (!captured) {
        return captured;
    }

    tracked.isUsed = captured.Value() != SavedFieldCapture::Unused;
    if (captured.Value() != SavedFieldCapture::Captured) {
        return captured;
    }

    auto changed = KeepChangedFields(allocator, record.View(), tracked.baseline.View());
    if (!changed) {
        return Out::Failure(changed.Error());
    }

    if (changed.Value().IsEmpty()) {
        return captured;
    }

    SavedObject entry(allocator);
    entry.type = tracked.type;
    entry.record = Move(changed.Value());
    if (auto named = entry.path.TryAssign(tracked.path.View()); !named) {
        return Out::Failure(named.Error());
    }

    if (auto pushed = out.objects.TryPushBack(Move(entry)); !pushed) {
        return Out::Failure(pushed.Error());
    }

    return captured;
}

Result<void> KeepObject(Allocator& allocator, const SavedActor& from, StringView path, TypeId type,
                        SavedActor& out) noexcept {
    const SavedObject* object = from.Find(path, type);
    if (object == nullptr) {
        return Result<void>::Success();
    }

    SavedObject copy(allocator);
    copy.type = object->type;
    if (auto named = copy.path.TryAssign(object->path.View()); !named) {
        return named;
    }

    if (auto copied = copy.record.TryAppend(object->record.View()); !copied) {
        return copied;
    }

    return out.objects.TryPushBack(Move(copy));
}

} // namespace

Result<void> TrackSavedObjects(Allocator& allocator, World& world, ObjectHandle actor,
                               const Guid& entity, const SavedActor* restored,
                               Array<TrackedObject>& out) noexcept {
    Array<ObjectHandle> handles(allocator);
    if (auto listed = ListObjects(world, actor, handles); !listed) {
        return listed;
    }

    ErrorCode failure = ErrorCode::None;
    for (const ObjectHandle object : handles) {
        // 객체 하나를 담지 못해도 나머지는 담는다.
        auto added = TrackObject(allocator, world, actor, object, entity, restored, out);
        if (!added) {
            failure = added.Error();
        }
    }

    return failure == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(failure);
}

Result<bool> CaptureTrackedObjects(Allocator& allocator, World& world, ObjectHandle actor,
                                   const Guid& entity, Span<TrackedObject> tracked,
                                   const SavedActor* before, SavedActor& out) noexcept {
    bool isUsed = false;
    for (TrackedObject& object : tracked) {
        const auto captured = CaptureObject(allocator, world, actor, entity, object, out);
        if (!captured) {
            return Result<bool>::Failure(captured.Error());
        }

        isUsed = isUsed || object.isUsed;
        // 읽지 못한 값은 앞의 기록을 이어 간다. 지운 Component가 마지막에 저장할 것이 없다고 했으면
        // 버린다.
        if (captured.Value() == SavedFieldCapture::Unreadable && object.isUsed &&
            before != nullptr) {
            if (auto kept = KeepObject(allocator, *before, object.path.View(), object.type, out);
                !kept) {
                return Result<bool>::Failure(kept.Error());
            }
        }
    }

    // 지금 레벨에 없는 객체의 기록이다. 콘텐츠를 잠시 뺀 빌드에서 잃지 않게 그대로 둔다.
    if (before != nullptr) {
        for (const SavedObject& object : before->objects) {
            bool known = false;
            for (const TrackedObject& entry : tracked) {
                known = known || object.Matches(entry.path.View(), entry.type);
            }

            if (known) {
                continue;
            }

            if (auto kept = KeepObject(allocator, *before, object.path.View(), object.type, out);
                !kept) {
                return Result<bool>::Failure(kept.Error());
            }
        }
    }

    return Result<bool>::Success(isUsed);
}

} // namespace rocks::world_save
