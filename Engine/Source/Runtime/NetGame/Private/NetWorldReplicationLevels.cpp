#include "NetWorldReplication.h"

#include "NetGameLog.h"
#include "NetPlacedParts.h"
#include "NetTold.h"
#include "NetWorldErrors.h"

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerLevels.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// 레벨에 놓인 Actor를 등록한다(Docs/Design/GameNetworking 6.52·6.53절).
namespace rocks::net {
namespace {

// 저장된 것과 prefab이 펼친 것을 모두 돈다. visit은 게임 코드를 부르지 않으므로 목록이 바뀌지
// 않는다.
template <typename Visitor>
void ForEachActorIn(World& world, ObjectHandle level, Visitor&& visit) noexcept {
    (void)world.With<Level>(level, [&](Level& value) noexcept {
        for (const ObjectHandle actor : value.Actors()) {
            visit(actor);
        }

        for (const ObjectHandle actor : value.SpawnedActors()) {
            visit(actor);
        }
    });
}

} // namespace

void NetWorldReplication::OnLevel(void* owner, World&, ObjectHandle level,
                                  LevelChange change) noexcept {
    auto& self = *static_cast<NetWorldReplication*>(owner);
    if (change == LevelChange::AdoptionFinished) {
        self.AddLevel(level);
    } else if (change == LevelChange::Removing) {
        self.RemoveLevel(level);
    }
}

NetWorldReplication::PlacedLevel* NetWorldReplication::FindLevel(ObjectHandle level) noexcept {
    for (PlacedLevel& entry : levels_) {
        if (entry.level == level) {
            return &entry;
        }
    }

    return nullptr;
}

const NetWorldReplication::PlacedLevel*
NetWorldReplication::FindLevel(ObjectHandle level) const noexcept {
    return const_cast<NetWorldReplication*>(this)->FindLevel(level);
}

void NetWorldReplication::AddLevel(ObjectHandle level) noexcept {
    const LevelRosterState roster = world_.GetLevelRosterState(level);
    // 명단이 없으면 두 쪽이 같은 레벨인지 알 길이 없다. 그 안의 Actor는 실행 중에 생긴 것과 같다.
    if (!roster.kept || FindLevel(level) != nullptr) {
        return;
    }

    levelsChanged_ = true;
    if (!levels_.TryPushBack(PlacedLevel{})) {
        rescanLevels_ = true; // 다음 Prepare가 World에서 찾는다
        return;
    }

    PlacedLevel& entry = levels_.Last();
    entry.level = level;
    if (!roster.IsComplete()) {
        RefuseLevel(entry, "its placed actors could not all be loaded", roster.error);
        return;
    }

    entry.facts = ReadNetLevel(world_, level);
    AdvanceLevel(entry);
}

void NetWorldReplication::RescanLevels() noexcept {
    rescanLevels_ = false; // 도는 동안 또 실패하면 다시 선다
    levelsChanged_ = true;
    world_.ForEachLevel([this](ObjectHandle level) noexcept {
        if (world_.IsLevelAdoptionFinished(level)) {
            AddLevel(level);
        }
    });
}

void NetWorldReplication::AdvanceLevels() noexcept {
    if (rescanLevels_) {
        RescanLevels();
    }

    for (PlacedLevel& entry : levels_) {
        if (entry.refused) {
            continue;
        }

        if (!entry.published) {
            AdvanceLevel(entry);
        } else if (entry.resync) {
            entry.resync = false; // 도는 동안 또 모자라면 다시 선다
            SyncLevel(entry.level);
        }
    }
}

void NetWorldReplication::RefuseLevel(PlacedLevel& entry, StringView why,
                                      ErrorCode error) noexcept {
    entry.refused = true;
    levelsChanged_ = true;
    (void)world_.With<Level>(entry.level, [&](Level& level) noexcept {
        Log::Error(LogNetGame,
                   "The actors placed in level {Level} are not replicated: {Why} "
                   "({Error})",
                   level.Name(), why, ErrorCodeName(error));
    });
    // 명단에 없는 것도 든다. 끈 채 놓였다가 그사이 켠 것이다.
    ForEachActorIn(world_, entry.level,
                   [this](ObjectHandle actor) noexcept { NoteCannotLead(actor); });
}

Result<void> NetWorldReplication::TryAddLevel(PlacedLevel& entry) noexcept {
    const ObjectHandle level = entry.level;
    const NetLevelFacts& facts = entry.facts;
    NetServerLevelDesc desc;
    desc.key = facts.key;
    desc.memberCount = static_cast<uint32>(world_.PlacedNetActors(level).Size());
    desc.rosterHash = facts.rosterHash;
    desc.skippedObjects = world_.GetLevelRosterState(level).skippedObjects;
    desc.persistent = facts.persistent;
    desc.placed = facts.placed;
    desc.place = facts.place;
    auto added = world_.With<Level>(level, [&](Level& value) noexcept {
        desc.name = value.Name();
        return replication_.Levels().TryAdd(desc);
    });
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    entry.id = added.Value();
    levelsChanged_ = true;
    return Result<void>::Success();
}

void NetWorldReplication::AdvanceLevel(PlacedLevel& entry) noexcept {
    if (entry.id.IsNull()) {
        if (auto added = TryAddLevel(entry); !added) {
            if (added.Error() == ErrorCode::CapacityExceeded) {
                // 도착을 기다리느라 잠시 찬 것일 수 있다. 자리가 나면 등록한다.
                ReportFull(entry);
            } else if (added.Error() == ErrorCode::AlreadyExists) {
                RefuseLevel(entry, "the same level is already loaded", added.Error());
            } else if (!IsTransientError(added.Error())) {
                RefuseLevel(entry, "it cannot be registered", added.Error());
            }

            return;
        }
    }

    const usize count = world_.PlacedNetActors(entry.level).Size();
    for (; entry.nextMember < count; ++entry.nextMember) {
        if (!RegisterMember(entry, entry.nextMember)) {
            return; // 다음 Prepare가 잇는다
        }
    }

    // 저장에서 이미 없어진 것과 등록하기 전에 없어진 것이다. 둘 다 받는 쪽에는 있다.
    const Span<const Guid> removed = world_.RemovedNetActors(entry.level);
    for (; entry.nextRemoved < removed.Size(); ++entry.nextRemoved) {
        auto told = replication_.Levels().AddEndedLate(entry.id, removed[entry.nextRemoved]);
        if (!told && IsTransientError(told.Error())) {
            return;
        }
    }

    // component의 상태가 모자란 채 첫 레코드가 가면, 받는 쪽은 서버가 놓은 component로 알고 제
    // 것으로 만든다.
    if (sweep_) {
        Sweep();
    }

    if (sweep_) {
        return;
    }

    entry.published = replication_.Levels().Publish(entry.id);
    ROCKS_ASSERT(entry.published);
    levelsChanged_ = true;
    // 여러 패스에 걸쳐 등록하는 동안 이미 지나간 구성원도 켜고 껐을 수 있다.
    SyncLevel(entry.level);
}

Result<void> NetWorldReplication::DescribeLevels(const NetObjectTextOptions& options,
                                                 StringBuilderBase& out) const noexcept {
    if (auto written = replication_.Levels().Describe(options, out); !written) {
        return written;
    }

    if (rescanLevels_) {
        out.Append("some levels have not been read yet\n");
    } else if (levels_.IsEmpty()) {
        out.Append("no level with replicated actors is loaded\n");
    }

    // 위에는 등록한 레벨만 있다.
    for (const PlacedLevel& entry : levels_) {
        if (!entry.refused && !entry.id.IsNull()) {
            continue;
        }

        (void)world_.With<Level>(entry.level, [&](Level& level) noexcept {
            AppendQuoted(out.Append("level "), level.Name());
        });
        out.Append(entry.refused    ? ": not replicated (see the log)\n"
                   : entry.toldFull ? ": waits for free object numbers (net.repl.max_objects)\n"
                                    : ": still being registered\n");
    }

    return out.Status();
}

Result<void> NetWorldReplication::TryListLevels(NetLevelRoster& out) noexcept {
    if (auto listed = replication_.Levels().TryListPublished(out.levels); !listed) {
        return listed;
    }

    out.isComplete = !rescanLevels_;
    out.waitingLevels = 0;
    for (const PlacedLevel& entry : levels_) {
        if (entry.WaitsForRoom()) {
            ++out.waitingLevels;
        } else if (!entry.published && !entry.refused) {
            out.isComplete = false;
        }
    }

    levelsChanged_ = false;
    return Result<void>::Success();
}

ObjectHandle NetWorldReplication::FindReplicatedLevel(const Guid& key) const noexcept {
    for (const PlacedLevel& entry : levels_) {
        if (!entry.refused && !entry.id.IsNull() && world_.GetLevelNetKey(entry.level) == key) {
            return entry.level;
        }
    }

    return ObjectHandle{};
}

bool NetWorldReplication::IsRegisteringLevelOf(uint32 connection,
                                               StringBuilderBase* name) const noexcept {
    if (rescanLevels_) {
        if (name != nullptr) {
            name->Append("a level that has not been read yet");
        }

        return true;
    }

    for (const PlacedLevel& entry : levels_) {
        if (entry.published || entry.refused || entry.WaitsForRoom() ||
            replication_.Levels().LinkOf(connection, entry.facts.key) != NetLevelLink::Waiting) {
            continue;
        }

        if (name != nullptr) {
            (void)world_.With<Level>(entry.level, [name](Level& level) noexcept {
                AppendQuoted(name->Append("level "), level.Name());
            });
        }

        return true;
    }

    return false;
}

void NetWorldReplication::SyncLevel(ObjectHandle level) noexcept {
    ForEachActorIn(world_, level, [this](ObjectHandle actor) noexcept {
        if (replication_.Find(actor).IsNull() == world_.WantsActorReplication(actor)) {
            SyncActor(actor);
        }
    });
}

bool NetWorldReplication::RegisterMember(PlacedLevel& entry, uint32 member) noexcept {
    const PlacedNetActor placed = world_.PlacedNetActors(entry.level)[member];
    NetMemberEnd end = NetMemberEnd::None;
    if (!world_.HasActor(placed.actor)) {
        end = placed.keptOnClients ? NetMemberEnd::Detached : NetMemberEnd::Destroyed;
    } else if (world_.IsActorGoneOnClients(placed.actor) ||
               !world_.With<Actor>(placed.actor, [](Actor&) noexcept {})) {
        end = NetMemberEnd::Destroyed;
    } else if (!world_.WantsActorReplication(placed.actor)) {
        end = NetMemberEnd::Detached;
    } else if (world_.IsPendingDestroy(placed.actor)) {
        end = NetMemberEnd::Destroyed;
    }

    if (end == NetMemberEnd::None) {
        auto started = StartPlaced(entry, placed.actor, member, false);
        if (started) {
            // 적지 못하면 견주지 않고 보낸다.
            (void)fresh_.TryPushBack(placed.actor);
            return true;
        }

        if (IsTransientError(started.Error())) {
            return false;
        }

        // 하나 때문에 레벨 전체가 멈추지 않는다.
        RefuseActor(placed.actor, started.Error());
        end = NetMemberEnd::Detached;
    }

    replication_.Levels().SkipMember(entry.id, member, end);
    return true;
}

Result<void> NetWorldReplication::StartPlaced(const PlacedLevel& entry, ObjectHandle actor,
                                              uint32 member, bool late) noexcept {
    if (HasTooManyPlacedParts(world_, actor)) {
        Log::Error(LogNetGame,
                   "Actor #{Slot} has more than {Count} components saved in its level; the ones "
                   "after them cannot be told apart",
                   actor.slot, uint32{NetPlacement::MaxDeclared});
        // 번호가 모자란 것(CapacityExceeded)과 달리 다시 해도 같다.
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    auto settings =
        world_.With<Actor>(actor, [](Actor& value) noexcept { return value.Replication(); });
    if (!settings) {
        return Result<void>::Failure(settings.Error());
    }

    auto type = world_.Objects().AcquireType(world_.Access(), actor);
    if (!type) {
        return Result<void>::Failure(type.Error());
    }

    if (auto read =
            ReadNetPlacedParts(world_, types_, actor, world_.SavedNetParts(actor), baseParts_);
        !read) {
        return read;
    }

    auto transform = placements_.TryCreate(actor);
    if (!transform) {
        return Result<void>::Failure(transform.Error());
    }

    baseParts_[0].object = transform.Value();
    const NetObjectDesc desc = DescOf(actor, settings.Value());
    NetServerLevels& levels = replication_.Levels();
    NetObjectId object;
    auto done = Result<void>::Success();
    if (late) {
        auto added = levels.AddLate(
            entry.id,
            NetLateMemberDesc{.entity = world_.GetEntityId(actor),
                              .partsHash = HashNetPlacedParts(world_, actor, type.Value().Id()),
                              .member = member,
                              .object = desc},
            Context());
        done = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
        object = added ? added.Value() : NetObjectId{};
    } else {
        done = levels.Register(entry.id, member, desc, Context());
        object = levels.MemberId(entry.id, member);
    }

    if (!done) {
        placements_.Drop(actor, transform.Value());
        return done;
    }

    interestSource_.ApplySettings(actor, object, settings.Value(), true);

    // 여기서부터 되돌리면 받는 쪽의 것이 끝난다. 못 한 것은 다음 Prepare의 Sweep이 잇는다. 명단은
    // 그 뒤에야 보낸다. 추가 block은 바로 가지만, 레코드는 받는 쪽의 확인이 온 뒤에 간다.
    RestartPlacement(actor);

    (void)SyncParts(actor, object);
    if (!owners_.TryTrack(actor, object)) {
        sweep_ = true;
    }

    dependencies_.NoteRegistered(actor);
    return Result<void>::Success();
}

void NetWorldReplication::RegisterPlaced(ObjectHandle actor) noexcept {
    // 재생성하는 도중의 새 Actor에는 저장된 component가 아직 다 없다.
    if (!world_.IsActorStartAnnounced(actor)) {
        return; // Starting이 등록한다
    }

    const auto level = world_.GetActorLevel(actor);
    PlacedLevel* entry = level ? FindLevel(level.Value()) : nullptr;
    if (entry == nullptr || !entry->published) {
        return; // 레벨을 등록할 때 함께 한다
    }

    const uint32 member = MemberOf(level.Value(), world_.GetEntityId(actor));
    auto started = StartPlaced(*entry, actor, member, true);
    if (!started) {
        if (IsTransientError(started.Error())) {
            sweep_ = true;
        } else if (started.Error() == ErrorCode::CapacityExceeded) {
            // 도착을 기다리느라 잠시 찬 것일 수 있다.
            entry->resync = true;
            ReportFull(*entry);
        } else if (!IsGoneError(started.Error())) {
            RefuseActor(actor, started.Error());
        }
    }
}

void NetWorldReplication::ReportFull(PlacedLevel& entry) noexcept {
    if (entry.toldFull) {
        return;
    }

    entry.toldFull = true;
    levelsChanged_ = true;
    (void)world_.With<Level>(entry.level, [&](Level& level) noexcept {
        Log::Error(LogNetGame,
                   "There are not enough object numbers for the actors placed in level {Level}; "
                   "they are replicated when enough are free (net.repl.max_objects)",
                   level.Name());
    });
}

void NetWorldReplication::KeepPlaced(ObjectHandle actor) noexcept {
    const auto enabled = world_.With<Actor>(
        actor, [](Actor& value) noexcept { return value.Replication().enabled; });
    if (!skipsUntouched_ || !enabled || !enabled.Value()) {
        return; // 뒤에 켠 것은 명단에 없으므로 언제나 보낸다
    }

    auto values = UniquePtr<NetPlacedValues>::TryMake(NetAllocator());
    const bool kept = values &&
                      values.Value()->TryKeep(world_, types_, actor, world_.SavedNetParts(actor)) &&
                      kept_.InsertOrAssign(actor, Move(values.Value()));
    lostKept_ = lostKept_ || !kept;
}

bool NetWorldReplication::OnEntityLink(void* owner, World& world, ObjectHandle referrer,
                                       Span<const PathStep> path) noexcept {
    auto& self = *static_cast<NetWorldReplication*>(owner);
    const auto type = world.Objects().AcquireType(world.Access(), referrer);
    const uint32 schema = type ? self.types_.Table().Find(type.Value().Id())
                               : static_cast<uint32>(NetSchemaTable::NotFound);
    if (schema == NetSchemaTable::NotFound ||
        self.types_.Table().At(schema)->FindField(path) == NetTypeSchema::NoField) {
        return true;
    }

    // 필드는 Actor와 component뿐 아니라 그것이 소유한 객체에도 있다.
    ObjectHandle inside = referrer;
    while (!inside.IsNull() && world.GetOwningActor(inside).IsNull()) {
        const auto outer = world.Objects().GetOuter(world.Access(), inside);
        inside = outer ? outer.Value() : ObjectHandle{};
    }

    const ObjectHandle actor = world.GetOwningActor(inside);
    if (UniquePtr<NetPlacedValues>* values = self.kept_.Find(actor); values != nullptr) {
        (*values)->MarkLinked();
    }

    self.replication_.MarkTouched(self.replication_.Find(actor), NetTouch::Linked);
    return true;
}

void NetWorldReplication::JudgePlaced() noexcept {
    for (const ObjectHandle actor : fresh_) {
        const NetObjectId object = replication_.Find(actor);
        if (object.IsNull()) {
            continue; // 그사이 끝났다
        }

        const PlacedNetActor* saved = world_.FindSavedNetActor(actor);
        const UniquePtr<NetPlacedValues>* values = kept_.Find(actor);
        // 담지 못했거나, 놓인 뒤에 다시 만든 Actor다.
        NetPlacedJudgement now{.touch = lostKept_ ? NetTouch::Memory : NetTouch::Structure};
        if (saved != nullptr && saved->restored) {
            // 저장한 필드 값은 담기 전에 쓰였으므로 견주면 언제나 같다.
            now.touch = NetTouch::Saved;
        } else if (values != nullptr) {
            now = (*values)->Judge(world_, types_, replication_, componentStates_, object);
        }

        replication_.SetFirstTouch(object, now.touch, now.part, now.field);
    }

    fresh_.Clear();
    if (kept_.IsEmpty()) {
        return;
    }

    (void)kept_.EraseIf(
        [this](const ObjectHandle& actor, const UniquePtr<NetPlacedValues>&) noexcept {
            const auto level = world_.GetActorLevel(actor);
            const PlacedLevel* entry = level ? FindLevel(level.Value()) : nullptr;
            return !level || (entry != nullptr && (entry->published || entry->refused));
        });
    lostKept_ = lostKept_ && !kept_.IsEmpty(); // 다음 레벨의 까닭에 섞이지 않는다
}

void NetWorldReplication::NoteGone(ObjectHandle actor, bool regenerated) noexcept {
    if (!world_.IsActorPlacedInNetLevel(actor) || !world_.TellsClientsOfDestroy(actor)) {
        return;
    }

    const auto level = world_.GetActorLevel(actor);
    const auto leaving =
        level ? world_.IsLevelPendingDestroy(level.Value()) : Result<bool>::Failure(level.Error());
    if (!leaving || leaving.Value()) {
        return; // 레벨과 함께 없어진다
    }

    const PlacedLevel* entry = FindLevel(level.Value());
    if (entry != nullptr && entry->refused) {
        return;
    }

    const GoneActor gone{.level = level.Value(),
                         .entity = world_.GetEntityId(actor),
                         .regenerated = regenerated ? actor : ObjectHandle{}};
    if (!gone_.TryPushBack(gone) && !spareGone_.TryPushBack(gone)) {
        Log::Error(LogNetGame,
                   "There is no memory to tell clients that placed actor {Entity} is "
                   "gone; they keep it until the level is loaded again",
                   gone.entity);
    }
}

void NetWorldReplication::SendGone() noexcept {
    for (usize index = gone_.Size(); index-- > 0;) {
        if (TrySendGone(gone_[index])) {
            (void)gone_.TryRemoveAtSwap(index);
        }
    }

    for (usize index = spareGone_.Size(); index-- > 0;) {
        if (TrySendGone(spareGone_[index])) {
            spareGone_.RemoveAtSwap(index);
        }
    }
}

bool NetWorldReplication::TrySendGone(const GoneActor& gone) noexcept {
    const PlacedLevel* entry = FindLevel(gone.level);
    if (entry == nullptr) {
        // 아직 편입하는 중이거나, 없어졌다.
        const auto leaving = world_.IsLevelPendingDestroy(gone.level);
        return !leaving || leaving.Value();
    }

    if (entry->refused) {
        return true;
    }

    if (!entry->published || world_.IsActorBeingRegenerated(gone.regenerated)) {
        return false;
    }

    if (!gone.regenerated.IsNull() && !world_.FindActorByEntityId(gone.entity).IsNull()) {
        return true; // 새 Actor가 이었다
    }

    // 명단을 등록할 때 이미 알렸으면 AlreadyExists다.
    auto told = replication_.Levels().AddEndedLate(entry->id, gone.entity,
                                                   MemberOf(gone.level, gone.entity));
    return told || !IsTransientError(told.Error());
}

uint32 NetWorldReplication::MemberOf(ObjectHandle level, const Guid& entity) const noexcept {
    const PlacedNetActor* listed = world_.FindPlacedNetActor(level, entity);
    return listed != nullptr ? static_cast<uint32>(listed - world_.PlacedNetActors(level).Data())
                             : NetLateMemberDesc::NotInRoster;
}

void NetWorldReplication::RemoveLevel(ObjectHandle level) noexcept {
    // 아직 등록하지 않은 Actor에 쥔 호출이다. 이 Actor들은 시작을 알리지 않은 채 없어지기도 한다.
    if (replication_.Rpcs().HeldCalls() != 0) {
        ForEachActorIn(world_, level, [this](ObjectHandle actor) noexcept {
            if (replication_.Find(actor).IsNull()) {
                replication_.Rpcs().DropHeld(actor, NetRpcDrop::WithLevel);
            }
        });
    }

    PlacedLevel* entry = FindLevel(level);
    if (entry == nullptr) {
        return;
    }

    if (!entry->id.IsNull()) {
        // 받는 쪽은 레벨과 함께 버린다. 구성원의 끝은 가지 않는다.
        ForEachActorIn(world_, level, [this](ObjectHandle actor) noexcept {
            if (world_.IsActorPlacedInNetLevel(actor)) {
                EndObject(actor, true);
                owners_.Untrack(actor);
            }
        });
        replication_.Levels().Remove(entry->id);
    }

    (void)levels_.TryRemoveAtSwap(static_cast<usize>(entry - levels_.Data()));
    levelsChanged_ = true;
}

} // namespace rocks::net
