#include <Core/Diagnostics/Log.h>
#include <World/ActorPlacement.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Movement/MovementComponent.generated.h>
#include <World/Movement/MovementComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/PrimitiveComponent.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <World/WorldLog.h>

// 움직인 Actor의 목록과, 서버가 옮기는 Actor다(Docs/Design/EngineRuntime 44.15절).
namespace rocks {

ObjectHandle World::RootOf(ObjectHandle actor) noexcept {
    auto root = With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

Result<void> World::TrackActorTransform(ObjectHandle actor,
                                        ActorTransformTracking tracking) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    record->transformTracking = tracking;
    tracksPlacements_ = tracksPlacements_ || tracking != ActorTransformTracking::None;
    if (tracking == ActorTransformTracking::None) {
        // 목록에 남은 항목은 꺼낼 때 버린다.
        record->moved = false;
        record->teleported = false;
        record->ownMoved = false;
        record->ownTeleported = false;
    }

    (void)With<SceneComponent>(RootOf(actor), [tracking](SceneComponent& root) noexcept {
        root.placementTracking_ = tracking;
    });
    return Result<void>::Success();
}

World::ComponentRecord* World::FindComponentRecord(ObjectHandle component) noexcept {
    ComponentRecord* record = componentRecords_.Find(component.slot);
    return record != nullptr && record->component == component ? record : nullptr;
}

const World::ComponentRecord* World::FindComponentRecord(ObjectHandle component) const noexcept {
    const ComponentRecord* record = componentRecords_.Find(component.slot);
    return record != nullptr && record->component == component ? record : nullptr;
}

Result<void> World::TrackComponentTransform(ObjectHandle component,
                                            ComponentTransformTracking tracking) noexcept {
    ComponentRecord* record = FindComponentRecord(component);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    record->transformTracking = tracking;
    tracksPlacements_ = tracksPlacements_ || tracking != ComponentTransformTracking::None;
    if (tracking == ComponentTransformTracking::None) {
        record->moved = false;
        record->teleported = false;
    }

    (void)With<Component>(
        component, [tracking](Component& value) noexcept { value.transformTracking_ = tracking; });
    return Result<void>::Success();
}

void World::MarkComponentMoved(ObjectHandle component, bool teleported) noexcept {
    ComponentRecord* record = FindComponentRecord(component);
    if (record == nullptr || record->transformTracking == ComponentTransformTracking::None) {
        return;
    }

    record->teleported = record->teleported || teleported;
    if (!record->moved) {
        record->moved = true;
        movedComponentsLost_ = !movedComponents_.TryPushBack(component) || movedComponentsLost_;
    }
}

Result<void> World::TakeMovedComponents(Array<MovedComponent>& out) noexcept {
    out.Clear();
    usize count = movedComponents_.Size();
    if (movedComponentsLost_) {
        count = 0;
        componentRecords_.ForEach([&count](const uint32&, ComponentRecord& record) noexcept {
            count += record.moved ? 1 : 0;
        });
    }

    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    const auto take = [&out](ComponentRecord& record) noexcept {
        // 자리는 위에서 잡았다.
        (void)out.TryPushBack(MovedComponent{
            .component = record.component, .actor = record.actor, .teleported = record.teleported});
        record.moved = false;
        record.teleported = false;
    };
    if (movedComponentsLost_) {
        componentRecords_.ForEach([&take](const uint32&, ComponentRecord& record) noexcept {
            if (record.moved) {
                take(record);
            }
        });
    } else {
        for (const ObjectHandle component : movedComponents_) {
            if (ComponentRecord* record = FindComponentRecord(component);
                record != nullptr && record->moved) {
                take(*record);
            }
        }
    }

    movedComponents_.Clear();
    movedComponentsLost_ = false;
    return Result<void>::Success();
}

bool World::TakeComponentTeleport(ObjectHandle component) noexcept {
    ComponentRecord* record = FindComponentRecord(component);
    const bool teleported = record != nullptr && record->teleported;
    if (teleported) {
        record->teleported = false;
    }

    return teleported;
}

void World::MarkActorMoved(ObjectHandle actor, bool teleported) noexcept {
    MarkActorMoved(MovedActor{
        .actor = actor, .teleported = teleported, .ownMoved = true, .ownTeleported = teleported});
}

void World::MarkActorMoved(const MovedActor& moved) noexcept {
    ActorRecord* record = FindActorRecord(moved.actor);
    if (record == nullptr || record->transformTracking == ActorTransformTracking::None) {
        return;
    }

    record->isLoose = moved.isLoose && (record->isLoose || !record->moved);
    record->teleported = record->teleported || moved.teleported;
    record->ownMoved = record->ownMoved || moved.ownMoved;
    record->ownTeleported = record->ownTeleported || moved.ownTeleported;
    if (!record->moved) {
        record->moved = true;
        // 표시는 레코드에 있다. 목록에 넣지 못하면 꺼낼 때 레코드를 모두 훑는다.
        movedActorsLost_ = !movedActors_.TryPushBack(moved.actor) || movedActorsLost_;
    }
}

Result<void> World::TakeMovedActors(Array<MovedActor>& out) noexcept {
    out.Clear();
    usize count = movedActors_.Size();
    if (movedActorsLost_) {
        count = 0;
        for (const ActorRecord& record : actors_) {
            count += record.moved ? 1 : 0;
        }
    }

    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    const auto take = [&out](ActorRecord& record) noexcept {
        // 자리는 위에서 잡았다.
        (void)out.TryPushBack(MovedActor{.actor = record.handle,
                                         .teleported = record.teleported,
                                         .ownMoved = record.ownMoved,
                                         .ownTeleported = record.ownTeleported,
                                         .isLoose = record.isLoose});
        record.moved = false;
        record.teleported = false;
        record.ownMoved = false;
        record.ownTeleported = false;
    };
    if (movedActorsLost_) {
        for (ActorRecord& record : actors_) {
            if (record.moved) {
                take(record);
            }
        }
    } else {
        for (const ObjectHandle actor : movedActors_) {
            if (ActorRecord* record = FindActorRecord(actor); record != nullptr && record->moved) {
                take(*record);
            }
        }
    }

    movedActors_.Clear();
    movedActorsLost_ = false;
    return Result<void>::Success();
}

MovedActor World::TakeActorTeleport(ObjectHandle actor) noexcept {
    MovedActor taken{.actor = actor};
    if (ActorRecord* record = FindActorRecord(actor); record != nullptr) {
        taken.teleported = record->teleported;
        taken.ownTeleported = record->ownTeleported;
        record->teleported = false;
        record->ownTeleported = false;
    }

    return taken;
}

Result<void> World::TakeRerootedActors(Array<ObjectHandle>& out) noexcept {
    out.Clear();
    usize count = rerootedActors_.Size();
    if (rerootedActorsLost_) {
        count = 0;
        for (const ActorRecord& record : actors_) {
            count += record.rerooted ? 1 : 0;
        }
    }

    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    if (rerootedActorsLost_) {
        for (ActorRecord& record : actors_) {
            if (record.rerooted) {
                (void)out.TryPushBack(record.handle);
                record.rerooted = false;
            }
        }
    } else {
        for (const ObjectHandle actor : rerootedActors_) {
            if (ActorRecord* record = FindActorRecord(actor);
                record != nullptr && record->rerooted) {
                (void)out.TryPushBack(actor);
                record->rerooted = false;
            }
        }
    }

    rerootedActors_.Clear();
    rerootedActorsLost_ = false;
    return Result<void>::Success();
}

Result<void> World::SetSpawnTransform(ObjectHandle actor, const Transform& transform) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (record->state != ActorState::Constructed || record->finishing || !transform.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    record->hasSpawnTransform = true;
    record->spawnReplacesRoot = true;
    record->spawnTransform = transform;
    return Result<void>::Success();
}

Result<void> World::SetActorMovedByServer(ObjectHandle actor, bool moved) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (moved && (!record->netReceived || record->netReleased)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    record->movedByServer = moved;
    (void)With<SceneComponent>(RootOf(actor), [moved](SceneComponent& root) noexcept {
        root.SetMovedByServer(root.rootMovedByServer_, moved);
    });
    return Result<void>::Success();
}

Result<void> World::SetComponentMovedByServer(ObjectHandle component, bool moved) noexcept {
    const ComponentRecord* record = FindComponentRecord(component);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (moved && !IsActorHeldByServer(record->actor)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return With<SceneComponent>(component, [moved](SceneComponent& scene) noexcept {
        scene.SetMovedByServer(scene.partMovedByServer_, moved);
    });
}

bool World::IsActorMovedByServer(ObjectHandle actor) const noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    return record != nullptr && record->movedByServer;
}

void World::SetReceivedVelocity(ObjectHandle actor, const Vec3d& velocity) noexcept {
    const ActorRecord* record = FindActorRecord(actor);
    const ObjectHandle root = RootOf(actor);
    if (record == nullptr || root.IsNull()) {
        return;
    }

    (void)With<SceneComponent>(
        root, [&](SceneComponent& scene) noexcept { scene.SetComponentVelocity(velocity); });
    // 서버가 옮기는 동안의 body는 kinematic이라 옮긴 거리에서 속도가 나온다. 여기서 주면 그
    // 속도로 더 간다.
    if (!record->movedByServer) {
        (void)With<PrimitiveComponent>(root, [&](PrimitiveComponent& primitive) noexcept {
            // 용접된 것의 속도를 바꾸면 합친 body 전체가 바뀐다. 그 속도는 weld 루트의 것이다.
            if (!primitive.IsWelded() && primitive.IsSimulatingPhysics()) {
                primitive.SetPhysicsLinearVelocity(velocity);
            }
        });
    }

    for (const ObjectHandle component : record->components) {
        (void)With<MovementComponent>(component, [&](MovementComponent& movement) noexcept {
            if (movement.UpdatedComponent() == root) {
                (void)movement.SetVelocity(velocity);
            }
        });
    }
}

void World::OnActorRootChanged(ObjectHandle actor, ObjectHandle previous,
                               ObjectHandle root) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr || previous == root) {
        return;
    }

    const auto parentOf = [this](ObjectHandle component) noexcept {
        auto parent = With<SceneComponent>(
            component, [](SceneComponent& scene) noexcept { return scene.Parent(); });
        return parent ? parent.Value() : ObjectHandle{};
    };
    const bool reparented = parentOf(previous) != parentOf(root);
    const ActorTransformTracking tracking = record->transformTracking;
    const bool moved = record->movedByServer;
    NoteRerooted(actor);
    MarkActorMoved(actor, false);
    for (const ObjectHandle component : record->components) {
        MarkComponentMoved(component);
    }

    MarkAttachedMoved(previous);
    MarkAttachedMoved(root);
    // 아래는 게임 코드를 부를 수 있다. record를 더 읽지 않는다. 그 코드가 루트를 또 바꾸면 그
    // 호출이 새 루트를 세우고 이 root를 푼다. 그래서 새 것을 먼저 세우고, 앞의 것은 다시 루트가
    // 되지 않았을 때만 푼다.
    (void)With<SceneComponent>(root, [tracking, moved](SceneComponent& scene) noexcept {
        scene.placementTracking_ = tracking;
        scene.SetMovedByServer(scene.rootMovedByServer_, moved);
    });
    if (RootOf(actor) != previous) {
        (void)With<SceneComponent>(previous, [](SceneComponent& scene) noexcept {
            scene.placementTracking_ = ActorTransformTracking::None;
            scene.SetMovedByServer(scene.rootMovedByServer_, false);
        });
    }

    if (reparented) {
        NoticeAnnouncedActor(ActorNoticeKind::AttachmentChanged, actor, ObjectHandle{});
    }
}

void World::MarkAttachedMoved(ObjectHandle component) noexcept {
    // 붙이고 뗄 때마다 온다. 추적하지 않는 World는 아래를 훑지 않는다.
    if (!tracksPlacements_) {
        return;
    }

    // 부착에는 고리가 없어 끝난다. 깊이는 SceneComponent::InvalidateWorld와 같다.
    const ObjectHandle owner = GetOwningActor(component);
    (void)With<SceneComponent>(component, [&](SceneComponent& scene) noexcept {
        for (const ObjectHandle child : scene.Children()) {
            MarkComponentMoved(child);
            if (const ObjectHandle other = GetOwningActor(child); other != owner) {
                MarkActorMoved(other, false);
            }

            MarkAttachedMoved(child);
        }
    });
}

void World::NoteRerooted(ObjectHandle actor) noexcept {
    ActorRecord* record = FindActorRecord(actor);
    // 없어지는 Actor의 루트가 비는 것은 다시 놓을 일이 아니다.
    if (record == nullptr || !record->netReceived || record->netReleased || record->rerooted ||
        record->state == ActorState::PendingDestroy) {
        return;
    }

    record->rerooted = true;
    rerootedActorsLost_ = !rerootedActors_.TryPushBack(actor) || rerootedActorsLost_;
}

void World::ReportLocalMove(ObjectHandle actor, ObjectHandle component) noexcept {
    // 없어지는 중에 옮긴 것은 서버와 어긋날 일이 없다.
    if (auto state = GetActorState(actor);
        !state || state.Value() == ActorState::PendingDestroy || IsPendingDestroy(component)) {
        return;
    }

    auto type = objects_.AcquireType(Access(), component.IsNull() ? actor : component);
    if (!type) {
        return;
    }

    const TypeId id = type.Value().Id();
    for (const TypeId told : reportedLocalMoves_) {
        if (told == id) {
            return;
        }
    }

    // 적을 메모리가 없으면 다음에 다시 알린다.
    (void)reportedLocalMoves_.TryPushBack(id);
    if (!component.IsNull()) {
        Log::Warning(LogWorld,
                     "Component #{Slot} of {Type} on actor #{Actor} was moved locally, but the "
                     "server decides where it is. The next update puts it back. Turn off "
                     "replicateTransform of the component to move it here",
                     component.slot, type.Value().Name(), actor.slot);
        return;
    }

    Log::Warning(LogWorld,
                 "Actor #{Slot} of {Type} was moved locally, but the server decides where it is. "
                 "The next update puts it back. Turn off replicateTransform to move it here",
                 actor.slot, type.Value().Name());
}

} // namespace rocks
