#include "NetClientReferences.h"
#include "NetCorruptRead.h"
#include "NetLevelWire.h"
#include "NetReplicationLog.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Containers/InlineArray.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientLevels.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetReplicationStats.h>

namespace rocks::net {
namespace {

// 한 단계에 이만큼까지만 기다린 것으로 친다. 디버거에 멈춘 시간을 세지 않는다.
constexpr uint64 MaxStepNs = 250'000'000;
constexpr uint64 WaitLimitNs = 5'000'000'000;
constexpr uint32 WaitLimitSeconds = 5;

} // namespace

NetClientLevels::NetClientLevels(NetClientReplication& owner) noexcept
    : owner_(&owner), levels_(NetAllocator()), runs_(NetAllocator()), ends_(NetAllocator()),
      asSaved_(NetAllocator()), message_(NetAllocator()) {
}

NetClientLevels::~NetClientLevels() = default;

NetClientLevels::Level* NetClientLevels::Find(uint32 serial) const noexcept {
    usize first = 0;
    usize last = levels_.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (levels_[middle]->serial < serial) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first < levels_.Size() && levels_[first]->serial == serial ? levels_[first].Get()
                                                                      : nullptr;
}

NetClientLevelState NetClientLevels::StateOf(uint32 serial) const noexcept {
    const Level* level = Find(serial);
    if (level == nullptr) {
        return NetClientLevelState::None;
    }

    return level->IsGone()    ? NetClientLevelState::Leaving
           : level->closed    ? NetClientLevelState::Closed
           : !level->reported ? NetClientLevelState::Unreported
           : level->complete  ? NetClientLevelState::Bound
                              : NetClientLevelState::Waiting;
}

Result<uint32> NetClientLevels::TryAdd(const NetClientLevelDesc& desc) noexcept {
    using Added = Result<uint32>;
    if (desc.key == Guid{} || desc.members.Size() > NetObjectId::MaxIndex) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    usize loaded = 0;
    for (const UniquePtr<Level>& level : levels_) {
        if (!level->IsGone()) {
            ++loaded;
            if (level->key == desc.key) {
                return Added::Failure(ErrorCode::AlreadyExists);
            }
        }
    }

    if (loaded >= NetMaxLoadedLevels) {
        return Added::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = UniquePtr<Level>::TryMake(NetAllocator(), NetAllocator());
    if (!made) {
        return Added::Failure(made.Error());
    }

    Level& level = *made.Value();
    auto done = level.name.TryAssign(desc.name);
    done = done ? level.firstSchema.TryReserve(desc.members.Size() + 1) : Move(done);
    // 받은 번호를 적을 자리다.
    done = done ? level.bound.TryReserve(desc.members.Size()) : Move(done);
    for (const NetClientLevelMember& member : desc.members) {
        if (member.parts.Size() > NetMaxObjectParts) {
            return Added::Failure(ErrorCode::InvalidArgument);
        }

        if (done) {
            (void)level.firstSchema.TryPushBack(static_cast<uint32>(level.schemas.Size()));
        }

        for (usize part = 0; done && part < member.parts.Size(); ++part) {
            const uint32 schema = owner_->table_->Find(member.parts[part]);
            done = schema == NetSchemaTable::NotFound ? Result<void>::Failure(ErrorCode::NotFound)
                                                      : level.schemas.TryPushBack(schema);
        }
    }

    done = done ? levels_.TryEnsureCapacity(levels_.Size() + 1) : Move(done);
    if (!done) {
        return Added::Failure(done.Error());
    }

    (void)level.firstSchema.TryPushBack(static_cast<uint32>(level.schemas.Size()));
    level.key = desc.key;
    level.rosterHash = desc.rosterHash;
    level.placed = desc.placed;
    level.place = desc.place;
    level.complete = desc.members.IsEmpty(); // 받을 번호가 없다
    level.serial = ++lastSerial_;
    (void)levels_.TryPushBack(Move(made.Value()));
    return Added::Success(lastSerial_);
}

void NetClientLevels::Remove(uint32 serial) noexcept {
    Level* level = Find(serial);
    if (level == nullptr || level->IsGone()) {
        return;
    }

    level->removing = true;
    anyRemoving_ = true;
    if (!owner_->working_) {
        const NetClientReplication::Working working(*owner_); // 끝날 때 정리한다
    }
}

void NetClientLevels::FinishRemovals() noexcept {
    while (anyRemoving_) {
        anyRemoving_ = false;
        // 놓는 값의 소멸자가 레벨을 더할 수 있다.
        for (usize at = 0; at < levels_.Size(); ++at) {
            if (levels_[at]->removing) {
                Finish(*levels_[at]);
            }
        }

        EraseFinished();
    }
}

// 권한 쪽이 닫을 때까지 이 번호의 레코드가 올 수 있다. 타입만 남기고 객체를 버린다.
void NetClientLevels::Finish(Level& level) noexcept {
    level.removing = false;
    level.removed = true;
    for (const uint32 index : level.bound) {
        NetClientReplication::Slot* slot = owner_->FindSlot(index);
        if (slot != nullptr && slot->level == level.serial) {
            // 떼어 내거나 없애라는 것을 이미 받았으면 권한 쪽이 그 번호를 다시 쓸 수 있다. 없앨
            // 것도 레벨과 함께 없어진다.
            owner_->Loosen(index, *slot, !slot->detaching && !slot->doomed);
        }
    }
}

// 두 쪽이 다 내린 것이다. 하나만 보고 지우면 뒤에 오는 것을 알아볼 수 없다.
void NetClientLevels::EraseFinished() noexcept {
    usize kept = 0;
    for (usize at = 0; at < levels_.Size(); ++at) {
        const Level& level = *levels_[at];
        if (level.removed && (!level.reported || (level.closed && level.unloadReported))) {
            continue;
        }

        if (kept != at) {
            levels_[kept] = Move(levels_[at]);
        }

        ++kept;
    }

    (void)levels_.TryResize(kept); // 줄이기는 실패하지 않는다
}

void NetClientLevels::Clear() noexcept {
    levels_.Clear();
    lastSerial_ = 0;
    readySent_ = false;
    anyRemoving_ = false;
}

uint32 NetClientLevels::TakeReload() noexcept {
    for (const UniquePtr<Level>& level : levels_) {
        if (level->reloadWanted) {
            level->reloadWanted = false;
            if (!level->IsGone()) {
                return level->serial;
            }
        }
    }

    return 0;
}

void NetClientLevels::SendReports(NetMessageSender& sender, bool settled) noexcept {
    const NetClientReplication::Working working(*owner_);
    if (owner_->failure_ != ErrorCode::None) {
        return;
    }

    // 알릴 것을 보낼 순서로 준다. 거짓을 받으면 멈춘다.
    const auto visit = [this](auto&& take) noexcept {
        for (const bool loaded : {false, true}) {
            for (const UniquePtr<Level>& level : levels_) {
                const bool wanted =
                    loaded ? !level->removed && !level->reported
                           : level->removed && level->reported && !level->unloadReported;
                if (wanted && !take(*level, loaded)) {
                    return false;
                }
            }
        }

        return true;
    };
    for (bool all = false; !all;) {
        const bool any = !visit([](Level&, bool) noexcept { return false; });
        if ((!any && (readySent_ || !settled)) || !message_.TryResize(NetMaxLevelMessageBytes)) {
            return;
        }

        const usize room = sender.MessageRoom().now;
        NetBitWriter writer(
            Span<uint8>(message_.Data(), room < message_.Size() ? room : message_.Size()));
        WriteLevelHeader(writer, NetLevelReportMessageKind, owner_->worldEpoch_);
        const usize readyAt = writer.BitPosition();
        writer.WriteBool(false);
        const usize countAt = writer.BitPosition();
        writer.WriteBits(0, NetLevelItemCountBits);
        if (writer.HasOverflowed()) {
            return; // 자리가 나면 다시 한다
        }

        uint32 count = 0;
        all = visit([&](Level& level, bool loaded) noexcept {
            const NetBitMark mark = writer.Mark();
            WriteLevelReportItem(writer, NetLevelReportItem{.serial = level.serial,
                                                            .loaded = loaded,
                                                            .key = level.key,
                                                            .memberCount = level.MemberCount(),
                                                            .rosterHash = level.rosterHash,
                                                            .placed = level.placed,
                                                            .place = level.place});
            if (writer.HasOverflowed()) {
                writer.RollBack(mark);
                return false;
            }

            ++count;
            return count < NumericLimits<uint16>::Max();
        });
        const bool ready = all && settled && !readySent_;
        if (count == 0 && !ready) {
            return;
        }

        writer.PatchBits(readyAt, ready ? 1 : 0, 1);
        writer.PatchBits(countAt, count, NetLevelItemCountBits);
        writer.AlignToByte();
        if (!sender.TrySendMessage(writer.View(), {})) {
            return;
        }

        readySent_ = readySent_ || ready;
        (void)visit([&](Level& level, bool loaded) noexcept {
            if (count == 0) {
                return false;
            }

            --count;
            (loaded ? level.reported : level.unloadReported) = true;
            level.waitedNs = 0;
            return true;
        });
        EraseFinished();
    }
}

void NetClientLevels::NoteWaits(uint64 nowNs) noexcept {
    const uint64 passed = seenNs_ == 0 || nowNs < seenNs_ ? 0 : nowNs - seenNs_;
    const uint64 step = passed < MaxStepNs ? passed : MaxStepNs;
    seenNs_ = nowNs;
    for (const UniquePtr<Level>& level : levels_) {
        const bool waits = level->reported && !level->complete && !level->closed;
        bool& told = level->closed ? level->closeTold : level->waitTold;
        if (level->IsGone() || told || (!waits && !level->closed)) {
            continue;
        }

        level->waitedNs += step;
        if (level->waitedNs < WaitLimitNs) {
            continue;
        }

        told = true;
        if (level->closed) {
            Log::Warning(LogNetRepl,
                         "The server unloaded level {Name} {Seconds} seconds ago and it is still "
                         "loaded here. Its replicated actors no longer change",
                         level->name.View(), WaitLimitSeconds);
        } else {
            Log::Warning(LogNetRepl,
                         "The server has not sent the numbers of the {Count} replicated actors "
                         "placed in level {Name} for {Seconds} seconds. The server may not have "
                         "loaded the level, may have no object numbers left, or may have refused "
                         "it. See net.levels on the server",
                         level->MemberCount(), level->name.View(), WaitLimitSeconds);
        }
    }
}

Result<void> NetClientLevels::Read(uint8 kind, NetBitReader& reader,
                                   const NetValueContext& context) noexcept {
    const uint8 epoch = ReadLevelEpoch(reader);
    const auto serial = static_cast<uint32>(reader.ReadBits(NetLevelSerialBits));
    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    if (epoch != (owner_->worldEpoch_ & NetWorldEpochMask)) {
        if (context.stats != nullptr) {
            context.stats->Add(StatReplEpochSkipped);
        }

        return Result<void>::Success();
    }

    Level* level = Find(serial);
    if (kind == NetLevelReloadMessageKind) {
        // 그사이 내렸으면 기록이 이미 없을 수 있다.
        if (!FinishLevelMessage(reader) || serial == 0 || serial > lastSerial_ ||
            (level != nullptr && !level->closed)) {
            return Corrupt(reader);
        }

        if (level != nullptr) {
            level->reloadWanted = true;
            level->reloadAsked = true;
        }

        return Result<void>::Success();
    }

    if (level == nullptr || !level->reported || level->closed) {
        return Corrupt(reader);
    }

    if (kind == NetLevelBlockMessageKind) {
        return ReadBlock(*level, reader, context);
    }

    return FinishLevelMessage(reader) ? ReadClosed(*level, context) : Corrupt(reader);
}

Result<void> NetClientLevels::ReadClosed(Level& level, const NetValueContext& context) noexcept {
    // 떼어 내라는 것을 이미 받은 객체는 이쪽의 것이 된다. 멈추지 않는다.
    const auto choose = [&]() noexcept {
        bool any = false;
        for (const uint32 index : owner_->queue_) {
            NetClientReplication::Slot& slot = *owner_->FindSlot(index);
            slot.forced = slot.detaching && slot.level == level.serial && !level.IsGone();
            // 없앨 것의 RPC도 레벨이 있는 동안 돈다.
            any = any || slot.forced || (slot.doomed && slot.level == level.serial);
        }

        return any;
    };
    // 이쪽 레벨이 그대로면 객체도 남는다. 기다리던 값을 쓰고 놓는다.
    bool waited = false;
    for (const uint32 index : level.bound) {
        const NetClientReplication::Slot* slot = owner_->SlotAt(index);
        if (slot != nullptr && slot->level == level.serial && !level.IsGone()) {
            waited |= owner_->FinishTimed(index, *slot);
        }
    }

    if (choose() || waited) {
        // 앞에서 쓰지 못한 마지막 값을 한 번 더 쓴다. 놓을 것이 아직 만들지 못한 부모를 기다릴 수
        // 있으므로 모두 적용한다. 게임 코드가 돌므로 다시 고른다.
        owner_->ApplyGroup(NetClientReplication::Reach::All, context);
        if (choose()) {
            owner_->ForceRelease(context);
        }
    }

    level.closed = true;
    level.waitedNs = 0;
    for (const uint32 index : level.bound) {
        auto* slot = const_cast<NetClientReplication::Slot*>(owner_->SlotAt(index));
        if (slot == nullptr || slot->level != level.serial) {
            continue;
        }

        if (slot->kept) {
            slot->level = 0;
        } else if (slot->stale) {
            owner_->ResetSlot(index, *slot);
        } else if (slot->doomed) {
            owner_->EndDoomed(index, *slot);
        } else {
            owner_->Loosen(index, *slot, false);
        }
    }

    owner_->TellRemovals();
    level.bound.Empty();
    EraseFinished();
    return Result<void>::Success();
}

Result<void> NetClientLevels::ReadBlock(Level& level, NetBitReader& reader,
                                        const NetValueContext& context) noexcept {
    const bool late = reader.ReadBool();
    const bool last = reader.ReadBool();
    if (reader.HasFailed() || late != level.complete || (late && !last)) {
        return Corrupt(reader); // 명단이 먼저이고 한 번만 온다
    }

    return late ? ReadLate(level, reader, context) : ReadRoster(level, reader, last, context);
}

Result<void> NetClientLevels::ReadRoster(Level& level, NetBitReader& reader, bool last,
                                         const NetValueContext& context) noexcept {
    const uint32 left = level.MemberCount() - level.nextMember;
    const auto read = ReadLevelRuns(reader, owner_->maxObjects_, left, runs_);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const uint32 count = read.Value();
    ends_.Clear();
    if (auto sized = ends_.TryResize(count); !sized) {
        return sized;
    }

    if (reader.ReadBool()) {
        for (NetMemberEnd& end : ends_) {
            const bool ended = reader.ReadBool();
            const bool detached = ended && reader.ReadBool();
            end = detached ? NetMemberEnd::Detached
                  : ended  ? NetMemberEnd::Destroyed
                           : NetMemberEnd::None;
        }
    }

    if (auto sized = asSaved_.TryResize(count); !sized) {
        return sized;
    }

    const bool allSaved = reader.ReadBool();
    for (usize at = 0; at < count; ++at) {
        asSaved_[at] = ends_[at] == NetMemberEnd::None && (allSaved || reader.ReadBool());
    }

    if (!FinishLevelMessage(reader) || count == 0 || last != (count == left)) {
        return Corrupt(reader);
    }

    if (auto ready = PrepareSlots(level, nullptr, context); !ready) {
        return ready;
    }

    // 메모리가 모자라면 이 메시지에서 이은 것을 모두 푼다. 같은 메시지가 다시 온다.
    const auto visit = [&](auto&& each) noexcept {
        uint32 at = 0;
        for (const NetLevelRun& run : runs_) {
            for (uint32 offset = 0; offset < run.length; ++offset, ++at) {
                if (!each(NetObjectId(run.first + offset, run.generation), at)) {
                    return;
                }
            }
        }
    };
    auto bound = Result<void>::Success();
    uint32 failedAt = count;
    visit([&](NetObjectId id, uint32 at) noexcept {
        if (ends_[at] != NetMemberEnd::None) {
            return true;
        }

        const uint32 member = level.nextMember + at;
        const uint32 first = level.firstSchema[member];
        const uint32 end = level.firstSchema[member + 1];
        bound = TryBind(level, Binding{.id = id,
                                       .placed = NetPlacedObject{.level = level.serial,
                                                                 .member = member,
                                                                 .asSaved = asSaved_[at]},
                                       .schemas = Span<const uint32>(level.schemas.Data() + first,
                                                                     end - first)});
        failedAt = bound ? failedAt : at;
        return static_cast<bool>(bound);
    });
    if (!bound) {
        visit([&](NetObjectId id, uint32 at) noexcept {
            if (at < failedAt && ends_[at] == NetMemberEnd::None) {
                Undo(id.Index());
            }

            return at < failedAt;
        });
        return bound;
    }

    const uint32 first = level.nextMember;
    level.nextMember += count;
    level.complete = last;
    visit([&](NetObjectId id, uint32 at) noexcept {
        if (ends_[at] == NetMemberEnd::None) {
            (void)level.bound.TryPushBack(id.Index());
        }

        return true;
    });
    // 여기서부터 게임 코드가 돈다.
    for (uint32 at = 0; at < count; ++at) {
        Tell(level, NetPlacedObject{.level = level.serial, .member = first + at}, ends_[at],
             context);
    }

    return Result<void>::Success();
}

Result<void> NetClientLevels::ReadLate(Level& level, NetBitReader& reader,
                                       const NetValueContext& context) noexcept {
    const auto read = ReadLevelRuns(reader, owner_->maxObjects_, 1, runs_);
    if (!read) {
        return Result<void>::Failure(read.Error());
    }

    const bool alive = read.Value() != 0;
    const NetPlacedObject placed{.level = level.serial, .entity = ReadGuid(reader)};
    Binding binding{.placed = placed};
    InlineArray<uint32, NetMaxObjectParts> schemas;
    const NetSchemaTable& table = *owner_->table_;
    if (alive && table.Count() != 0 && !reader.HasFailed()) {
        binding.id = NetObjectId(runs_[0].first, runs_[0].generation);
        binding.partsHash = reader.ReadBits(NetLevelHashBits);
        const auto parts = static_cast<uint32>(reader.ReadBounded(NetMaxObjectParts - 1)) + 1;
        for (uint32 part = 0; part < parts; ++part) {
            schemas.PushBack(static_cast<uint32>(reader.ReadBounded(table.Count() - 1)));
        }
    }

    if (!FinishLevelMessage(reader) || placed.entity == Guid{} || (alive && schemas.IsEmpty())) {
        return Corrupt(reader);
    }

    // 이 객체가 아직 앞의 번호로 놓는 중이면 그것을 먼저 끝낸다. 늦은 놓기가 새로 이은 것을 놓지
    // 않게 한다.
    if (auto ready = PrepareSlots(level, &placed, context); !ready) {
        return ready;
    }

    if (!alive && IsBound(level, placed)) {
        return Corrupt(reader); // 앞 번호의 끝이 먼저 와야 한다
    }

    if (!alive) {
        Tell(level, placed, NetMemberEnd::Destroyed, context);
        return Result<void>::Success();
    }

    if (auto grown = TryGrowBound(level); !grown) {
        return grown;
    }

    binding.schemas = Span<const uint32>(schemas.Data(), schemas.Size());
    if (auto bound = TryBind(level, binding); !bound) {
        return bound;
    }

    (void)level.bound.TryPushBack(binding.id.Index());
    return Result<void>::Success();
}

bool NetClientLevels::IsBound(const Level& level, const NetPlacedObject& placed) const noexcept {
    const ObjectHandle root = level.IsGone() ? ObjectHandle{} : owner_->host_->FindPlaced(placed);
    for (const uint32 index : level.bound) {
        const NetClientReplication::Slot* slot = owner_->FindSlot(index);
        if (!root.IsNull() && slot != nullptr && slot->level == level.serial &&
            owner_->store_.Object(slot->parts[0].ref) == root) {
            return true;
        }
    }

    return false;
}

// 켜고 끄기를 되풀이하면 옛 자리가 쌓인다. 늘리기 전에 걷어 낸다.
Result<void> NetClientLevels::TryGrowBound(Level& level) noexcept {
    if (level.bound.Size() == level.bound.Capacity()) {
        usize kept = 0;
        for (const uint32 index : level.bound) {
            const NetClientReplication::Slot* slot = owner_->SlotAt(index);
            if (slot != nullptr && slot->level == level.serial && !slot->kept) {
                level.bound[kept++] = index;
            }
        }

        (void)level.bound.TryResize(kept);
    }

    return level.bound.TryEnsureCapacity(level.bound.Size() + 1);
}

Result<void> NetClientLevels::PrepareSlots(const Level& level, const NetPlacedObject* late,
                                           const NetValueContext& context) noexcept {
    uint32 count = 0;
    bool apply = false;
    for (const NetLevelRun& run : runs_) {
        for (uint32 index = run.first; index < run.first + run.length; ++index, ++count) {
            auto place = owner_->TrySlot(index);
            if (!place) {
                return Result<void>::Failure(place.Error());
            }

            NetClientReplication::Slot& slot = *place.Value();
            const bool free = slot.parts.IsEmpty() || slot.kept || slot.detaching || slot.doomed;
            if (!free || slot.claimedIn == owner_->frame_) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            slot.claimedIn = owner_->frame_;
            apply = owner_->MustApplyBeforeReuse(slot) || slot.doomed || apply;
        }
    }

    const ObjectHandle root =
        late != nullptr && !level.IsGone() ? owner_->host_->FindPlaced(*late) : ObjectHandle{};
    // 번호를 비우거나 이 객체를 놓아야 하는 것이다.
    const auto blocks = [&](const NetClientReplication::Slot& slot) noexcept {
        return (slot.detaching || slot.doomed) &&
               (slot.claimedIn == owner_->frame_ ||
                (!root.IsNull() && owner_->store_.Object(slot.parts[0].ref) == root));
    };
    for (const uint32 index : owner_->queue_) {
        apply = apply || blocks(*owner_->FindSlot(index));
    }

    if (apply) {
        owner_->ApplyGroup(NetClientReplication::Reach::All, context);
        bool forced = false;
        for (usize entry = 0; entry < owner_->queue_.Size();) {
            const uint32 index = owner_->queue_[entry];
            NetClientReplication::Slot& slot = *owner_->FindSlot(index);
            if (slot.doomed && blocks(slot)) {
                owner_->EndDoomed(index, slot); // queue_에서도 빠진다
                continue;
            }

            slot.forced = blocks(slot);
            forced = forced || slot.forced;
            ++entry;
        }

        owner_->TellRemovals();

        if (forced) {
            owner_->ForceRelease(context); // 그래도 남으면 지금 값으로 놓는다
        }
    }

    // 이 뒤에 필드를 다시 쓰게 하는 일은 실패하지 않는다.
    const usize live = owner_->liveCount_ + count;
    if (auto reserved = owner_->queue_.TryEnsureCapacity(live); !reserved) {
        return reserved;
    }

    return owner_->candidates_.TryEnsureCapacity(live);
}

// 번호 하나를 객체에 잇는다. 이쪽에 없는 객체면 번호만 외운다. 실패하면 자리는 비어 있다.
Result<void> NetClientLevels::TryBind(Level& level, const Binding& binding) noexcept {
    using Part = NetClientReplication::Part;
    const uint32 index = binding.id.Index();
    NetClientReplication::Slot& slot = *owner_->TrySlot(index).Value(); // PrepareSlots가 잡았다
    owner_->ResetSlot(index, slot);
    if (binding.schemas.IsEmpty()) {
        Log::Error(LogNetRepl,
                   "The server replicates actor {Member} of level {Name}, which cannot be "
                   "replicated here",
                   binding.placed.member, level.name.View());
        owner_->typeMismatch_ = true;
        return Result<void>::Success();
    }

    if (auto reserved = slot.parts.TryReserve(binding.schemas.Size()); !reserved) {
        return reserved;
    }

    InlineArray<ObjectHandle, NetMaxObjectParts> parts;
    for (const uint32 schema : binding.schemas) {
        const SharedPtr<const NetTypeSchema>& type = owner_->table_->At(schema);
        auto ref = owner_->store_.Add(type, ObjectHandle{});
        if (!ref) {
            owner_->ResetSlot(index, slot);
            return Result<void>::Failure(ref.Error());
        }

        if (!parts.IsEmpty() && slot.placement == 0 && owner_->placementType_ != TypeId{} &&
            type->Type().Id() == owner_->placementType_) {
            slot.placement = static_cast<uint16>(parts.Size());
        }

        (void)slot.parts.TryPushBack(Part{.ref = ref.Value(), .received = true});
        parts.PushBack(ObjectHandle{});
    }

    slot.generation = binding.id.Generation();
    slot.baseParts = static_cast<uint16>(slot.parts.Size());
    slot.level = level.serial;
    auto bound = level.IsGone()
                     ? Result<void>::Failure(ErrorCode::NotFound)
                     : owner_->host_->Bind(binding.id, binding.placed, binding.partsHash,
                                           Span<ObjectHandle>(parts.Data(), parts.Size()));
    if (bound) {
        ROCKS_ASSERT(!parts[0].IsNull());
        for (usize part = 0; bound && part < parts.Size(); ++part) {
            if (!parts[part].IsNull()) {
                bound = owner_->CheckMade(slot.parts[part], parts[part]);
            }
        }

        if (!bound) {
            owner_->host_->Unbind(binding.id, parts[0]);
        }
    }

    if (!bound && IsTransient(bound.Error())) {
        owner_->ResetSlot(index, slot);
        return Result<void>::Failure(ErrorCode::OutOfMemory); // 같은 메시지가 다시 온다
    }

    if (!bound && bound.Error() == ErrorCode::AlreadyExists) {
        owner_->ResetSlot(index, slot);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!bound) {
        slot.stale = true;
        slot.placement = 0;
        ReportUnbound(level, binding, bound.Error());
        return Result<void>::Success();
    }

    slot.spawned = true;
    slot.finished = true;
    ++owner_->liveCount_;
    owner_->NoteStep("bound", binding.id, NetClientReplication::WholeObject, level.name.View());
    for (usize number = 0; number < parts.Size(); ++number) {
        Part& part = slot.parts[number];
        if (parts[number].IsNull()) {
            part.discarded = true; // 게임이 이미 없앴다
            continue;
        }

        owner_->SetMade(index, part.ref, parts[number]);
        part.made = true;
        part.finished = true;
        owner_->WatchPart(slot, part);
        // 이 객체를 기다리던 참조다.
        owner_->RewriteUsers(
            NetObjectReference{.object = binding.id, .part = static_cast<uint32>(number)});
    }

    return Result<void>::Success();
}

void NetClientLevels::ReportUnbound(Level& level, const Binding& binding,
                                    ErrorCode error) noexcept {
    if (level.IsGone()) {
        return;
    }

    const StringView type = owner_->table_->At(binding.schemas[0])->Schema().Name();
    if (error != ErrorCode::NotFound) {
        Log::Error(LogNetRepl,
                   "Object {Index} of {Type}, placed in level {Name}, is not the same here as on "
                   "the server: {Error}",
                   binding.id.Index(), type, level.name.View(), ErrorCodeName(error));
        owner_->typeMismatch_ = owner_->typeMismatch_ || error == ErrorCode::TypeMismatch;
        return;
    }

    if (!level.missingTold) {
        level.missingTold = true;
        Log::Warning(LogNetRepl,
                     "Object {Index} of {Type}, placed in level {Name}, was already destroyed "
                     "here. What the server sends for it is dropped. Other objects of the level "
                     "are not reported",
                     binding.id.Index(), type, level.name.View());
    }
}

void NetClientLevels::Undo(uint32 index) noexcept {
    auto& slot = *const_cast<NetClientReplication::Slot*>(owner_->SlotAt(index));
    if (slot.stale) {
        owner_->ResetSlot(index, slot);
    } else if (!slot.parts.IsEmpty()) {
        owner_->Loosen(index, slot, false);
    }
}

// 번호를 받기 전에 끝난 객체다.
void NetClientLevels::Tell(const Level& level, const NetPlacedObject& placed, NetMemberEnd end,
                           const NetValueContext& context) noexcept {
    if (end == NetMemberEnd::None || level.IsGone()) {
        return;
    }

    const ObjectHandle root = owner_->host_->FindPlaced(placed);
    if (root.IsNull()) {
        return;
    }

    ++owner_->progress_;
    if (end == NetMemberEnd::Detached) {
        owner_->host_->Detach(NetObjectId{}, root, false);
    } else {
        owner_->host_->Destroy(NetObjectId{}, root, NetDestroyReason::Destroyed);
    }

    if (context.stats != nullptr) {
        context.stats->Add(end == NetMemberEnd::Detached ? StatReplDetached : StatReplDestroyed);
    }
}

} // namespace rocks::net
