#include "NetWorldReplication.h"

#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldErrors.h"

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/World.h>

namespace rocks::net {
NetWorldReplication::NetWorldReplication(World& world, NetStatBlock* stats) noexcept
    : world_(world), stats_(stats),
      replication_(world.Objects(), world.Access(), types_.Schemas(), types_.Table()),
      placements_(world, replication_), owners_(world, replication_, &placements_),
      players_(NetAllocator()), baseParts_(NetAllocator()), components_(NetAllocator()),
      toldPrefabs_(NetAllocator()), toldTypes_(NetAllocator()), toldParts_(NetAllocator()) {
}

NetWorldReplication::~NetWorldReplication() noexcept {
    if (observing_) {
        (void)world_.RemoveActorObserver(&OnActor, this);
        // World는 남는다. 더 읽지 않을 추적과 NetTransform을 놓는다.
        world_.ForEachActor([this](ObjectHandle actor) noexcept { EndObject(actor); });
    }
}

Result<void> NetWorldReplication::TryOpen(const NetServerReplicationDesc& desc) noexcept {
    const uint64 startNs = platform::MonotonicNanoseconds();
    if (auto built = types_.TryBuild(world_.Objects().Types()); !built) {
        return built;
    }

    Log::Info(LogNetGame, "The world can replicate {Count} classes (listed in {Ms} ms)",
              types_.Table().Count(),
              static_cast<double>(platform::MonotonicNanoseconds() - startNs) * 1e-6);

    if (auto ready = replication_.TryInitialize(desc); !ready) {
        return ready;
    }

    if (auto added = world_.AddActorObserver(&OnActor, this); !added) {
        return added;
    }

    observing_ = true;
    return Result<void>::Success();
}

NetValueContext NetWorldReplication::Context() const noexcept {
    NetValueContext context;
    context.stats = stats_;
    return context;
}

Result<uint32> NetWorldReplication::AddConnection(uint64 firstPacket) noexcept {
    auto connection = replication_.AddConnection(firstPacket);
    if (!connection) {
        return connection;
    }

    const usize wanted = connection.Value();
    if (players_.Size() < wanted) {
        if (auto grown = players_.TryResize(wanted); !grown) {
            replication_.RemoveConnection(connection.Value());
            return Result<uint32>::Failure(grown.Error());
        }
    }

    // 앞 연결이 쓰던 자리는 RemoveConnection이 비웠다.
    return connection;
}

void NetWorldReplication::RemoveConnection(uint32 connection) noexcept {
    SyncPlayer(connection, ObjectHandle{}, ObjectHandle{});
    replication_.RemoveConnection(connection);
}

void NetWorldReplication::SyncPlayer(uint32 connection, ObjectHandle controller,
                                     ObjectHandle pawn) noexcept {
    PlayerLink& link = players_[connection - 1];
    if (!world_.HasActor(controller)) {
        controller = ObjectHandle{};
    }

    if (link.controller != controller) {
        owners_.ClearConnection(link.controller, connection);
        link.controller = ObjectHandle{};
        if (!controller.IsNull() && owners_.TrySetConnection(controller, connection)) {
            link.controller = controller;
        }
    }

    const NetObjectId object = replication_.Find(pawn);
    if (link.pawn != object) {
        // 그사이 다른 연결이 조종하기 시작했으면 그대로 둔다.
        if (replication_.ControllerOf(link.pawn) == connection) {
            (void)replication_.SetController(link.pawn, 0);
        }

        link.pawn = object;
        if (!object.IsNull()) {
            (void)replication_.SetController(object, connection);
        }
    }
}

Result<void> NetWorldReplication::SetObjectGroup(ObjectHandle actor, NetGroupId group) noexcept {
    const NetObjectId object = replication_.Find(actor);
    if (object.IsNull()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    auto set = replication_.SetObjectGroup(object, group);
    if (set) {
        placements_.MarkChanged(actor);
    }

    return set;
}

void NetWorldReplication::Prepare() noexcept {
    if (sweep_) {
        Sweep();
    }

    owners_.Recheck();
}

void NetWorldReplication::Capture(uint32 serverTick) noexcept {
    placements_.Update();
    auto captured = replication_.BeginPass(serverTick, Context());
    // 이어지는 실패는 처음 한 번만 남긴다.
    if (!captured && !captureFailed_) {
        Log::Error(LogNetGame, "Some replicated objects could not be read this tick: {Error}",
                   ErrorCodeName(captured.Error()));
    }

    captureFailed_ = !captured;
}

void NetWorldReplication::SendLargeRecords(uint32 connection, NetMessageSender& sender) noexcept {
    (void)replication_.SendLargeRecords(connection, sender, Context());
}

bool NetWorldReplication::WriteState(uint32 connection, NetPacketWriter& packet) noexcept {
    return replication_.WriteState(connection, packet, Context());
}

void NetWorldReplication::OnActor(void* context, World&, const ActorNotice& notice) noexcept {
    auto& self = *static_cast<NetWorldReplication*>(context);
    switch (notice.kind) {
    case ActorNoticeKind::Starting:
    case ActorNoticeKind::ReplicationChanged:
        self.SyncActor(notice.actor);
        break;
    case ActorNoticeKind::Started:
    case ActorNoticeKind::ComponentReplicationChanged: // NW6d5d3에서 부분과 상태 객체를 맞춘다
        break;
    case ActorNoticeKind::Ending:
        self.OnEnding(notice.actor);
        break;
    case ActorNoticeKind::OwnerChanged:
        self.owners_.OnOwnerChanged(notice.actor);
        break;
    case ActorNoticeKind::ComponentAdded:
    case ActorNoticeKind::SubobjectAdded:
        // 등록하지 않은 Actor의 것은 등록할 때 읽는다.
        if (const NetObjectId object = self.replication_.Find(notice.actor); !object.IsNull()) {
            self.AddPart(notice.actor, object, notice.object);
        }

        break;
    case ActorNoticeKind::ComponentRemoving:
    case ActorNoticeKind::SubobjectRemoved:
        self.RemovePart(notice.object);
        break;
    case ActorNoticeKind::ReplicationStopped:
        if (notice.keepOnClients) {
            self.StopObject(notice.actor);
        } else {
            self.Unregister(notice.actor);
        }

        break;
    }
}

void NetWorldReplication::SyncActor(ObjectHandle actor) noexcept {
    // 시작하지 않은 것은 Starting이 온다.
    if (!world_.IsActorStartAnnounced(actor)) {
        return;
    }

    const NetObjectId object = replication_.Find(actor);
    if (!world_.WantsActorReplication(actor)) {
        if (!object.IsNull()) {
            Unregister(actor);
        }

        return;
    }

    if (object.IsNull()) {
        Register(actor);
        return;
    }

    auto settings =
        world_.With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); });
    if (settings) {
        (void)replication_.SetFilter(object, FilterOf(settings.Value()),
                                     settings.Value().keepWhenOutOfScope);
    }

    placements_.MarkChanged(actor);
    if (!owners_.Tracks(actor, object) && !owners_.TryTrack(actor, object)) {
        sweep_ = true;
    }

    SyncParts(actor, object);
}

NetObjectFilter NetWorldReplication::FilterOf(const ActorReplication& settings) noexcept {
    if (settings.filter == NetFilterKind::Custom && !toldCustom_) {
        toldCustom_ = true;
        Log::Warning(LogNetGame, "Custom replication filters are not available yet; the actors "
                                 "that use one go to every connection");
    }

    return settings.filter == NetFilterKind::OwnerOnly ? NetObjectFilter::OwnerOnly
                                                       : NetObjectFilter::Always;
}

bool NetWorldReplication::IsUnsupported(ObjectHandle actor) noexcept {
    // 둘 다 클라이언트가 같은 것을 찾을 길이 있어야 한다(NW6e).
    if (world_.IsActorFromLevel(actor)) {
        if (!toldPlaced_) {
            toldPlaced_ = true;
            Log::Warning(LogNetGame, "Actors placed in a level are not replicated yet");
        }

        return true;
    }

    const uint32 entry = world_.GetActorLedgerEntry(actor);
    if (entry != 0 && RememberFirst(toldPrefabs_, entry)) {
        Log::Warning(LogNetGame, "Actors spawned from prefab #{Prefab} are not replicated yet",
                     entry);
    }

    return entry != 0;
}

void NetWorldReplication::Register(ObjectHandle actor) noexcept {
    if (world_.IsPendingDestroy(actor) || IsUnsupported(actor)) {
        return;
    }

    auto settings =
        world_.With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); });
    auto done = settings ? types_.ReadBaseParts(world_, actor, baseParts_)
                         : Result<void>::Failure(settings.Error());
    NetObjectId object;
    ObjectHandle transform;
    if (done) {
        auto created = placements_.TryCreate(actor);
        done = created ? Result<void>::Success() : Result<void>::Failure(created.Error());
        transform = created ? created.Value() : ObjectHandle{};
    }

    if (done) {
        baseParts_[0].object = transform;
        NetObjectDesc desc;
        desc.root = actor;
        desc.subobjects = baseParts_.View();
        desc.filter = FilterOf(settings.Value());
        desc.keepWhenOutOfScope = settings.Value().keepWhenOutOfScope;
        auto registered = replication_.Register(desc, Context());
        if (registered) {
            object = registered.Value();
        } else {
            done = Result<void>::Failure(registered.Error());
        }

        if (done) {
            done = placements_.TryStart(actor, transform);
        }

        if (!done) {
            replication_.Unregister(object); // 등록하지 못했으면 null이다
            placements_.Drop(actor, transform);
        }
    }

    if (!done) {
        if (IsTransientError(done.Error())) {
            sweep_ = true;
        } else if (!IsGoneError(done.Error())) {
            (void)world_.MarkActorReplicationRefused(actor);
            auto type = world_.Objects().AcquireType(world_.Access(), actor);
            Log::Error(LogNetGame, "Actor #{Slot} of {Type} cannot be replicated: {Error}",
                       actor.slot, type ? type.Value().Name() : StringView("an unknown type"),
                       ErrorCodeName(done.Error()));
        }

        return;
    }

    if (!owners_.TryTrack(actor, object)) {
        sweep_ = true;
    }

    SyncParts(actor, object);
}

void NetWorldReplication::EndObject(ObjectHandle actor) noexcept {
    const NetObjectId object = replication_.Find(actor);
    if (object.IsNull()) {
        return;
    }

    const ObjectHandle transform = placements_.TransformOf(object);
    replication_.Unregister(object);
    placements_.Drop(actor, transform);
}

void NetWorldReplication::StopObject(ObjectHandle actor) noexcept {
    const NetObjectId object = replication_.Find(actor);
    if (!object.IsNull()) {
        const ObjectHandle transform = placements_.TransformOf(object);
        placements_.WriteLast(actor);
        replication_.StopReplication(object, Context());
        placements_.Drop(actor, transform);
    }

    owners_.Untrack(actor);
}

void NetWorldReplication::Unregister(ObjectHandle actor) noexcept {
    EndObject(actor);
    owners_.Untrack(actor);
}

void NetWorldReplication::OnEnding(ObjectHandle actor) noexcept {
    EndObject(actor);
    owners_.OnEnding(actor);
}

void NetWorldReplication::SyncParts(ObjectHandle actor, NetObjectId object) noexcept {
    components_.Clear();
    auto copied = world_.With<Actor>(
        actor, [this](Actor& value) noexcept { return components_.TryAppend(value.Components()); });
    if (!copied) {
        sweep_ = sweep_ || copied.Error() == ErrorCode::OutOfMemory;
        return;
    }

    for (const ObjectHandle component : components_) {
        // 끝내지 않은 것은 끝난 뒤에 ComponentAdded가 온다.
        auto state = world_.GetComponentState(component);
        if (state && (state.Value() == ComponentState::Initialized ||
                      state.Value() == ComponentState::Playing)) {
            AddPart(actor, object, component);
        }
    }

    for (const ObjectHandle part : world_.ReplicatedSubobjects(actor)) {
        AddPart(actor, object, part);
    }
}

void NetWorldReplication::AddPart(ObjectHandle actor, NetObjectId object,
                                  ObjectHandle part) noexcept {
    if (replication_.Find(part) == object) {
        return;
    }

    auto type = world_.Objects().AcquireType(world_.Access(), part);
    if (!type) {
        // 알림은 Registry가 객체를 정리하는 동안에는 오지 않으므로 Busy가 아니다.
        ROCKS_ASSERT(IsGoneError(type.Error()));
        return;
    }

    if (!types_.Contains(type.Value().Id())) {
        // component는 대부분 복제하지 않는다. 복제 필드가 있는데 표에 없는 것만 알린다.
        const bool expected =
            world_.GetOwningActor(part) != actor || world_.IsReplicatedClass(part);
        if (expected && RememberFirst(toldTypes_, type.Value().Id())) {
            Log::Error(LogNetGame,
                       "{Type} is not replicated: it cannot be replicated or was registered "
                       "after the world opened",
                       type.Value().Name());
        }

        return;
    }

    auto added = replication_.AddSubobject(object, part, Context());
    if (added) {
        placements_.MarkAttachedTo(part); // 이제 가리킬 수 있다
        return;
    }

    if (IsGoneError(added.Error())) {
        return;
    }

    if (IsTransientError(added.Error())) {
        sweep_ = true;
    } else if (IsFirstRefusal(part)) {
        Log::Error(LogNetGame, "{Type} of actor #{Slot} cannot be replicated: {Error}",
                   type.Value().Name(), actor.slot, ErrorCodeName(added.Error()));
    }
}

void NetWorldReplication::RemovePart(ObjectHandle part) noexcept {
    // 등록하지 않은 것이면 하는 일이 없다.
    if (replication_.RemoveSubobject(part)) {
        placements_.MarkAttachedTo(part);
    }

    // 다시 더하면 다시 알린다.
    if (const usize told = toldParts_.Find(part); told != Array<ObjectHandle>::NotFound) {
        (void)toldParts_.TryRemoveAtSwap(told);
    }
}

bool NetWorldReplication::IsFirstRefusal(ObjectHandle part) noexcept {
    // 없어진 것이 쌓이지 않게, 자리를 늘리기 전에 치운다.
    const bool full = toldParts_.Size() == toldParts_.Capacity();
    for (usize index = full ? toldParts_.Size() : 0; index-- > 0;) {
        if (!world_.Objects().GetOuter(world_.Access(), toldParts_[index])) {
            (void)toldParts_.TryRemoveAtSwap(index);
        }
    }

    return RememberFirst(toldParts_, part);
}

void NetWorldReplication::Sweep() noexcept {
    // 도는 동안 또 실패하면 다시 선다.
    sweep_ = false;
    world_.ForEachActor([this](ObjectHandle actor) noexcept { SyncActor(actor); });
}

} // namespace rocks::net
