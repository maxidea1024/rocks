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
        if (MovedActor* move = FindMove(*record); move != nullptr) {
            move->actor = {}; // 꺼낼 때 버린다
        }

        record->isMoveKept = false;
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
        if (MovedComponent* move = FindMove(*record); move != nullptr) {
            move->component = {};
        }

        record->isMoveKept = false;
    }

    (void)With<Component>(
        component, [tracking](Component& value) noexcept { value.transformTracking_ = tracking; });
    return Result<void>::Success();
}

// 목록의 항목은 handle을 갖는다. 장부의 자리가 앞에 꺼낸 목록의 것이면 거기에는 다른 것이 있다.
MovedActor* World::FindMove(const ActorRecord& record) noexcept {
    const usize at = record.movedAt;
    return at < movedActors_.Size() && movedActors_[at].actor == record.handle ? &movedActors_[at]
                                                                               : nullptr;
}

MovedComponent* World::FindMove(const ComponentRecord& record) noexcept {
    const usize at = record.movedAt;
    return at < movedComponents_.Size() && movedComponents_[at].component == record.component
               ? &movedComponents_[at]
               : nullptr;
}

void World::MarkComponentMoved(ObjectHandle component, bool teleported) noexcept {
    MarkComponentMoved(
        MovedComponent{.component = component, .teleported = teleported, .isRelinked = true});
}

void World::MarkComponentMoved(const MovedComponent& moved) noexcept {
    ComponentRecord* record = FindComponentRecord(moved.component);
    if (record == nullptr || record->transformTracking == ComponentTransformTracking::None) {
        return;
    }

    ++moveMarks_;
    if (record->isMoveKept) {
        record->keptTeleported = record->keptTeleported || moved.teleported;
        record->keptRelinked = record->keptRelinked || moved.isRelinked;
        return;
    }

    if (MovedComponent* move = FindMove(*record); move != nullptr) {
        move->teleported = move->teleported || moved.teleported;
        move->isRelinked = move->isRelinked || moved.isRelinked;
        return;
    }

    if (movedComponents_.TryPushBack(MovedComponent{.component = record->component,
                                                    .actor = record->actor,
                                                    .teleported = moved.teleported,
                                                    .isRelinked = moved.isRelinked})) {
        record->movedAt = static_cast<uint32>(movedComponents_.Size() - 1);
        return;
    }

    record->isMoveKept = true;
    record->keptTeleported = moved.teleported;
    record->keptRelinked = moved.isRelinked;
    movedComponentsLost_ = true;
}

Result<void> World::TakeMovedComponents(Array<MovedComponent>& out) noexcept {
    out.Clear();
    usize count = movedComponents_.Size();
    if (movedComponentsLost_) {
        componentRecords_.ForEach([&count](const uint32&, ComponentRecord& record) noexcept {
            count += record.isMoveKept ? 1 : 0;
        });
    }

    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    // 자리는 위에서 잡았다. 장부를 다시 찾지 않는다. 움직인 것이 많으면 그것이 비용의 대부분이다.
    for (const MovedComponent& move : movedComponents_) {
        if (!move.component.IsNull()) {
            (void)out.TryPushBack(move);
        }
    }

    if (movedComponentsLost_) {
        componentRecords_.ForEach([&out](const uint32&, ComponentRecord& record) noexcept {
            if (record.isMoveKept) {
                (void)out.TryPushBack(MovedComponent{.component = record.component,
                                                     .actor = record.actor,
                                                     .teleported = record.keptTeleported,
                                                     .isRelinked = record.keptRelinked});
                record.isMoveKept = false;
            }
        });
    }

    movedComponents_.Clear();
    movedComponentsLost_ = false;
    return Result<void>::Success();
}

bool World::TakeComponentTeleport(ObjectHandle component) noexcept {
    ComponentRecord* record = FindComponentRecord(component);
    if (record == nullptr) {
        return false;
    }

    MovedComponent* const move = FindMove(*record);
    const bool isKept = record->isMoveKept;
    if (!isKept && move == nullptr) {
        return false;
    }

    bool& teleported = isKept ? record->keptTeleported : move->teleported;
    const bool taken = teleported;
    teleported = false;
    return taken;
}

void World::MarkActorMoved(ObjectHandle actor, bool teleported) noexcept {
    MarkActorMoved(MovedActor{.actor = actor,
                              .teleported = teleported,
                              .ownMoved = true,
                              .ownTeleported = teleported,
                              .isRelinked = true});
}

void World::MarkActorMoved(const MovedActor& moved) noexcept {
    ActorRecord* record = FindActorRecord(moved.actor);
    if (record == nullptr || record->transformTracking == ActorTransformTracking::None) {
        return;
    }

    ++moveMarks_;
    if (MovedActor* move = record->isMoveKept ? &record->keptMove : FindMove(*record);
        move != nullptr) {
        move->teleported = move->teleported || moved.teleported;
        move->ownMoved = move->ownMoved || moved.ownMoved;
        move->ownTeleported = move->ownTeleported || moved.ownTeleported;
        move->isRelinked = move->isRelinked || moved.isRelinked;
        return;
    }

    if (movedActors_.TryPushBack(moved)) {
        record->movedAt = static_cast<uint32>(movedActors_.Size() - 1);
        return;
    }

    record->isMoveKept = true;
    record->keptMove = moved;
    movedActorsLost_ = true;
}

Result<void> World::TakeMovedActors(Array<MovedActor>& out) noexcept {
    out.Clear();
    usize count = movedActors_.Size();
    if (movedActorsLost_) {
        for (const ActorRecord& record : actors_) {
            count += record.isMoveKept ? 1 : 0;
        }
    }

    if (auto reserved = out.TryReserve(count); !reserved) {
        return reserved;
    }

    // 자리는 위에서 잡았다. 장부를 다시 찾지 않는다. 움직인 것이 많으면 그것이 비용의 대부분이다.
    for (const MovedActor& move : movedActors_) {
        if (!move.actor.IsNull()) {
            (void)out.TryPushBack(move);
        }
    }

    if (movedActorsLost_) {
        for (ActorRecord& record : actors_) {
            if (record.isMoveKept) {
                (void)out.TryPushBack(record.keptMove);
                record.isMoveKept = false;
            }
        }
    }

    movedActors_.Clear();
    movedActorsLost_ = false;
    return Result<void>::Success();
}

MovedActor World::TakeActorTeleport(ObjectHandle actor) noexcept {
    MovedActor taken{.actor = actor};
    ActorRecord* record = FindActorRecord(actor);
    if (record == nullptr) {
        return taken;
    }

    if (MovedActor* move = record->isMoveKept ? &record->keptMove : FindMove(*record);
        move != nullptr) {
        taken.teleported = move->teleported;
        taken.ownTeleported = move->ownTeleported;
        move->teleported = false;
        move->ownTeleported = false;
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
            // 루트가 자기 component에 붙은 Actor도 있다.
            if (const ObjectHandle other = GetOwningActor(child);
                other != owner || RootOf(other) == child) {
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
