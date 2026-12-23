#include "ActorCapture.h"
#include "SavedFields.h"
#include "WorldSaveLog.h"

#include <Object/ConstructionContext.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::world_save {

namespace {

ObjectHandle FindRoot(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

} // namespace

bool MeasureRootWorld(World& world, ObjectHandle actor, Transform& out) noexcept {
    // 만드는 중이라 자리를 아직 쓰지 않은 Actor다.
    if (auto pending = world.GetPendingRootWorld(actor); pending) {
        out = pending.Value();
        return true;
    }

    const ObjectHandle root = FindRoot(world, actor);
    if (root.IsNull()) {
        return false;
    }

    const bool anchored = world.GetComponentAnchor(root).IsOk();
    bool measured = false;
    (void)world.With<SceneComponent>(root, [&](SceneComponent& scene) noexcept {
        // 부모도 앵커도 없으면 상대 값이 곧 World 값이다. 행렬을 거치지 않아 값이 그대로 남는다.
        auto placed = anchored || !scene.Parent().IsNull()
                          ? scene.TryWorldTransform()
                          : Result<Transform>::Success(scene.RelativeTransform());
        if (placed) {
            out = placed.Value();
            measured = true;
        }
    });
    return measured;
}

bool MeasureFreeRoot(World& world, ObjectHandle actor, Transform& out) noexcept {
    auto free =
        world.With<SceneComponent>(FindRoot(world, actor), [](SceneComponent& scene) noexcept {
            return scene.Parent().IsNull() && scene.Mobility() == ComponentMobility::Movable;
        });
    return free && free.Value() && MeasureRootWorld(world, actor, out);
}

Result<void> ListObjects(World& world, ObjectHandle actor, Array<ObjectHandle>& out) noexcept {
    if (auto pushed = out.TryPushBack(actor); !pushed) {
        return pushed;
    }

    return world.With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
        for (const ObjectHandle component : value.Components()) {
            if (component.IsNull()) {
                continue;
            }

            if (auto pushed = out.TryPushBack(component); !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    });
}

Result<void> CaptureWholeActor(Allocator& allocator, World& world, ObjectHandle actor,
                               const Guid& entity, SavedActor& out) noexcept {
    ObjectRegistry& registry = world.Objects();
    Array<ObjectHandle> handles(allocator);
    if (auto listed = ListObjects(world, actor, handles); !listed) {
        return listed;
    }

    for (const ObjectHandle handle : handles) {
        SavedObject object(allocator);
        if (handle != actor) {
            // 게임이 파괴를 요청했다. 지운 것과 같다.
            if (world.IsPendingDestroy(handle)) {
                continue;
            }

            auto origin = registry.GetOrigin(world.Access(), handle);
            if (!origin || origin.Value() == ObjectOrigin::Runtime) {
                continue;
            }

            if (auto path = registry.GetObjectPath(world.Access(), handle, object.path); !path) {
                return path;
            }

            // 이름 없는 Component는 다시 찾을 수 없다.
            if (object.path.IsEmpty()) {
                continue;
            }
        }

        auto type = registry.AcquireType(world.Access(), handle);
        if (!type || !HasSavedFields(type.Value())) {
            continue;
        }

        object.type = type.Value().Schema().id;
        auto record = EncodeSavedFields(allocator, registry, world.Access(), handle,
                                        SavedObjectName{entity, object.path.View()});
        if (!record) {
            if (record.Error() == ErrorCode::OutOfMemory) {
                return Result<void>::Failure(record.Error());
            }

            Log::Error(LogWorldSave,
                       "The values of {Object} in actor {Entity} could not be saved: {Error}",
                       object.path.View(), entity, ErrorCodeName(record.Error()));
            continue;
        }

        object.record = Move(record.Value());
        if (auto pushed = out.objects.TryPushBack(Move(object)); !pushed) {
            return pushed;
        }
    }

    out.hasRoot = MeasureRootWorld(world, actor, out.rootWorld);
    return Result<void>::Success();
}

void NotifyRestoredObjects(World& world, ObjectHandle actor, const SavedActor& saved) noexcept {
    ObjectRegistry& registry = world.Objects();
    for (const SavedObject& object : saved.objects) {
        ObjectHandle target = actor;
        if (!object.path.IsEmpty()) {
            auto found = registry.FindObject(world.Access(), actor, object.path.View());
            if (!found) {
                continue; // 콘텐츠에서 빠진 Component다
            }

            target = found.Value();
        }

        // 타입이 달라 되돌리지 않은 객체는 레벨이 준 값 그대로다.
        auto type = registry.AcquireType(world.Access(), target);
        if (type && type.Value().Schema().id == object.type) {
            world.NotifySavedValuesRestored(target);
        }
    }
}

Result<void> ApplySavedActor(Allocator& allocator, ConstructionContext& transaction,
                             ObjectHandle actor, const Guid& entity, SavedActor& saved) noexcept {
    for (usize index = 0; index < saved.objects.Size();) {
        SavedObject& object = saved.objects[index];
        object.applied.Clear();
        ObjectHandle target = actor;
        if (!object.path.IsEmpty()) {
            auto found = transaction.FindObject(actor, object.path.View());
            if (!found) {
                if (found.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(found.Error());
                }

                // 콘텐츠에서 빠진 Component다. 기록은 남긴다.
                ++index;
                continue;
            }

            target = found.Value();
        }

        auto type = transaction.AcquireType(target);
        if (!type) {
            return Result<void>::Failure(type.Error());
        }

        if (type.Value().Schema().id != object.type) {
            Log::Warning(LogWorldSave,
                         "{Object} in actor {Entity} was saved with the class {Saved} but is now "
                         "{Current}. Its saved values are not used",
                         object.path.View(), entity, object.type, type.Value().Schema().id);
            ++index;
            continue;
        }

        auto applied =
            ApplySavedFields(allocator, transaction, target, object.record.View(),
                             SavedObjectName{entity, object.path.View()}, object.applied);
        if (!applied) {
            return Result<void>::Failure(applied.Error());
        }

        // 쓸 수 없는 값은 버린다. 남겨 두면 도착할 때 되돌린 값으로 잘못 본다.
        if (applied.Value()) {
            ++index;
        } else {
            (void)saved.objects.TryRemoveAt(index);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::world_save
