#include "NetWorldReceiver.h"

#include "NetGameLog.h"
#include "NetPlacedParts.h"
#include "NetWorldErrors.h"

#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetGame/NetComponentState.generated.h>
#include <NetGame/NetTransform.generated.h>
#include <NetReplication/NetStateText.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>
#include <World/World.h>

// 레벨에 놓인 Actor를 서버의 번호에 잇는다(Docs/Design/GameNetworking 6.54절).
namespace rocks::net {

void NetWorldReceiver::OnLevel(void* owner, World&, ObjectHandle level,
                               LevelChange change) noexcept {
    auto& self = *static_cast<NetWorldReceiver*>(owner);
    if (change == LevelChange::AdoptionFinished) {
        self.AddLevel(level);
    } else if (change == LevelChange::Removing) {
        self.RemoveLevel(level);
    }
}

NetWorldReceiver::ReceivedLevel* NetWorldReceiver::FindLevel(ObjectHandle level) noexcept {
    for (ReceivedLevel& entry : levels_) {
        if (entry.level == level) {
            return &entry;
        }
    }

    return nullptr;
}

const NetWorldReceiver::ReceivedLevel* NetWorldReceiver::FindLevel(uint32 serial) const noexcept {
    for (const ReceivedLevel& entry : levels_) {
        if (serial != 0 && entry.serial == serial) {
            return &entry;
        }
    }

    return nullptr;
}

void NetWorldReceiver::AddLevel(ObjectHandle level) noexcept {
    const LevelRosterState roster = world_.GetLevelRosterState(level);
    if (!roster.kept || FindLevel(level) != nullptr) {
        return;
    }

    if (!levels_.TryPushBack(ReceivedLevel(NetAllocator()))) {
        rescanLevels_ = true;
        return;
    }

    ReceivedLevel& entry = levels_.Last();
    entry.level = level;
    auto serial = Result<uint32>::Failure(roster.error);
    if (roster.IsComplete()) {
        auto reserved = entry.unreleased.TryReserve(world_.PlacedNetActors(level).Size());
        serial = reserved ? TryAddLevel(level) : Result<uint32>::Failure(reserved.Error());
        if (!serial && IsTransientError(serial.Error())) {
            (void)levels_.TryPopBack();
            rescanLevels_ = true;
            return;
        }
    }

    if (serial) {
        entry.serial = serial.Value();
        return;
    }

    // 다시 해도 같다. 레벨의 수가 상한이면 다른 것을 내린 뒤에는 될 수 있지만, 이 레벨을 다시
    // 올려야 한다. serial이 0인 채 남겨 한 번만 알린다.
    (void)world_.With<Level>(level, [&](Level& value) noexcept {
        const StringView why = !roster.IsComplete()
                                   ? StringView("its placed actors could not all be loaded")
                               : serial.Error() == ErrorCode::AlreadyExists
                                   ? StringView("the same level is already loaded")
                                   : StringView("it cannot be reported to the server");
        Log::Error(LogNetGame,
                   "The actors placed in level {Level} do not follow the server: {Why} ({Error})",
                   value.Name(), why, ErrorCodeName(serial.Error()));
    });
}

Result<uint32> NetWorldReceiver::TryAddLevel(ObjectHandle level) noexcept {
    using Added = Result<uint32>;
    memberTypes_.Clear();
    memberStarts_.Clear();
    members_.Clear();
    const Span<const PlacedNetActor> roster = world_.PlacedNetActors(level);
    const Span<const PlacedNetPart> parts = world_.PlacedNetParts(level);
    auto done = memberStarts_.TryReserve(roster.Size());
    done = done ? members_.TryReserve(roster.Size()) : Move(done);
    for (usize member = 0; done && member < roster.Size(); ++member) {
        const PlacedNetActor& placed = roster[member];
        (void)memberStarts_.TryPushBack(static_cast<uint32>(memberTypes_.Size()));
        done = ReadNetPlacedParts(world_, types_, placed.actor,
                                  parts.Slice(placed.firstPart, placed.partCount), baseParts_);
        if (!types_.Contains(placed.type) || baseParts_.Size() + 1 > NetMaxObjectParts) {
            continue; // 서버도 등록하지 못해 끝난 것으로 보낸다
        }

        done = done ? memberTypes_.TryPushBack(placed.type) : Move(done);
        for (usize part = 0; done && part < baseParts_.Size(); ++part) {
            done = memberTypes_.TryPushBack(baseParts_[part].type);
        }
    }

    if (!done) {
        return Added::Failure(done.Error());
    }

    // 배열이 다 자란 뒤에 가리킨다.
    for (usize member = 0; member < roster.Size(); ++member) {
        const usize first = memberStarts_[member];
        const usize end =
            member + 1 < roster.Size() ? memberStarts_[member + 1] : memberTypes_.Size();
        (void)members_.TryPushBack(
            NetClientLevelMember{.parts = memberTypes_.View().Slice(first, end - first)});
    }

    const NetLevelFacts facts = ReadNetLevel(world_, level);
    auto added = Added::Failure(ErrorCode::StaleHandle);
    auto named = world_.With<Level>(level, [&](Level& value) noexcept {
        added = replication_->Levels().TryAdd(NetClientLevelDesc{.key = facts.key,
                                                                 .name = value.Name(),
                                                                 .rosterHash = facts.rosterHash,
                                                                 .members = members_.View(),
                                                                 .placed = facts.placed,
                                                                 .place = facts.place});
    });
    return named ? Move(added) : Added::Failure(named.Error());
}

Result<void> NetWorldReceiver::DescribeLevels(StringBuilderBase& out) const noexcept {
    if (auto written = replication_->Levels().Describe(out); !written) {
        return written;
    }

    if (rescanLevels_) {
        out.Append("some levels could not be read yet, for lack of memory\n");
    } else if (levels_.IsEmpty()) {
        out.Append("no level with replicated actors is loaded\n");
    }

    for (const ReceivedLevel& entry : levels_) {
        if (entry.serial == 0) {
            (void)world_.With<Level>(entry.level, [&](Level& level) noexcept {
                AppendQuoted(out.Append("level "), level.Name());
            });
            out.Append(": its actors do not follow the server (see the log)\n");
        }
    }

    return out.Status();
}

void NetWorldReceiver::WhyNotReplicated(ObjectHandle actor, StringBuilderBase& out) const noexcept {
    const auto level = world_.GetActorLevel(actor);
    if (IsReleased(actor)) {
        out.Append("the server stopped replicating it and left it here");
    } else if (!world_.IsActorPlacedInNetLevel(actor) || !level) {
        out.Append("it was created here, not by the server");
    } else if (world_.HasActorAuthority(actor)) {
        out.Append("it was saved in its level without replication");
    } else {
        const ReceivedLevel* entry = nullptr;
        for (const ReceivedLevel& known : levels_) {
            entry = known.level == level.Value() ? &known : entry;
        }

        const uint32 serial = entry != nullptr ? entry->serial : 0;
        switch (replication_->Levels().StateOf(serial)) {
        case NetClientLevelState::Unreported:
        case NetClientLevelState::Waiting:
            out.Append("its level waits for the numbers of the server (net.levels)");
            break;
        case NetClientLevelState::Closed:
            out.Append("the server unloaded its level");
            break;
        case NetClientLevelState::Bound:
            out.Append("the server does not replicate it");
            break;
        case NetClientLevelState::None:
        case NetClientLevelState::Leaving:
            out.Append("its level does not follow the server (see the log)");
            break;
        }
    }
}

void NetWorldReceiver::RemoveLevel(ObjectHandle level) noexcept {
    ReceivedLevel* entry = FindLevel(level);
    if (entry == nullptr) {
        return;
    }

    const uint32 serial = entry->serial;
    (void)levels_.TryRemoveAtSwap(static_cast<usize>(entry - levels_.Data()));
    if (serial != 0) {
        // 받은 것을 옮기는 도중이면 그 뒤에 푼다.
        replication_->Levels().Remove(serial);
    }
}

void NetWorldReceiver::RescanLevels() noexcept {
    rescanLevels_ = false; // 도는 동안 또 실패하면 다시 선다
    world_.ForEachLevel([this](ObjectHandle level) noexcept {
        if (world_.IsLevelAdoptionFinished(level)) {
            AddLevel(level);
        }
    });
}

void NetWorldReceiver::SendLevelReports(NetMessageSender& sender, bool ready) noexcept {
    if (rescanLevels_) {
        RescanLevels();
    }

    NetClientLevels& levels = replication_->Levels();
    levels.SendReports(sender, ready && !rescanLevels_);
    for (uint32 serial = levels.TakeReload(); serial != 0; serial = levels.TakeReload()) {
        const ReceivedLevel* entry = FindLevel(serial);
        if (entry == nullptr) {
            continue;
        }

        auto requested = world_.RequestLevelReload(entry->level);
        if (!requested && !IsGoneError(requested.Error())) {
            (void)world_.With<Level>(entry->level, [&](Level& value) noexcept {
                Log::Error(LogNetGame,
                           "The server loaded level {Level} again, but nothing here can reload it "
                           "({Error}). Its replicated actors no longer change",
                           value.Name(), ErrorCodeName(requested.Error()));
            });
        }
    }
}

void NetWorldReceiver::ReleaseMembers() noexcept {
    usize left = 0;
    for (const ReceivedLevel& entry : levels_) {
        left += entry.unreleased.Size();
    }

    // 놓는 통지를 받은 코드가 레벨을 내릴 수 있으므로 하나마다 다시 찾는다.
    for (; left > 0; --left) {
        ObjectHandle actor;
        for (ReceivedLevel& entry : levels_) {
            if (!entry.unreleased.IsEmpty()) {
                actor = entry.unreleased[0];
                (void)entry.unreleased.TryRemoveAt(0);
                break;
            }
        }

        if (!actor.IsNull()) {
            Release(actor); // 또 못 하면 맨 뒤에 다시 적는다
        }
    }
}

bool NetWorldReceiver::IsInLeavingLevel(ObjectHandle actor) const noexcept {
    const auto level = world_.GetActorLevel(actor);
    const auto leaving =
        level ? world_.IsLevelPendingDestroy(level.Value()) : Result<bool>::Failure(level.Error());
    return leaving && leaving.Value();
}

ObjectHandle NetWorldReceiver::FindPlaced(const NetPlacedObject& placed) const noexcept {
    const ReceivedLevel* entry = FindLevel(placed.level);
    if (entry == nullptr) {
        return {};
    }

    ObjectHandle actor;
    if (placed.member == NetPlacedObject::NotInRoster) {
        actor = world_.FindActorByEntityId(placed.entity);
    } else if (const auto roster = world_.PlacedNetActors(entry->level);
               placed.member < roster.Size()) {
        actor = roster[placed.member].actor;
    }

    const auto level = world_.GetActorLevel(actor);
    const bool here = level && level.Value() == entry->level &&
                      world_.IsActorPlacedInNetLevel(actor) && !world_.IsPendingDestroy(actor);
    return here ? actor : ObjectHandle{};
}

Result<void> NetWorldReceiver::Bind(NetObjectId id, const NetPlacedObject& placed, uint64 partsHash,
                                    Span<ObjectHandle> parts) noexcept {
    using Bound = Result<void>;
    const auto fail = [](ErrorCode error) noexcept {
        return Bound::Failure(IsGoneError(error) ? ErrorCode::NotFound : error);
    };
    const ObjectHandle actor = FindPlaced(placed);
    if (actor.IsNull()) {
        return fail(ErrorCode::NotFound);
    }

    // 놓기를 마치지 못한 것은 다시 받으면 된다.
    if (const Received* known = received_.Find(actor); known != nullptr && !known->releasing) {
        return fail(ErrorCode::AlreadyExists);
    }

    auto type = world_.Objects().AcquireType(world_.Access(), actor);
    if (!type) {
        return fail(type.Error());
    }

    if (auto read =
            ReadNetPlacedParts(world_, types_, actor, world_.SavedNetParts(actor), baseParts_);
        !read) {
        return read;
    }

    const bool sameParts = placed.member != NetPlacedObject::NotInRoster ||
                           HashNetPlacedParts(world_, actor, type.Value().Id()) == partsHash;
    if (!sameParts || baseParts_.Size() + 1 != parts.Size()) {
        Log::Error(LogNetGame,
                   "{Type} was saved with {Local} replicated parts here and {Remote} on the "
                   "server; the level content differs",
                   NetTypeName(type.Value()), baseParts_.Size() + 1, parts.Size());
        return fail(ErrorCode::TypeMismatch);
    }

    auto transform = world_.NewNetObject(actor, ObjectTypeIdOf<NetTransform>());
    if (!transform) {
        return fail(transform.Error());
    }

    baseParts_[0].object = transform.Value();
    Received entry;
    entry.id = id;
    entry.transform = transform.Value();
    entry.baseParts = static_cast<uint32>(parts.Size());
    entry.bound = true;
    entry.settlesParts = true;
    if (auto added = received_.InsertOrAssign(actor, entry); !added) {
        (void)world_.DropNetObject(actor, transform.Value());
        return Bound::Failure(added.Error());
    }

    // 여기서부터 실패하지 않는다. 서버가 옮기는 것으로 바꾸는 일은 통지가 있어 첫 자리를 쓸 때
    // 한다(Place, Hold).
    for (ReceivedLevel& level : levels_) {
        if (const usize at = level.unreleased.Find(actor); at != Array<ObjectHandle>::NotFound) {
            (void)level.unreleased.TryRemoveAtSwap(at);
        }
    }

    (void)world_.MarkActorReceived(actor); // 실행 중에 복제를 켠 것은 이쪽의 것이었다
    (void)world_.ReclaimReceivedActor(actor);
    for (const PlacedNetPart& part : world_.SavedNetParts(actor)) {
        (void)world_.SetComponentReceived(part.component, true); // 이미 없으면 할 일이 없다
    }

    if (untouched_) {
        untouched_->OnBound(actor, placed.asSaved);
    }

    parts[0] = actor;
    for (usize index = 0; index < baseParts_.Size(); ++index) {
        parts[index + 1] = baseParts_[index].object;
    }

    return Bound::Success();
}

void NetWorldReceiver::Unbind(NetObjectId id, ObjectHandle root) noexcept {
    const Received* entry = received_.Find(root);
    if (entry == nullptr || entry->id != id) {
        return;
    }

    (void)FinishTrack(root); // 레벨이 내려갈 때까지 남는다

    world_.DropActorEntityLinks(root, &KeepsEntityLink, this);
    // 복제 계층이 둔 객체만 놓는다. 서버가 만든 나머지는 레벨과 함께 없어질 때까지 그대로 둔다.
    const usize count = replication_->PartCount(id);
    for (usize part = entry->baseParts; part < count; ++part) {
        const NetStateRef ref = replication_->StateOf(id, part);
        const ObjectHandle object =
            ref.IsValid() ? replication_->Store().Object(ref) : ObjectHandle{};
        if (world_.With<NetComponentState>(object, [](NetComponentState&) noexcept {})) {
            (void)world_.DropNetObject(root, object);
        }
    }

    (void)world_.DropNetObject(root, entry->transform);
    (void)received_.Erase(root);
}

void NetWorldReceiver::SettleSavedParts(NetObjectId id, ObjectHandle root) noexcept {
    Received* entry = received_.Find(root);
    if (entry == nullptr || !entry->settlesParts) {
        return;
    }

    entry->settlesParts = false;
    const auto isReceived = [&](ObjectHandle component) noexcept {
        const usize count = replication_->PartCount(id);
        for (usize part = 1; part < count; ++part) {
            ReceivedPart received;
            if (ReadPart(id, root, part, received) && received.component == component) {
                return true;
            }
        }

        return false;
    };
    // 푸는 통지를 받은 코드가 명단을 옮길 수 있으므로 번호로 돈다.
    for (usize index = 0; index < world_.SavedNetParts(root).Size(); ++index) {
        const PlacedNetPart part = world_.SavedNetParts(root)[index];
        const bool isPart = part.ownFields && types_.Contains(part.type);
        if (!isPart && world_.IsComponentReceived(part.component) && !isReceived(part.component)) {
            (void)world_.SetComponentReceived(part.component, false);
            (void)world_.SetComponentMovedByServer(part.component, false);
        }
    }
}

} // namespace rocks::net
