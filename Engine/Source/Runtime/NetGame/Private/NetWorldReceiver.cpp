#include "NetWorldReceiver.h"

#include "NetDeclared.h"
#include "NetGameLog.h"
#include "NetTold.h"
#include "NetWorldErrors.h"

#include <Core/Move.h>
#include <Core/Optional.h>
#include <Gameplay/Controller.generated.h>
#include <Gameplay/GameState.generated.h>
#include <Gameplay/GameplayWorldSubsystem.h>
#include <Gameplay/PlayerController.generated.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetTransform.generated.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/World.h>

namespace rocks::net {
namespace {

NetValueContext ContextOf(NetStatBlock* stats) noexcept {
    NetValueContext context;
    context.stats = stats;
    return context;
}

} // namespace

NetWorldReceiver::NetWorldReceiver(World& world) noexcept
    : world_(world), placedObjects_(world), prefabStore_(world), received_(NetAllocator()),
      tracks_(NetAllocator()), settled_(NetAllocator()), baseParts_(NetAllocator()),
      omitted_(NetAllocator()), components_(NetAllocator()), toRelease_(NetAllocator()),
      rerooted_(NetAllocator()), rootless_(NetAllocator()), loosened_(NetAllocator()),
      releasedCompanions_(NetAllocator()), levels_(NetAllocator()), memberTypes_(NetAllocator()),
      memberStarts_(NetAllocator()), members_(NetAllocator()), toldLocal_(NetAllocator()),
      toldDestroyed_(NetAllocator()), toldLostTarget_(NetAllocator()), toldSocket_(NetAllocator()),
      toldUnplaced_(NetAllocator()), toldLoosened_(NetAllocator()),
      toldNotSpawned_(NetAllocator()) {
}

NetWorldReceiver::~NetWorldReceiver() noexcept {
    if (filtering_) {
        (void)world_.SetEntityLinkFilter(nullptr, this);
    }

    if (listening_) {
        (void)world_.RemoveLevelListener(&OnLevel, this);
    }

    if (observing_) {
        (void)world_.RemoveActorObserver(&OnActor, this);
    }
}

Result<void> NetWorldReceiver::TryOpen(const NetClientReplicationDesc& options) noexcept {
    NetClientReplicationDesc desc = options;
    desc.placementType = ObjectTypeIdOf<NetTransform>();
    desc.partPlacementType = ObjectTypeIdOf<NetComponentState>();
    desc.placed = &placedObjects_;
    ObjectRegistry& objects = world_.Objects();
    if (auto built = types_.TryBuild(objects.Types()); !built) {
        return built;
    }

    const NetSchemaTable& table = types_.Table();
    for (const FieldSchema& field :
         table.At(table.Find(desc.partPlacementType))->Type().Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView("placement")) {
            partPlacementField_ = field.id;
        }
    }

    if (auto controller = objects.Types().Acquire(ObjectTypeIdOf<Controller>()); controller) {
        bool found = false;
        for (const FieldSchema& field : controller.Value().Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == StringView("playerState_")) {
                playerStateField_ = field.id;
                found = true;
            }
        }

        // 모르는 채로는 PlayerState를 기다리지 못하고, 그렇다는 것이 드러나지 않는다.
        ROCKS_ASSERT(found);
    }

    if (desc.warnClientWrites) {
        auto check = UniquePtr<NetUntouchedCheck>::TryMake(NetAllocator(), world_, types_);
        if (!check) {
            return Result<void>::Failure(check.Error());
        }

        untouched_ = Move(check.Value());
    }

    NetObjectHost& host = *this;
    auto made = UniquePtr<NetClientReplication>::TryMake(NetAllocator(), objects, world_.Access(),
                                                         host, types_.Table(), desc);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto added = world_.AddActorObserver(&OnActor, this); !added) {
        return added;
    }

    observing_ = true;
    if (auto added = world_.AddLevelListener(&OnLevel, this); !added) {
        return added;
    }

    listening_ = true;
    if (auto set = world_.SetEntityLinkFilter(&AllowsEntityLink, this); !set) {
        return set;
    }

    filtering_ = true;
    replication_ = Move(made.Value());
    RescanLevels(); // 이미 올라온 레벨이다
    return Result<void>::Success();
}

NetObjectId NetWorldReceiver::FindOwnerOf(ObjectHandle object) const noexcept {
    // Actor와 component가 아니면 그것을 소유한 쪽에 번호가 있다.
    ObjectHandle inside = object;
    while (!inside.IsNull() && world_.GetOwningActor(inside).IsNull()) {
        const auto outer = world_.Objects().GetOuter(world_.Access(), inside);
        inside = outer ? outer.Value() : ObjectHandle{};
    }

    return Find(world_.GetOwningActor(inside));
}

bool NetWorldReceiver::HasServerValue(ObjectHandle referrer,
                                      Span<const PathStep> path) const noexcept {
    const NetObjectId id = replication_ ? FindOwnerOf(referrer) : NetObjectId{};
    return !id.IsNull() && replication_->HasReceived(id, referrer, path);
}

bool NetWorldReceiver::AllowsEntityLink(void* owner, World&, ObjectHandle referrer,
                                        Span<const PathStep> path) noexcept {
    return !static_cast<const NetWorldReceiver*>(owner)->HasServerValue(referrer, path);
}

bool NetWorldReceiver::KeepsUnsentLink(void* owner, World& world, ObjectHandle referrer,
                                       Span<const PathStep> path, const Guid&) noexcept {
    const auto& self = *static_cast<const NetWorldReceiver*>(owner);
    // 표시를 끈 component는 서버가 보내지 않는다.
    const auto component = world.With<Component>(
        referrer, [](Component& value) noexcept { return value.IsReplicated(); });
    if (component && !component.Value()) {
        return true;
    }

    const auto type = world.Objects().AcquireType(world.Access(), referrer);
    const uint32 schema = type ? self.types_.Table().Find(type.Value().Id())
                               : static_cast<uint32>(NetSchemaTable::NotFound);
    return schema == NetSchemaTable::NotFound ||
           self.types_.Table().At(schema)->FindField(path) == NetTypeSchema::NoField;
}

bool NetWorldReceiver::KeepsEntityLink(void* owner, World&, ObjectHandle referrer,
                                       Span<const PathStep> path, const Guid& target) noexcept {
    const auto& self = *static_cast<const NetWorldReceiver*>(owner);
    return !self.HasServerValue(referrer, path) ||
           self.replication_->IsWaitingFor(self.FindOwnerOf(referrer), referrer, path, target);
}

bool NetWorldReceiver::TakeSavedReference(ObjectHandle object, const Guid& field) noexcept {
    return world_.TakeEntityLinkNotice(object, field);
}

Result<void> NetWorldReceiver::ReadState(NetBitReader& reader, NetStatBlock* stats) noexcept {
    return replication_->ReadState(reader, ContextOf(stats));
}

Result<void> NetWorldReceiver::ReadMessage(Span<const uint8> message,
                                           NetStatBlock* stats) noexcept {
    return replication_->ReadMessage(message, ContextOf(stats));
}

void NetWorldReceiver::Settle(NetStatBlock* stats, uint64 nowNs) noexcept {
    RequestRerooted();
    ReturnLoosened();
    prefabStore_.Update(*replication_, nowNs, assetWaitWarnMs_);
    (void)replication_->ApplyPending(ContextOf(stats), nowNs);
    if (stats != nullptr) {
        if (const uint32 failures = prefabStore_.TakeFailures(); failures != 0) {
            stats->Add(StatReplAssetFailed, failures);
        }
    }

    if (releasing_) {
        releasing_ = false;
        // 놓은 것은 표에서 빠지므로 하나씩 다시 찾는다.
        toRelease_.Clear();
        received_.ForEach([&](const ObjectHandle& actor, const Received& entry) noexcept {
            if (entry.releasing && !toRelease_.TryPushBack(actor)) {
                releasing_ = true;
            }
        });
        for (const ObjectHandle actor : toRelease_) {
            Release(actor);
        }

        ReleaseMembers();
    }

    // 같은 frame의 ScriptInput부터 켜짐과 숨김이 맞아야 한다(6.22절).
    world_.FlushDeferredEditEffects();
}

void NetWorldReceiver::RunRpcs(NetStatBlock* stats) noexcept {
    // World가 시작하기 전에는 아무 Actor도 시작하지 않는다. 기다리던 것을 버릴 때가 아니다.
    if (world_.State() == WorldState::Playing) {
        replication_->RunRpcs(ContextOf(stats));
    }
}

void NetWorldReceiver::EndRpcs(NetStatBlock* stats, NetRpcDrop why) noexcept {
    replication_->EndRpcs(ContextOf(stats), why);
}

NetObjectId NetWorldReceiver::Find(ObjectHandle actor) const noexcept {
    const Received* entry = received_.Find(actor);
    return entry != nullptr && !entry->releasing ? entry->id : NetObjectId{};
}

Result<void> NetWorldReceiver::Spawn(const NetSpawnRequest& request,
                                     Span<ObjectHandle> parts) noexcept {
    SpawnParams params;
    // 시작 전에 받아도 레벨의 것이 아니다.
    params.spawnedDuringPlay = true;
    // 자리는 서버가 정했다.
    params.spawnCollision = SpawnCollisionMethod::AlwaysSpawn;
    auto actor = request.origin.IsNull() ? world_.SpawnActorDeferred(request.type, params)
                                         : SpawnFromPrefab(request);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    auto adopted = Adopt(request, actor.Value(), parts);
    if (!adopted) {
        Discard(actor.Value());
    }

    return adopted;
}

Result<void> NetWorldReceiver::Adopt(const NetSpawnRequest& request, ObjectHandle actor,
                                     Span<ObjectHandle> parts) noexcept {
    // 이어지는 모든 hook이 맞는 HasAuthority를 본다. 딸린 것은 이쪽의 것이다.
    const bool companion = request.origin.companion;
    if (auto marked = companion ? Result<void>::Success() : world_.MarkActorReceived(actor);
        !marked) {
        return marked;
    }

    if (auto read = ReadBaseParts(request, actor); !read) {
        return read;
    }

    if (baseParts_.Size() + 1 != parts.Size()) {
        Log::Error(LogNetGame,
                   "{Type} has {Local} replicated parts here and {Remote} on the server",
                   types_.Table().At(types_.Table().Find(request.type))->Schema().Name(),
                   baseParts_.Size() + 1, parts.Size());
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    auto transform = world_.NewNetObject(actor, ObjectTypeIdOf<NetTransform>());
    if (!transform) {
        return Result<void>::Failure(transform.Error());
    }

    baseParts_[0].object = transform.Value();
    Received entry;
    entry.id = request.id;
    entry.transform = transform.Value();
    entry.baseParts = static_cast<uint32>(parts.Size());
    entry.companion = companion;
    // 저장된 component의 표시는 클래스에서 읽을 수 없다. 레벨에 놓인 것과 같다.
    entry.settlesParts = !request.origin.IsNull() && !companion;
    if (auto added = received_.InsertOrAssign(actor, entry); !added) {
        return Result<void>::Failure(added.Error());
    }

    parts[0] = actor;
    for (usize index = 0; index < baseParts_.Size(); ++index) {
        parts[index + 1] = baseParts_[index].object;
        // Component가 아니면 적을 것이 없다.
        (void)world_.SetComponentReceived(baseParts_[index].object, true);
    }

    if (entry.settlesParts) {
        for (const PlacedNetPart& part : world_.SavedNetParts(actor)) {
            (void)world_.SetComponentReceived(part.component, true);
        }
    }

    return Result<void>::Success();
}

void NetWorldReceiver::Discard(ObjectHandle actor) noexcept {
    const Received* known = received_.Find(actor);
    const Optional<Received> entry =
        known != nullptr ? Optional<Received>(*known) : Optional<Received>();
    (void)received_.Erase(actor); // 남아 있으면 이쪽에서 없앤 것으로 안다
    (void)tracks_.Erase(actor);
    auto destroyed = world_.DestroyActor(actor);
    if (destroyed || IsGoneError(destroyed.Error())) {
        return;
    }

    // 레벨과 함께만 없어지는 Actor다. 서버의 것으로 남겨 두면 누구도 바꾸지 못한다.
    TypeId type;
    Log::Error(LogNetGame,
               "The server removed a {Type}, but it cannot be removed here ({Error}). It stays "
               "and no longer follows the server",
               TypeNameOf(actor, type), ErrorCodeName(destroyed.Error()));
    if (entry) {
        (void)received_.InsertOrAssign(actor, *entry);
    }

    // 번호를 이미 잊어 어느 값을 받았는지 모른다. 복제하는 자리는 모두 서버가 정한 것으로 친다.
    world_.DropActorEntityLinks(actor, &KeepsUnsentLink, this);
    Release(actor);
}

Result<NetFinishResult> NetWorldReceiver::FinishSpawn(NetObjectId id, ObjectHandle root) noexcept {
    using Finished = Result<NetFinishResult>;
    // 다른 객체의 hook이 먼저 끝냈거나 없앴을 수 있다. 그래도 결과는 같은 자리에서 가린다.
    auto finished = Result<void>::Success();
    auto state = world_.GetActorState(root);
    if (state && state.Value() == ActorState::Constructed) {
        PrepareSpawn(id, root);
        PrepareParts(id, root);
        finished = world_.FinishSpawning(root);
    }

    // 오류 코드로 가르지 않는다. hook이 돌려준 오류가 그대로 온다.
    const bool ending = PhaseOf(root, root) == NetObjectPhase::Ending;
    if (world_.DidActorFail(root) || (!finished && !ending)) {
        Discard(root);
        return Finished::Failure(finished ? ErrorCode::DependencyFailed : finished.Error());
    }

    if (ending) {
        // 시작하지 않은 Actor라 Ending 알림이 오지 않는다. 딸린 것은 이쪽이 없애도 된다.
        if (!IsCompanion(root)) {
            WarnDestroyed(root);
        }

        return Finished::Success({});
    }

    NetFinishResult result;
    const usize count = replication_->PartCount(id);
    for (usize part = 1; part < count; ++part) {
        const NetStateRef ref = replication_->StateOf(id, part);
        if (ref.IsValid() && world_.DidComponentFail(replication_->Store().Object(ref))) {
            result.lost.Set(part);
        }
    }

    return Finished::Success(result);
}

void NetWorldReceiver::OnGivenUp(NetObjectId, TypeId type, bool owned, ErrorCode) noexcept {
    auto made = world_.Objects().Types().Acquire(type);
    if (!made || failedEssential_ != Essential::None) {
        return;
    }

    // PlayerController는 자기 것만 온다. 남의 PlayerState는 그 객체만 빠진다.
    if (made.Value().IsA(ObjectTypeIdOf<GameState>())) {
        failedEssential_ = Essential::GameState;
    } else if (made.Value().IsA(ObjectTypeIdOf<PlayerController>())) {
        failedEssential_ = Essential::PlayerController;
    } else if (owned && made.Value().IsA(ObjectTypeIdOf<PlayerState>())) {
        failedEssential_ = Essential::PlayerState;
    }
}

bool NetWorldReceiver::IsPlayerStateMissing(ObjectHandle controller) const noexcept {
    const NetObjectId id = Find(controller);
    return !id.IsNull() && replication_->IsUnresolved(id, playerStateField_);
}

bool NetWorldReceiver::IsReadyToStart() const noexcept {
    if (replication_->Levels().HasSentReady()) {
        return true;
    }

    const auto* gameplay = world_.GetSubsystem<GameplayWorldSubsystem>();
    return world_.State() == WorldState::Playing && gameplay != nullptr &&
           !gameplay->ReceivedPlayerController().IsNull() && world_.IsLoadSettled();
}

void NetWorldReceiver::Destroy(NetObjectId, ObjectHandle root, NetDestroyReason) noexcept {
    Discard(root);
}

Result<ObjectHandle> NetWorldReceiver::SpawnSubobject(NetObjectId, ObjectHandle root,
                                                      TypeId type) noexcept {
    // 자기 복제 필드가 없는 component는 표에 없다. 그래서 표가 아니라 타입으로 가린다. 보낸 쪽에만
    // 있는 타입이면 NotFound다.
    auto wanted = world_.Objects().Types().Acquire(type);
    if (!wanted) {
        return Result<ObjectHandle>::Failure(wanted.Error());
    }

    if (wanted.Value().IsA(ObjectTypeIdOf<Component>())) {
        auto added = world_.AddComponentDeferred(root, type);
        if (added) {
            // Actor와 함께 시작하지 않는다. 붙을 곳이 준비되면 FinishSubobject가 온다.
            (void)world_.SetComponentReceived(added.Value(), true);
            (void)world_.HoldComponentStart(added.Value());
        }

        return added;
    }

    if (!types_.Contains(type)) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    // 부분인 동안 World가 살려 둔다. 가리키는 필드가 늦게 올 수 있다.
    return world_.NewNetObject(root, type);
}

Result<void> NetWorldReceiver::FinishSubobject(NetObjectId, ObjectHandle,
                                               ObjectHandle object) noexcept {
    // Component가 아니면 끝낼 것이 없다.
    auto finished = Result<void>::Success();
    auto state = world_.GetComponentState(object);
    if (state && state.Value() == ComponentState::Constructed) {
        finished = world_.FinishAddingComponent(object);
    }

    if (world_.DidComponentFail(object)) {
        return Result<void>::Failure(finished ? ErrorCode::DependencyFailed : finished.Error());
    }

    // 게임이 없앤 것은 실패가 아니다.
    if (finished || !world_.GetComponentState(object) || world_.IsPendingDestroy(object)) {
        return Result<void>::Success();
    }

    (void)world_.DestroyComponent(object);
    return finished;
}

void NetWorldReceiver::DestroySubobject(NetObjectId, ObjectHandle root,
                                        ObjectHandle object) noexcept {
    ReleasePart(root, object);
    if (!world_.DropNetObject(root, object)) {
        // 이미 없으면 할 일이 없다.
        (void)world_.DestroyComponent(object);
    }
}

void NetWorldReceiver::Detach(NetObjectId, ObjectHandle root, bool keepsParts) noexcept {
    if (Received* entry = received_.Find(root); entry != nullptr) {
        entry->keepsParts = keepsParts;
    }

    Release(root);
}

void NetWorldReceiver::DropKeptParts(ObjectHandle root) noexcept {
    // component는 이쪽이 쥔 것이 아니라 놓을 것이 없다.
    for (usize at = world_.CountNetObjects(root); at-- != 0;) {
        const ObjectHandle object = world_.GetNetObject(root, at);
        if (!IsReceivedPart(root, object)) {
            (void)world_.DropNetObject(root, object);
        }
    }
}

bool NetWorldReceiver::HasStarted() const noexcept {
    return world_.State() == WorldState::Playing;
}

void NetWorldReceiver::Release(ObjectHandle actor) noexcept {
    if (const Received* entry = received_.Find(actor); entry != nullptr && entry->companion) {
        // 처음부터 이쪽의 것이다. 자리를 나르던 것만 없앤다. 번호를 잊기 앞에, 서버가 정한 자리의
        // 연결을 버린다. 뒤에 온 대상이 그 값을 덮지 않게 한다.
        world_.DropActorEntityLinks(actor, &KeepsEntityLink, this);
        const ObjectHandle transform = entry->transform;
        (void)received_.Erase(actor);
        (void)releasedCompanions_.Add(actor); // 없으면 이쪽이 더한 component에 잘못 경고할 뿐이다
        (void)world_.DropNetObject(actor, transform);
        return;
    }

    world_.DropActorEntityLinks(actor, &KeepsEntityLink, this);
    if (untouched_) {
        untouched_->Forget(actor); // 이제 이쪽이 바꿔도 된다
    }

    (void)FinishTrack(actor);
    // 놓으면 NetTransform도 없어진다. 자리를 받은 적이 없으면 속도도 없다.
    ReceivedState state;
    const Received* received = received_.Find(actor);
    const bool moves = world_.IsActorMovedByServer(actor) && received != nullptr &&
                       ReadPlacement(*received, state) &&
                       state.placement.mode != NetPlacementMode::None;
    auto released = world_.ReleaseReceivedActor(actor, received != nullptr && received->keepsParts);
    if (moves) {
        world_.SetReceivedVelocity(actor, state.velocity); // 이제 이쪽이 이어서 움직인다
    }

    if (released || released.Error() != ErrorCode::OutOfMemory) {
        (void)received_.Erase(actor);
        return;
    }

    if (Received* entry = received_.Find(actor); entry != nullptr) {
        entry->releasing = true;
        releasing_ = true;
        return;
    }

    // 번호를 받기 전에 끝난 명단의 구성원이다.
    const auto level = world_.GetActorLevel(actor);
    if (ReceivedLevel* entry = level ? FindLevel(level.Value()) : nullptr;
        entry != nullptr && !entry->unreleased.Contains(actor)) {
        // 명단의 것은 자리를 잡아 두었다. 그 밖의 것은 없애지 못한 것이고, 잃어도 수명만 걸리지
        // 않는다.
        (void)entry->unreleased.TryPushBack(actor);
        releasing_ = true;
    }
}

void NetWorldReceiver::SetRole(NetObjectId, ObjectHandle, NetRole, bool) noexcept {
    // 값은 NetClientReplication이 갖는다(RoleOf, IsOwned).
}

void NetWorldReceiver::OnRoleChanged(NetObjectId, ObjectHandle, NetRole, bool) noexcept {
    // 조종이 바뀐 것을 Pawn에 알리는 일은 NW6f다.
}

NetObjectPhase NetWorldReceiver::PhaseOf(ObjectHandle root, ObjectHandle part) const noexcept {
    auto actor = world_.GetActorState(root);
    if (!actor || actor.Value() == ActorState::PendingDestroy) {
        return NetObjectPhase::Ending;
    }

    if (part == root || world_.HoldsNetObject(root, part)) {
        return actor.Value() == ActorState::Playing ? NetObjectPhase::Playing
                                                    : NetObjectPhase::BeforePlay;
    }

    auto component = world_.GetComponentState(part);
    if (!component || component.Value() == ComponentState::PendingDestroy) {
        return NetObjectPhase::Ending;
    }

    return component.Value() == ComponentState::Playing ? NetObjectPhase::Playing
                                                        : NetObjectPhase::BeforePlay;
}

bool NetWorldReceiver::WaitsToStart(ObjectHandle root, ObjectHandle part) const noexcept {
    // component가 아닌 부분은 Actor와 함께 시작한다.
    const bool component = part != root && !world_.HoldsNetObject(root, part);
    return world_.WaitsToStart(component ? part : root);
}

bool NetWorldReceiver::IsReceivedPart(ObjectHandle actor, ObjectHandle object) const noexcept {
    const NetObjectId id = Find(actor);
    const usize count = replication_->PartCount(id);
    for (usize part = 1; part < count; ++part) {
        const NetStateRef ref = replication_->StateOf(id, part);
        if (ref.IsValid() && replication_->Store().Object(ref) == object) {
            return true;
        }
    }

    return false;
}

void NetWorldReceiver::OnActor(void* context, World& world, const ActorNotice& notice) noexcept {
    auto& self = *static_cast<NetWorldReceiver*>(context);
    // World가 끝나며 없애는 것은 알릴 일이 아니다.
    const bool playing = world.State() == WorldState::Playing;
    switch (notice.kind) {
    case ActorNoticeKind::Starting:
        self.CheckLocal(notice.actor);
        break;
    case ActorNoticeKind::ComponentAdded:
        if (!self.IsReleased(notice.actor) && !self.IsCompanion(notice.actor) &&
            self.IsLocalCopy(notice.actor, notice.object)) {
            self.WarnLocal(notice.object);
        }

        break;
    case ActorNoticeKind::Placed:
        if (self.untouched_ && !world.HasActorAuthority(notice.actor)) {
            self.untouched_->Keep(notice.actor);
        }

        break;
    case ActorNoticeKind::Ending:
        if (self.untouched_) {
            self.untouched_->Forget(notice.actor);
        }

        if (playing && !self.Find(notice.actor).IsNull() && !self.IsCompanion(notice.actor) &&
            !self.IsInLeavingLevel(notice.actor)) {
            self.WarnDestroyed(notice.actor);
        }

        (void)self.releasedCompanions_.Erase(notice.actor);
        break;
    case ActorNoticeKind::ComponentRemoving:
        // 서버가 뺀 부분은 이미 표에 없다.
        if (playing && self.IsReceivedPart(notice.actor, notice.object) &&
            !self.IsInLeavingLevel(notice.actor)) {
            self.WarnDestroyed(notice.object);
        }

        break;
    default:
        break;
    }
}

bool NetWorldReceiver::IsReleased(ObjectHandle actor) const noexcept {
    // 번호를 아직 받지 않았거나 서버가 닫은 레벨의 것은 여전히 서버의 것이다.
    return (world_.IsActorReceived(actor) && !world_.IsActorHeldByServer(actor)) ||
           releasedCompanions_.Contains(actor);
}

bool NetWorldReceiver::IsLocalCopy(ObjectHandle actor, ObjectHandle component) const noexcept {
    // 저장된 것은 번호를 받기 전에도, 복제를 끈 Actor에서도 서버에 짝이 있다.
    if (IsReceivedPart(actor, component) || world_.GetPlacedIndex(component) != 0) {
        return false;
    }

    if (world_.IsReplicatedClass(component)) {
        return true;
    }

    // 클래스가 선언한 것은 서버가 표지를 껐을 수 있다. 양쪽에 하나씩 있는 것이 맞다.
    auto flagged = world_.With<Component>(
        component, [](Component& value) noexcept { return value.IsReplicated(); });
    return flagged && flagged.Value() &&
           FindDeclared(world_, actor, component) == NetComponentState::NotDeclared;
}

void NetWorldReceiver::CheckLocal(ObjectHandle actor) noexcept {
    // 레벨에 놓인 Actor는 서버에도 있다. 저장된 component를 가릴 수 있으면 더한 것만 본다.
    const bool fromLevel = world_.IsActorFromLevel(actor);
    if (world_.HasActorAuthority(actor) || IsReleased(actor) || IsCompanion(actor) ||
        (fromLevel && !world_.IsActorPlacedInNetLevel(actor))) {
        return;
    }

    if (!fromLevel && !world_.IsActorReceived(actor) && world_.IsReplicatedClass(actor)) {
        WarnLocal(actor);
        return;
    }

    components_.Clear();
    auto copied = world_.With<Actor>(
        actor, [this](Actor& value) noexcept { return components_.TryAppend(value.Components()); });
    if (!copied) {
        return; // 알림을 하나 놓칠 뿐이다
    }

    for (const ObjectHandle component : components_) {
        // 서버가 뺐거나 시작에 실패한 부분은 정리를 기다리는 동안 아직 목록에 있다.
        if (!world_.IsPendingDestroy(component) && IsLocalCopy(actor, component)) {
            WarnLocal(component);
        }
    }
}

void NetWorldReceiver::WarnLocal(ObjectHandle object) noexcept {
    auto type = world_.Objects().AcquireType(world_.Access(), object);
    if (type && RememberFirst(toldLocal_, type.Value().Id())) {
        Log::Warning(LogNetGame,
                     "{Type} was created on this client but only the server replicates it; check "
                     "HasAuthority before creating it",
                     NetTypeName(type.Value()));
    }
}

void NetWorldReceiver::WarnDestroyed(ObjectHandle object) noexcept {
    auto type = world_.Objects().AcquireType(world_.Access(), object);
    const TypeId id = type ? type.Value().Id() : TypeId{};
    if (RememberFirst(toldDestroyed_, id)) {
        Log::Warning(LogNetGame,
                     "This client destroyed {Type}, which the server still replicates; only the "
                     "server should destroy it",
                     type ? NetTypeName(type.Value()) : StringView("an object"));
    }
}

} // namespace rocks::net
