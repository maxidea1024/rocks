#include "NetWorldReplication.h"

#include "NetDeclared.h"
#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldErrors.h"

#include <Core/Assert.h>
#include <Core/Containers/InlineArray.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameState.h>
#include <Gameplay/PlayerController.generated.h>
#include <Gameplay/PlayerController.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetGameStats.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Clock.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::net {

namespace net_world_replication_detail {

template <typename T>
bool IsA(World& world, ObjectHandle actor) noexcept {
    return world.With<T>(actor, [](T&) noexcept {}).IsOk();
}

// 다른 것보다 먼저 보낼 연결이다(Docs/Design/GameNetworking 7.18절). 조종하는 Pawn과 카메라가 보는
// 대상은 연결마다 SyncPlayer와 NetServerViews가 정한다.
NetRequired RequiredOf(World& world, ObjectHandle actor) noexcept {
    return IsA<GameState>(world, actor) ? NetRequired::All
           : IsA<PlayerController>(world, actor) || IsA<PlayerState>(world, actor)
               ? NetRequired::Owner
               : NetRequired::None;
}

} // namespace net_world_replication_detail

NetWorldReplication::NetWorldReplication(World& world, NetStatBlock* stats) noexcept
    : world_(world), stats_(stats), placed_(world),
      replication_(world.Objects(), world.Access(), types_.Schemas(), types_.Table()),
      placementSource_(world, replication_), interestSource_(world, replication_),
      placements_(world, replication_, placementSource_, interestSource_),
      componentStates_(world, replication_, placementSource_),
      owners_(world, replication_, &placements_), dependencies_(world, replication_),
      players_(NetAllocator()), baseParts_(NetAllocator()), components_(NetAllocator()),
      removedParts_(NetAllocator()), refused_(NetAllocator()), groups_(NetAllocator()),
      waiting_(NetAllocator()), queued_(NetAllocator()), toldPrefabs_(NetAllocator()),
      toldCompanions_(NetAllocator()), toldCreated_(NetAllocator()),
      toldOverridden_(NetAllocator()), toldLoose_(NetAllocator()),
      toldEntityFields_(NetAllocator()), toldTypes_(NetAllocator()), toldParts_(NetAllocator()),
      levels_(NetAllocator()), gone_(NetAllocator()), kept_(NetAllocator()),
      fresh_(NetAllocator()) {
}

NetWorldReplication::~NetWorldReplication() noexcept {
    if (listening_) {
        (void)world_.RemoveLevelListener(&OnLevel, this);
        (void)world_.SetEntityLinkFilter(nullptr, this);
        world_.SetKeepsPlacedNetActors(false);
        world_.SetKeepsPrefabOrigins(false);
    }

    if (observing_) {
        (void)world_.RemoveActorObserver(&OnActor, this);
        replication_.Rpcs().End();
        // World는 남는다. 더 읽지 않을 추적과 NetTransform을 놓는다.
        world_.ForEachActor([this](ObjectHandle actor) noexcept { EndObject(actor); });
    }
}

Result<void> NetWorldReplication::TryOpen(const NetServerReplicationDesc& options) noexcept {
    const uint64 startNs = platform::MonotonicNanoseconds();
    if (auto built = types_.TryBuild(world_.Objects().Types()); !built) {
        return built;
    }

    Log::Info(LogNetGame, "The world can replicate {Count} classes (listed in {Ms} ms)",
              types_.Table().Count(),
              static_cast<double>(platform::MonotonicNanoseconds() - startNs) * 1e-6);

    // 소유자와 원인 Actor는 복제하지 않는 것이 흔하다.
    InlineArray<Guid, 2> allowed;
    if (auto actor = world_.Objects().Types().Acquire(ObjectTypeIdOf<Actor>()); actor) {
        for (const FieldSchema& field : actor.Value().Schema().fields) {
            const StringView name = NetFieldName(field);
            if (name == StringView("owner") || name == StringView("instigator")) {
                allowed.PushBack(field.id);
            }
        }
    }

    NetServerReplicationDesc desc = options;
    desc.placed = &placed_;
    desc.allowedMissing = Span<const Guid>(allowed.Data(), allowed.Size());
    if (auto ready = replication_.TryInitialize(desc); !ready) {
        return ready;
    }

    if (auto added = world_.AddActorObserver(&OnActor, this); !added) {
        return added;
    }

    observing_ = true;
    if (auto added = world_.AddLevelListener(&OnLevel, this); !added) {
        return added;
    }

    listening_ = true;
    if (auto set = world_.SetEntityLinkFilter(&OnEntityLink, this); !set) {
        return set;
    }

    skipsUntouched_ = options.skipUntouched;
    world_.SetKeepsPlacedNetActors(true);
    world_.SetKeepsPrefabOrigins(true);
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

void NetWorldReplication::SyncPlayer(uint32 connection, ObjectHandle controller, ObjectHandle pawn,
                                     Span<const ObjectHandle> predicted) noexcept {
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

    NetObjectId objects[NetMaxControlledObjects + 1];
    uint32 count = 0;
    const auto contains = [](const NetObjectId* ids, uint32 size, NetObjectId id) noexcept {
        for (uint32 at = 0; at < size; ++at) {
            if (ids[at] == id) {
                return true;
            }
        }

        return false;
    };
    const auto add = [&](ObjectHandle actor) noexcept {
        // 딸린 것은 두 쪽이 저마다 움직인다. 조종하는 연결이 없다.
        const NetObjectId id = IsCompanion(actor) ? NetObjectId{} : replication_.Find(actor);
        if (!id.IsNull() && count <= NetMaxControlledObjects && !contains(objects, count, id)) {
            objects[count++] = id;
        }
    };
    add(pawn);
    for (const ObjectHandle actor : predicted) {
        add(actor);
    }

    for (uint32 at = 0; at < link.controlledCount; ++at) {
        // 그사이 다른 연결이 조종하기 시작했으면 그대로 둔다.
        const NetObjectId id = link.controlled[at];
        if (!contains(objects, count, id) && replication_.ControllerOf(id) == connection) {
            placements_.SetMovedByController(replication_.Parts(id)[0].object, false);
            (void)replication_.SetController(id, 0);
        }
    }

    for (uint32 at = 0; at < count; ++at) {
        if (!contains(link.controlled, link.controlledCount, objects[at])) {
            // 다른 연결이 조종하던 것이면 그쪽이 서버의 자리로 돌아간다. 다음 스텝이 다시 정한다.
            if (replication_.ControllerOf(objects[at]) != 0) {
                placements_.SetMovedByController(replication_.Parts(objects[at])[0].object, false);
            }

            (void)replication_.SetController(objects[at], connection);
        }
    }

    for (uint32 at = 0; at < count; ++at) {
        link.controlled[at] = objects[at];
    }

    link.controlledCount = count;
}

NetGroupId NetWorldReplication::GroupOf(ObjectHandle actor) const noexcept {
    const NetGroupId* group = groups_.Find(actor);
    return group != nullptr ? *group : NetGroupId{};
}

Result<void> NetWorldReplication::SetActorGroup(ObjectHandle actor, NetGroupId group) noexcept {
    if (!world_.HasActor(actor) || world_.IsPendingDestroy(actor)) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (!group.IsNull() && !replication_.Groups().Contains(group)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const NetGroupId previous = GroupOf(actor);
    if (!group.IsNull()) {
        if (auto kept = groups_.InsertOrAssign(actor, group); !kept) {
            return Result<void>::Failure(kept.Error());
        }
    }

    const NetObjectId object = replication_.Find(actor);
    if (!object.IsNull() && !replication_.IsCompanion(object)) {
        if (auto set = replication_.SetObjectGroup(object, group); !set) {
            if (previous.IsNull()) {
                (void)groups_.Erase(actor);
            } else {
                *groups_.Find(actor) = previous;
            }

            return set;
        }
    }

    if (group.IsNull()) {
        (void)groups_.Erase(actor);
    }

    if (!object.IsNull()) {
        placements_.MarkChanged(actor); // 딸린 것은 다음 패스에 따른다
    }

    return Result<void>::Success();
}

Result<void> NetWorldReplication::RemoveGroup(NetGroupId group) noexcept {
    // 등록하지 않은 것도 등록할 때 이 그룹을 쓴다. 시작하기 전에 없어진 것은 알림이 오지 않으므로
    // 여기서 지운다.
    bool used = false;
    (void)groups_.EraseIf([&](const ObjectHandle& actor, const NetGroupId& known) noexcept {
        const bool lives = world_.HasActor(actor) && !world_.IsPendingDestroy(actor);
        used = used || (lives && known == group);
        return !lives;
    });

    if (used) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    (void)FollowAudiences();
    return replication_.RemoveGroup(group);
}

void NetWorldReplication::Prepare() noexcept {
    AdvanceLevels();
    SendGone();
    if (sweep_) {
        Sweep();
    }

    AdvanceCompanions();
    owners_.Recheck();
    dependencies_.Advance();
}

void NetWorldReplication::Capture(uint32 serverTick, const NetInterestPass& pass,
                                  NetJobRunner* jobs) noexcept {
    const bool areFollowed = FollowAudiences();
    replication_.NotePrepareWork(placements_.Update(jobs, areFollowed));
    interestSource_.Finish();
    componentStates_.Update(followedMarks_ == replication_.AudienceMarks());
    JudgePlaced();
    auto captured = replication_.BeginPass(serverTick, Context(), jobs);
    replication_.JudgePass(pass, jobs); // 담지 못한 것이 있어도 받을 연결은 정한다
    if (stats_ != nullptr) {
        stats_->Set(StatReplCompanions, static_cast<double>(placements_.CompanionCount()));
        const NetInterestCounts& judged = replication_.Interest().Counts();
        stats_->Add(StatInterestCellMoves, judged.cellMoves);
        stats_->Add(StatInterestCandidates, judged.candidates);
        stats_->Add(StatInterestInstant, judged.instant);
        stats_->Add(StatInterestInstantDeferred, judged.instantDeferred);
        stats_->Add(StatInterestFull, judged.full);
        stats_->Add(StatInterestFullForced, judged.fullForced);
        stats_->Set(StatInterestEverywhere, replication_.Interest().EverywhereCount());
    }

    // 이어지는 실패는 처음 한 번만 남긴다.
    if (!captured && !captureFailed_) {
        Log::Error(LogNetGame, "Some replicated objects could not be read this tick: {Error}",
                   ErrorCodeName(captured.Error()));
    }

    captureFailed_ = !captured;
}

void NetWorldReplication::VerifyDirty(uint32 portion) noexcept {
    // 담지 못한 것이 있는 패스에는 견줄 상태가 온전하지 않다.
    if (portion == 0 || captureFailed_) {
        return;
    }

    auto verified = replication_.VerifyDirty(portion, Context());
    // 이어지는 실패는 처음 한 번만 남긴다.
    if (!verified && !verifyFailed_) {
        Log::Warning(LogNetGame, "net.debug.verify_dirty could not read an object: {Error}",
                     ErrorCodeName(verified.Error()));
    }

    verifyFailed_ = !verified;
}

void NetWorldReplication::WhyNotReplicated(ObjectHandle actor,
                                           StringBuilderBase& out) const noexcept {
    const auto type = world_.Objects().AcquireType(world_.Access(), actor);
    const auto enabled = world_.With<Actor>(
        actor, [](Actor& value) noexcept { return value.Replication().enabled; });
    if (!type || !enabled || world_.IsPendingDestroy(actor)) {
        out.Append("it is being destroyed");
    } else if (!types_.Contains(type.Value().Id())) {
        out.Append("its class cannot be replicated or was registered after the world opened");
    } else if (const ErrorCode* error = refused_.Find(actor)) {
        out.AppendFormat("it could not be registered: {}", ErrorCodeName(*error));
    } else if (!enabled.Value()) {
        out.Append("Replicates is off (Actor::SetReplicated)");
        if (const StringView why = WhyNoCompanion(actor); !why.IsEmpty()) {
            out.Append("; ").Append(why);
        }
    } else if (IsInUnknownLevel(actor)) {
        out.Append("its level was loaded before the server opened");
    } else if (const StringView why = WhyPrefabRefused(actor);
               !why.IsEmpty() && !world_.IsActorPlacedInNetLevel(actor)) {
        out.Append(why);
    } else if (!world_.WantsActorReplication(actor)) {
        // 거절한 까닭을 메모리가 없어 적지 못했을 수도 있다.
        out.Append("its replication was stopped, or it was refused earlier (see the log)");
    } else if (!world_.IsActorAnnounced(actor)) {
        out.Append("it has not started yet");
    } else if (const auto level = world_.GetActorLevel(actor);
               world_.IsActorPlacedInNetLevel(actor) && level) {
        const PlacedLevel* entry = FindLevel(level.Value());
        if (entry != nullptr && entry->refused) {
            const bool complete = world_.GetLevelRosterState(level.Value()).IsComplete();
            out.Append(complete ? "its level is not replicated: another copy of it is loaded, or "
                                  "it cannot be registered (see the log)"
                                : "its level is not replicated: not every actor placed in it "
                                  "could be loaded (see the log)");
        } else if (entry != nullptr && entry->toldFull) {
            out.Append("its level waits for free object numbers (net.repl.max_objects)");
        } else {
            out.Append("its level is still being registered (net.levels)");
        }
    } else {
        out.Append("it is registered in the next send pass");
    }
}

void NetWorldReplication::SendMessages(uint32 connection, NetMessageSender& sender) noexcept {
    replication_.Levels().SendMessages(connection, sender, stats_);
    replication_.SendLarge(connection, sender, Context());
}

bool NetWorldReplication::WriteState(uint32 connection, NetPacketWriter& packet) noexcept {
    return replication_.WriteState(connection, packet, Context());
}

bool NetWorldReplication::WriteStateAs(uint32 worker, uint32 connection,
                                       NetPacketWriter& packet) const noexcept {
    return replication_.WriteStateAs(worker, connection, packet, Context());
}

bool NetWorldReplication::WriteControlledAs(uint32 worker, uint32 connection,
                                            NetPacketWriter& packet,
                                            usize reservedBytes) const noexcept {
    return replication_.WriteControlledAs(worker, connection, packet, Context(), reservedBytes);
}

void NetWorldReplication::FinishWrites() noexcept {
    replication_.FinishWrites(stats_);
}

void NetWorldReplication::OnActor(void* context, World&, const ActorNotice& notice) noexcept {
    auto& self = *static_cast<NetWorldReplication*>(context);
    switch (notice.kind) {
    case ActorNoticeKind::Starting:
    case ActorNoticeKind::ReplicationChanged:
        self.SyncActor(notice.actor);
        break;
    case ActorNoticeKind::ReplicationFilterRepeated:
        self.AskFilterAgain(notice.actor);
        break;
    case ActorNoticeKind::Started:
    case ActorNoticeKind::AttachmentChanged:
    case ActorNoticeKind::LabelChanged:
        break;
    case ActorNoticeKind::Placed:
        self.KeepPlaced(notice.actor);
        break;
    case ActorNoticeKind::Ending:
        self.OnEnding(notice.actor);
        break;
    case ActorNoticeKind::Ended:
        self.OnEnded(notice.actor);
        break;
    case ActorNoticeKind::OwnerChanged:
        self.owners_.OnOwnerChanged(notice.actor);
        break;
    case ActorNoticeKind::ComponentAdded:
    case ActorNoticeKind::ComponentReplicationChanged:
        // 등록하지 않은 Actor의 것은 등록할 때 읽는다. 딸린 것의 component는 보내지 않는다.
        if (const NetObjectId object = self.replication_.Find(notice.actor);
            !object.IsNull() && !self.replication_.IsCompanion(object)) {
            (void)self.SyncComponent(notice.actor, object, notice.object);
        }

        break;
    case ActorNoticeKind::SubobjectAdded:
        if (const NetObjectId object = self.replication_.Find(notice.actor);
            !object.IsNull() && !self.replication_.IsCompanion(object)) {
            self.AddPart(notice.actor, object, notice.object);
        }

        break;
    case ActorNoticeKind::ComponentRemoving:
    case ActorNoticeKind::SubobjectRemoved:
        self.RemovePart(notice.object);
        break;
    case ActorNoticeKind::ReplicationStopped:
        if (notice.keepOnClients) {
            self.LeaveOnClients(notice.actor);
        } else if (self.replication_.Find(notice.actor).IsNull()) {
            self.NoteGone(notice.actor, false);
            self.NoteCannotLead(notice.actor);
        } else {
            self.Unregister(notice.actor);
        }

        break;
    }
}

void NetWorldReplication::SyncActor(ObjectHandle actor) noexcept {
    // 시작하지 않은 것은 Starting이 온다.
    if (!world_.IsActorAnnounced(actor)) {
        return;
    }

    const NetObjectId object = replication_.Find(actor);
    if (replication_.IsCompanion(object)) {
        SyncCompanion(actor, object);
        return;
    }

    if (!world_.WantsActorReplication(actor)) {
        // 레벨에 놓인 것은 클라이언트의 레벨에도 있으므로 남긴다.
        if (!object.IsNull() && world_.IsActorPlacedInNetLevel(actor)) {
            LeaveOnClients(actor);
        } else if (!object.IsNull()) {
            Unregister(actor);
        } else {
            NoteCannotLead(actor);
            QueueCompanion(actor);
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
        // 필터의 이름을 적을 메모리가 없으면 소유한 연결에만 가고, 다음 Prepare가 다시 한다.
        // 그룹은 설정이 아니다. ServerReplication으로 바로 정한 것일 수 있다.
        NetObjectAudience audience =
            AudienceOf(actor, settings.Value(), replication_.OwnerOf(object));
        audience.group = replication_.GroupOf(object);
        const auto set = replication_.SetAudience(object, audience);
        sweep_ = sweep_ || (!set && IsTransientError(set.Error()));
        interestSource_.ApplySettings(actor, object, settings.Value(), false);
    }

    placements_.MarkChanged(actor);
    if (!owners_.Tracks(actor, object) && !owners_.TryTrack(actor, object)) {
        sweep_ = true;
    }

    (void)SyncParts(actor, object);
}

void NetWorldReplication::AskFilterAgain(ObjectHandle actor) noexcept {
    const NetObjectId object = replication_.Find(actor);
    // 이끄는 것이 있는 딸린 것은 그것의 필터를 쓴다.
    if (object.IsNull() || (replication_.IsCompanion(object) && !LeaderOf(actor).IsNull())) {
        return;
    }

    if (const auto data = world_.With<Actor>(
            actor, [](Actor& value) noexcept { return value.Replication().filterData; })) {
        (void)replication_.SetObjectFilterData(object,
                                               data.Value()); // 등록한 것이면 실패하지 않는다
    }
}

NetObjectAudience NetWorldReplication::AudienceOf(ObjectHandle actor,
                                                  const ActorReplication& settings,
                                                  uint32 owner) const noexcept {
    NetObjectAudience audience;
    switch (settings.filter) {
    case NetFilterKind::Always:
        audience.filter = NetObjectFilter::Always;
        break;
    case NetFilterKind::Spatial:
        audience.filter = NetObjectFilter::Spatial;
        break;
    case NetFilterKind::OwnerOnly:
        audience.filter = NetObjectFilter::OwnerOnly;
        break;
    case NetFilterKind::Custom:
        audience.filter = NetObjectFilter::Custom;
        break;
    }

    audience.keepWhenOutOfScope = settings.keepWhenOutOfScope;
    audience.owner = owner;
    audience.group = GroupOf(actor);
    audience.custom = {.name = settings.filterName, .data = settings.filterData};
    return audience;
}

bool NetWorldReplication::IsInUnknownLevel(ObjectHandle actor) const noexcept {
    // key가 없는 Level(코드로 만든 것)은 클라이언트에 없으므로 그 안의 것은 실행 중에 생긴 것과
    // 같다.
    const auto level = world_.GetActorLevel(actor);
    return level && world_.IsActorFromLevel(actor) && !world_.IsActorPlacedInNetLevel(actor) &&
           world_.GetLevelNetKey(level.Value()) != Guid{};
}

bool NetWorldReplication::IsUnsupported(ObjectHandle actor) noexcept {
    if (IsInUnknownLevel(actor)) {
        if (!toldPlaced_) {
            toldPlaced_ = true;
            Log::Warning(LogNetGame, "Actors placed in a level that was loaded before the server "
                                     "opened are not replicated");
        }

        // 거절했다고 적지 않는다. 적으면 이 Actor를 없앤 기록이 "클라이언트에 남긴다"로 저장된다
        // (World::TellsClientsOfDestroy).
        return true;
    }

    const StringView why = WhyPrefabRefused(actor);
    if (!why.IsEmpty()) {
        RefusePrefab(actor, why);
    }

    return !why.IsEmpty();
}

void NetWorldReplication::Register(ObjectHandle actor) noexcept {
    (void)refused_.Erase(actor);
    if (world_.IsPendingDestroy(actor)) {
        return;
    }

    if (world_.IsActorPlacedInNetLevel(actor)) {
        RegisterPlaced(actor);
        return;
    }

    if (IsUnsupported(actor)) {
        return;
    }

    auto settings =
        world_.With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); });
    auto origin = OriginOf(actor);
    auto done =
        !settings ? Result<void>::Failure(settings.Error())
        : !origin ? Result<void>::Failure(origin.Error())
        : origin.Value().IsNull()
            ? types_.ReadBaseParts(world_, actor, baseParts_)
            : ReadNetPlacedParts(world_, types_, actor, world_.SavedNetParts(actor), baseParts_);
    if (done && !origin.Value().IsNull() && baseParts_.Size() + 1 > NetMaxObjectParts) {
        (void)refused_.InsertOrAssign(actor, ErrorCode::CapacityExceeded);
        RefusePrefab(actor, "too many of its components replicate");
        return;
    }

    NetObjectId object;
    ObjectHandle transform;
    if (done) {
        auto created = placements_.TryCreate(actor);
        done = created ? Result<void>::Success() : Result<void>::Failure(created.Error());
        transform = created ? created.Value() : ObjectHandle{};
    }

    if (done) {
        baseParts_[0].object = transform;
        NetObjectDesc desc = DescOf(actor, settings.Value());
        desc.origin = origin.Value();
        auto registered = replication_.Register(desc, Context());
        if (registered) {
            object = registered.Value();
            interestSource_.ApplySettings(actor, object, settings.Value(), true);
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
            RefuseActor(actor, done.Error());
        }

        return;
    }

    CheckPrefabActor(actor);
    // 선언된 component가 클래스의 기본 자리에 나타나지 않게, 하나라도 빠지면 처음부터 다시 한다.
    if (!SyncParts(actor, object)) {
        EndObject(actor);
        return;
    }

    if (!owners_.TryTrack(actor, object)) {
        sweep_ = true;
    }

    dependencies_.NoteRegistered(actor);
    NotePrefabReplicated(actor);
}

NetObjectDesc NetWorldReplication::DescOf(ObjectHandle actor,
                                          const ActorReplication& settings) noexcept {
    NetObjectDesc desc;
    desc.root = actor;
    desc.subobjects = baseParts_.View();
    const NetObjectAudience audience = AudienceOf(actor, settings, 0);
    desc.filter = audience.filter;
    desc.keepWhenOutOfScope = audience.keepWhenOutOfScope;
    desc.group = audience.group;
    desc.custom = audience.custom;
    desc.required = net_world_replication_detail::RequiredOf(world_, actor);
    return desc;
}

void NetWorldReplication::RefuseActor(ObjectHandle actor, ErrorCode error) noexcept {
    (void)world_.MarkActorReplicationRefused(actor);
    NoteCannotLead(actor);
    (void)refused_.InsertOrAssign(actor, error); // 없으면 까닭만 모른다
    auto type = world_.Objects().AcquireType(world_.Access(), actor);
    Log::Error(LogNetGame, "Actor #{Slot} of {Type} cannot be replicated: {Error}", actor.slot,
               type ? NetTypeName(type.Value()) : StringView("an unknown type"),
               ErrorCodeName(error));
}

void NetWorldReplication::EndObject(ObjectHandle actor, bool withLevel) noexcept {
    const NetObjectId object = replication_.Find(actor);
    if (object.IsNull()) {
        return;
    }

    const ObjectHandle transform = placements_.TransformOf(object);
    NetComponentStates states;
    componentStates_.Collect(object, states);
    if (withLevel) {
        replication_.UnregisterWithLevel(object);
    } else {
        replication_.Unregister(object);
    }

    componentStates_.Drop(actor, states);
    placements_.Drop(actor, transform);
}

void NetWorldReplication::StopObject(ObjectHandle actor) noexcept {
    const NetObjectId object = replication_.Find(actor);
    if (!object.IsNull()) {
        const ObjectHandle transform = placements_.TransformOf(object);
        NetComponentStates states;
        componentStates_.Collect(object, states);
        placements_.WriteLast(actor);
        componentStates_.WriteLast(actor, object, states);
        replication_.StopReplication(object, Context());
        componentStates_.Drop(actor, states);
        placements_.Drop(actor, transform);
    }

    owners_.Untrack(actor);
}

void NetWorldReplication::LeaveOnClients(ObjectHandle actor) noexcept {
    if (replication_.Find(actor).IsNull()) {
        owners_.Untrack(actor);
        NoteCannotLead(actor);
        return;
    }

    ROCKS_ASSERT(stopping_.IsNull()); // 끝내는 동안 게임 코드를 부르지 않는다
    stopping_ = actor;
    // 같은 프레임에 붙은 것은 아직 앞의 묶음과 필터다. 맞추지 않으면 붙은 값으로 나가지 않는다.
    (void)FollowAudiences();
    if (placements_.CompanionCount() != 0 || !waiting_.IsEmpty()) {
        StopCompanionsOf(actor);
    }

    stopping_ = {};

    StopObject(actor);
}

void NetWorldReplication::Unregister(ObjectHandle actor) noexcept {
    EndObject(actor);
    owners_.Untrack(actor);
}

void NetWorldReplication::OnEnding(ObjectHandle actor) noexcept {
    if (world_.IsActorPlacedInNetLevel(actor) && world_.IsActorBeingRegenerated(actor)) {
        // 새 Actor가 같은 자리를 이어받아 추가 block으로 다시 잇는다. 클라이언트의 것은 남아야
        // 한다. 새 Actor를 만들지 못하면 그때 없앤다.
        NoteGone(actor, true);
        StopObject(actor);
    } else if (replication_.Find(actor).IsNull()) {
        NoteGone(actor, false);
        if (IsInLeavingLevel(actor)) {
            // 없어진 뒤에는 까닭을 알 수 없다.
            replication_.Rpcs().DropHeld(actor, NetRpcDrop::WithLevel);
        }
    }
}

void NetWorldReplication::OnEnded(ObjectHandle actor) noexcept {
    EndObject(actor); // 등록하지 않았거나 앞에서 끝냈으면 하는 일이 없다
    (void)refused_.Erase(actor);
    (void)groups_.Erase(actor);
    dependencies_.NoteEnded(actor);
    owners_.OnEnding(actor);
}

bool NetWorldReplication::SyncParts(ObjectHandle actor, NetObjectId object) noexcept {
    components_.Clear();
    auto copied = world_.With<Actor>(
        actor, [this](Actor& value) noexcept { return components_.TryAppend(value.Components()); });
    if (!copied) {
        const bool again = IsTransientError(copied.Error());
        sweep_ = sweep_ || again;
        return !again;
    }

    bool complete = true;
    for (const ObjectHandle component : components_) {
        if (!SyncComponent(actor, object, component)) {
            complete = complete &&
                       FindDeclared(world_, actor, component) == NetComponentState::NotDeclared;
        }
    }

    for (const ObjectHandle part : world_.ReplicatedSubobjects(actor)) {
        AddPart(actor, object, part);
    }

    return complete;
}

bool NetWorldReplication::SyncComponent(ObjectHandle actor, NetObjectId object,
                                        ObjectHandle component) noexcept {
    // 끝내지 않은 것은 끝난 뒤에 ComponentAdded가 온다.
    auto state = world_.GetComponentState(component);
    if (!state || (state.Value() != ComponentState::Initialized &&
                   state.Value() != ComponentState::Playing)) {
        return true;
    }

    auto type = world_.Objects().AcquireType(world_.Access(), component);
    auto flagged = world_.With<Component>(
        component, [](Component& value) noexcept { return value.IsReplicated(); });
    if (!type || !flagged) {
        // 알림은 Registry가 객체를 정리하는 동안에는 오지 않으므로 Busy가 아니다.
        ROCKS_ASSERT(IsGoneError(type ? flagged.Error() : type.Error()));
        return true;
    }

    const bool listed = types_.Contains(type.Value().Id());
    const bool plain = !world_.IsReplicatedClass(component);
    if (!listed && !plain) {
        ReportUnlisted(type.Value());
    }

    const bool known = replication_.Find(component) == object;
    if (!flagged.Value() && !listed) {
        // 대부분은 복제하지 않는 component다.
        if (known || componentStates_.Has(component)) {
            RemovePart(component);
        }

        return true;
    }

    // 선언된 것은 클래스가 이쪽과 저쪽에 하나씩 만든다. 부분이 아니어도 자리로 가리킨다.
    const uint32 declared = FindDeclared(world_, actor, component);
    const bool isDeclared = declared != NetComponentState::NotDeclared;
    const bool asPart = listed || (plain && !isDeclared);
    if (!asPart && !isDeclared) {
        return true; // 위에서 알렸다
    }

    bool added = false;
    if (asPart && !known) {
        auto done = replication_.AddSubobject(object, component, Context(),
                                              listed ? TypeId{} : ObjectTypeIdOf<Component>());
        if (!done) {
            return !NoteRefusal(actor, component, done.Error());
        }

        added = true;
    }

    const bool scene =
        static_cast<bool>(world_.With<SceneComponent>(component, [](SceneComponent&) noexcept {}));
    if ((scene || !asPart) && !componentStates_.Has(component)) {
        auto done =
            componentStates_.TryAdd(actor, object, component,
                                    asPart ? NetComponentState::NotDeclared : declared, Context());
        if (!done) {
            if (added) {
                (void)replication_.RemoveSubobject(component);
            }

            return !NoteRefusal(actor, component, done.Error());
        }
    }

    componentStates_.MarkChanged(component);
    if (added) {
        world_.MarkAttachedMoved(component); // 이제 가리킬 수 있다
    }

    return true;
}

void NetWorldReplication::AddPart(ObjectHandle actor, NetObjectId object,
                                  ObjectHandle part) noexcept {
    if (replication_.Find(part) == object) {
        return;
    }

    auto type = world_.Objects().AcquireType(world_.Access(), part);
    if (!type) {
        ROCKS_ASSERT(IsGoneError(type.Error()));
        return;
    }

    if (!types_.Contains(type.Value().Id())) {
        ReportUnlisted(type.Value());
        return;
    }

    if (auto added = replication_.AddSubobject(object, part, Context()); !added) {
        (void)NoteRefusal(actor, part, added.Error());
    }
}

ObjectHandle NetWorldReplication::ActorOf(ObjectHandle object) const noexcept {
    // 함께 복제할 객체는 component나 다른 객체의 안에 있을 수 있다.
    while (!object.IsNull() && !world_.HasActor(object)) {
        const auto outer = world_.Objects().GetOuter(world_.Access(), object);
        object = outer ? outer.Value() : ObjectHandle{};
    }

    return object;
}

bool NetWorldReplication::IsInLeavingLevel(ObjectHandle object) const noexcept {
    const ObjectHandle actor = ActorOf(object);
    const auto level = world_.GetActorLevel(actor);
    const auto leaving =
        level ? world_.IsLevelPendingDestroy(level.Value()) : Result<bool>::Failure(level.Error());
    return leaving && leaving.Value();
}

ObjectHandle NetWorldReplication::PendingRootOf(ObjectHandle object) noexcept {
    if (world_.HasActor(object)) {
        return MayRegister(object) ? object : ObjectHandle{};
    }

    const ObjectHandle actor = ActorOf(object);
    bool may = false;
    if (world_.GetComponentState(object)) {
        may = MayAddComponent(actor, object);
    } else if (const auto type = world_.Objects().AcquireType(world_.Access(), object);
               type && types_.Contains(type.Value().Id()) && !toldParts_.Contains(object)) {
        for (const ObjectHandle listed : world_.ReplicatedSubobjects(actor)) {
            may = may || listed == object;
        }
    }

    if (!may) {
        return ObjectHandle{};
    }

    const NetObjectId known = replication_.Find(actor);
    return known.IsNull() ? (MayRegister(actor) ? actor : ObjectHandle{})
           : replication_.IsCompanion(known) || world_.IsPendingDestroy(actor) ? ObjectHandle{}
                                                                               : actor;
}

bool NetWorldReplication::MayRegister(ObjectHandle actor) noexcept {
    if (!world_.HasActor(actor) || world_.IsPendingDestroy(actor) || world_.DidActorFail(actor) ||
        refused_.Find(actor) != nullptr || IsInLeavingLevel(actor)) {
        return false;
    }

    // 시작하기 전에는 OnAwake나 OnStart가 복제를 켤 수 있다.
    return !world_.IsActorAnnounced(actor) || CanReplicate(actor);
}

bool NetWorldReplication::MayAddComponent(ObjectHandle actor, ObjectHandle component) noexcept {
    const auto state = world_.GetComponentState(component);
    if (!state || state.Value() == ComponentState::PendingDestroy ||
        world_.DidComponentFail(component)) {
        return false;
    }

    if (state.Value() == ComponentState::Constructed) {
        return true; // 끝내면 ComponentAdded가 온다
    }

    const auto type = world_.Objects().AcquireType(world_.Access(), component);
    if (!type || toldParts_.Contains(component)) {
        return false;
    }

    if (types_.Contains(type.Value().Id())) {
        return true;
    }

    // SyncComponent가 더하는 것과 같다. 자기 복제 필드가 없어도 복제를 켜면 부분이다.
    const auto flagged = world_.With<Component>(
        component, [](Component& value) noexcept { return value.IsReplicated(); });
    return flagged && flagged.Value() && !world_.IsReplicatedClass(component) &&
           FindDeclared(world_, actor, component) == NetComponentState::NotDeclared;
}

void NetWorldReplication::ReportUnlisted(const TypeLease& type) noexcept {
    if (RememberFirst(toldTypes_, type.Id())) {
        Log::Error(LogNetGame,
                   "{Type} is not replicated: it cannot be replicated or was registered "
                   "after the world opened",
                   NetTypeName(type));
    }
}

bool NetWorldReplication::NoteRefusal(ObjectHandle actor, ObjectHandle part,
                                      ErrorCode error) noexcept {
    if (IsTransientError(error)) {
        sweep_ = true;
        return true;
    }

    if (!IsGoneError(error) && IsFirstRefusal(part)) {
        auto type = world_.Objects().AcquireType(world_.Access(), part);
        Log::Error(LogNetGame, "{Type} of actor #{Slot} cannot be replicated: {Error}",
                   type ? NetTypeName(type.Value()) : StringView("an unknown type"), actor.slot,
                   ErrorCodeName(error));
    }

    return false;
}

void NetWorldReplication::RemovePart(ObjectHandle part) noexcept {
    componentStates_.Remove(part);
    // 등록하지 않은 것이면 하는 일이 없다.
    if (replication_.RemoveSubobject(part)) {
        world_.MarkAttachedMoved(part);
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
    const bool restarts = restartPlacements_;
    restartPlacements_ = false;
    world_.ForEachActor([this, restarts](ObjectHandle actor) noexcept {
        SyncActor(actor);
        if (restarts) {
            RestartPlacement(actor);
        }
    });
}

void NetWorldReplication::RecheckAfterLoss() noexcept {
    if (replication_.LostRegistrations() == lostSeen_) {
        return;
    }

    lostSeen_ = replication_.LostRegistrations();
    world_.ForEachActor([this](ObjectHandle actor) noexcept {
        if (!replication_.Find(actor).IsNull()) {
            placements_.MarkChanged(actor);
        }
    });
}

void NetWorldReplication::RestartPlacement(ObjectHandle actor) noexcept {
    const Span<const NetObjectPart> parts = replication_.Parts(replication_.Find(actor));
    if (parts.Size() < 2 || IsCompanion(actor)) {
        return; // 등록하지 않았거나, 언제나 처음에만 보낸다
    }

    // 1번 부분은 언제나 NetTransform이다. 이미 시작한 것이면 바뀌는 것이 없다.
    if (!placements_.TryStart(actor, parts[1].object)) {
        restartPlacements_ = true;
        sweep_ = true;
    }
}

} // namespace rocks::net
