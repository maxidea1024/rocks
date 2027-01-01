#include "NetReplicationLog.h"

#include <Core/Algorithms.h>
#include <Core/Assert.h>
#include <Core/Move.h>
#include <NetBase/NetMemory.h>
#include <NetBase/NetTime.h>
#include <NetReplication/NetLevelRoster.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetServerLevels.h>

// 레벨의 등록과 번호를 다룬다. 연결과 주고받는 메시지는 NetServerLevelMessages.cpp에 있다.
namespace rocks::net {

NetServerLevels::NetServerLevels(NetServerReplication& owner) noexcept
    : owner_(&owner), levels_(NetAllocator()), byKey_(NetAllocator()), peers_(NetAllocator()),
      message_(NetAllocator()), runs_(NetAllocator()) {
}

NetServerLevels::~NetServerLevels() = default;

NetServerLevels::Level* NetServerLevels::LevelOf(NetServerLevelId id) const noexcept {
    if (id.IsNull() || id.number > levels_.Size()) {
        return nullptr;
    }

    Level* level = levels_[id.number - 1].Get();
    return level != nullptr && level->serial == id.serial && !level->removed ? level : nullptr;
}

NetServerLevels::Peer* NetServerLevels::PeerOf(uint32 connection) const noexcept {
    return connection != 0 && connection <= peers_.Size() ? peers_[connection - 1].Get() : nullptr;
}

NetServerLevels::Entry* NetServerLevels::FindEntry(Peer& peer, uint32 serial) noexcept {
    usize first = 0;
    usize last = peer.entries.Size();
    while (first < last) {
        const usize middle = first + (last - first) / 2;
        if (peer.entries[middle].serial < serial) {
            first = middle + 1;
        } else {
            last = middle;
        }
    }

    return first < peer.entries.Size() && peer.entries[first].serial == serial &&
                   !peer.entries[first].finished
               ? &peer.entries[first]
               : nullptr;
}

void NetServerLevels::EraseEntry(Peer& peer, Entry& entry) noexcept {
    entry.finished = true;
    entry.dirty = false;
    // 하나씩 당기면 상대가 앞에서부터 내리는 레벨 수의 제곱만큼 옮긴다.
    if (++peer.finishedCount * 2 < peer.entries.Size()) {
        return;
    }

    usize kept = 0;
    for (usize at = 0; at < peer.entries.Size(); ++at) {
        if (!peer.entries[at].finished) {
            if (kept != at) {
                peer.entries[kept] = Move(peer.entries[at]);
            }

            ++kept;
        }
    }

    (void)peer.entries.TryRemoveAt(kept, peer.entries.Size() - kept);
    peer.finishedCount = 0;
}

NetServerLevels::Entry* NetServerLevels::OpenEntry(Peer& peer, uint32 level) noexcept {
    const uint32 serial = peer.serialOf[level - 1];
    return serial != 0 ? FindEntry(peer, serial) : nullptr;
}

void NetServerLevels::SetLink(Entry& entry, NetLevelLink link) noexcept {
    const auto pending = [](NetLevelLink value) noexcept {
        return value == NetLevelLink::Waiting || value == NetLevelLink::Sending ? 1u : 0u;
    };
    pendingLinks_ = pendingLinks_ - pending(entry.link) + pending(link);
    entry.link = link;
    entry.linkTick = owner_->serverTick_;
}

Result<NetServerLevelId> NetServerLevels::TryAdd(const NetServerLevelDesc& desc) noexcept {
    owner_->RequireNotSending();
    using Added = Result<NetServerLevelId>;
    if (desc.key == Guid{} || desc.memberCount > NetObjectId::MaxIndex) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    if (byKey_.Contains(desc.key)) {
        return Added::Failure(ErrorCode::AlreadyExists);
    }

    auto made = UniquePtr<Level>::TryMake(NetAllocator(), NetAllocator());
    if (!made) {
        return Added::Failure(made.Error());
    }

    Level& level = *made.Value();
    if (auto named = level.name.TryAssign(desc.name); !named) {
        return Added::Failure(named.Error());
    }

    uint32 number = 1;
    while (number <= levels_.Size() && levels_[number - 1]) {
        ++number;
    }

    if (number > levels_.Size()) {
        for (const UniquePtr<Peer>& peer : peers_) {
            if (peer) {
                if (auto grown = peer->serialOf.TryResize(number); !grown) {
                    return Added::Failure(grown.Error());
                }

                if (auto grown = peer->awaited.TryResize(number); !grown) {
                    return Added::Failure(grown.Error());
                }
            }
        }

        if (auto grown = levels_.TryResize(number); !grown) {
            return Added::Failure(grown.Error());
        }
    }

    if (auto inserted = byKey_.Insert(Guid(desc.key), uint32{number}); !inserted) {
        return Added::Failure(inserted.Error());
    }

    if (auto taken = TryTakeSlots(number, level, desc.memberCount); !taken) {
        byKey_.Erase(desc.key);
        return Added::Failure(taken.Error());
    }

    level.key = desc.key;
    level.rosterHash = desc.rosterHash;
    level.skippedObjects = desc.skippedObjects;
    level.persistent = desc.persistent;
    level.placed = desc.placed;
    level.place = desc.place;
    level.unregistered = desc.memberCount;
    level.serial = ++lastSerial_;
    const NetServerLevelId id{.number = number, .serial = level.serial};
    levels_[number - 1] = Move(made.Value());
    return Added::Success(id);
}

// 번호가 이어지면 적은 byte로 보낸다. 그래서 새 자리를 먼저 쓴다.
Result<void> NetServerLevels::TryTakeSlots(uint32 number, Level& level, uint32 count) noexcept {
    const auto used = static_cast<uint32>(owner_->slots_.Size());
    const uint32 left = owner_->maxObjects_ - used;
    const uint32 fresh = count < left ? count : left;
    if (count - fresh > owner_->freeCount_) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = level.members.TryReserve(count); !reserved) {
        return reserved;
    }

    if (auto covered = owner_->TryCoverSlots(used + fresh, owner_->maxObjects_); !covered) {
        return covered;
    }

    for (uint32 member = 0; member < count; ++member) {
        uint32 index = used + member;
        if (member < fresh) {
            (void)owner_->slots_.TryPushBack(NetServerReplication::Slot(NetAllocator()));
        } else {
            index = owner_->PopFreeSlot();
        }

        NetServerReplication::Slot& slot = owner_->slots_[index];
        slot.state = NetServerReplication::SlotState::Held;
        slot.level = number;
        slot.entry = member;
        slot.knownBy = 0;
        (void)level.members.TryPushBack(Member{.index = index});
    }

    return Result<void>::Success();
}

Result<void> NetServerLevels::Register(NetServerLevelId id, uint32 number,
                                       const NetObjectDesc& desc,
                                       const NetValueContext& context) noexcept {
    owner_->RequireNotSending();
    Level* level = LevelOf(id);
    if (level == nullptr || number >= level->members.Size() || level->members[number].registered ||
        level->members[number].end != NetMemberEnd::None || !owner_->IsValidDesc(desc) ||
        !desc.origin.IsNull()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    owner_->DropLostObjects(owner_->revision_ + 1); // NetServerReplication::Register와 같다
    Member& member = level->members[number];
    if (auto filled = owner_->FillSlot(member.index, desc, context); !filled) {
        return filled;
    }

    member.registered = true;
    --level->unregistered;
    return Result<void>::Success();
}

void NetServerLevels::SkipMember(NetServerLevelId id, uint32 number, NetMemberEnd end) noexcept {
    owner_->RequireNotSending();
    ROCKS_ASSERT(end != NetMemberEnd::None);
    Level* level = LevelOf(id);
    if (level == nullptr || number >= level->members.Size()) {
        return;
    }

    Member& member = level->members[number];
    if (!member.registered && member.end == NetMemberEnd::None) {
        member.end = end;
        --level->unregistered;
    }
}

bool NetServerLevels::Publish(NetServerLevelId id) noexcept {
    owner_->RequireNotSending();
    Level* level = LevelOf(id);
    if (level == nullptr || level->unregistered != 0) {
        return false;
    }

    if (level->published) {
        return true;
    }

    level->published = true;
    ++publishedCount_;
    ++owner_->cellVersion_;
    for (const UniquePtr<Peer>& peer : peers_) {
        if (!peer) {
            continue;
        }

        // 이쪽이 먼저 올렸다고 가까이 있던 것이 사라지면 안 된다.
        if (!Holds(*peer, level->key)) {
            peer->awaited[id.number - 1] = true;
            level->isAwaited = true;
        }

        const uint32* serial = peer->byKey.Find(level->key);
        if (serial == nullptr) {
            continue;
        }

        Entry& entry = *FindEntry(*peer, *serial);
        if (entry.link == NetLevelLink::Waiting) {
            Compare(*peer, entry, *level);
        } else {
            // 이쪽이 먼저 닫았고 상대는 아직 올려 두었다. 상대의 값은 이제 저장된 값이 아니므로
            // 다시 올려야 이을 수 있다.
            entry.reloadWanted = true;
        }

        entry.dirty = true;
        peer->dirty = true;
    }

    return true;
}

void NetServerLevels::Remove(NetServerLevelId id) noexcept {
    owner_->RequireNotSending();
    Level* level = LevelOf(id);
    if (level == nullptr) {
        return;
    }

    byKey_.Erase(level->key);
    publishedCount_ -= level->published ? 1 : 0;
    level->removed = true;
    ++owner_->cellVersion_;
    for (uint32 connection = 1; connection <= peers_.Size(); ++connection) {
        Peer* peer = PeerOf(connection);
        if (peer == nullptr) {
            continue;
        }

        if (level->published) {
            peer->awaited[id.number - 1] = false;
            NoteCells(connection);
        }

        Entry* entry = OpenEntry(*peer, id.number);
        if (entry != nullptr && !entry->told) {
            Unopen(*peer, *entry);
        } else if (entry != nullptr) {
            Close(connection, *peer, *entry);
        }
    }

    // 이제 구성원을 아는 연결이 없다. 추가 block의 자리는 닫는 중인 연결이 쥐고 있을 수 있다.
    const auto end = [this](uint32 index) noexcept {
        if (owner_->slots_[index].state == NetServerReplication::SlotState::Live) {
            owner_->EndSlot(index);
        }
    };
    for (const Member& member : level->members) {
        end(member.index);
    }

    for (const Late& late : level->lates) {
        if (late.end == NetMemberEnd::None) {
            end(late.index);
        }
    }

    TryRelease(id.number);
}

// 뺀 레벨의 번호를 아는 연결이 더는 없으면 모두 놓는다.
void NetServerLevels::TryRelease(uint32 number) noexcept {
    Level& level = *levels_[number - 1];
    if (!level.removed || level.holders != 0) {
        return;
    }

    for (const Member& member : level.members) {
        NetServerReplication::Slot& slot = owner_->slots_[member.index];
        slot.level = 0;
        slot.entry = 0;
        if (slot.state == NetServerReplication::SlotState::Held) {
            owner_->ReleaseSlot(member.index);
        }
    }

    // 먼저 끝낸 것을 기다리는 자리는 차례가 오면 보통의 자리처럼 놓인다.
    for (uint32 index = owner_->firstStopped_; index != 0;
         index = owner_->slots_[index].nextStopped) {
        NetServerReplication::Slot& slot = owner_->slots_[index];
        if (slot.level == number) {
            slot.level = 0;
            slot.entry = 0;
        }
    }

    levels_[number - 1].Reset();
}

NetServerLevelId NetServerLevels::Find(const Guid& key) const noexcept {
    const uint32* number = byKey_.Find(key);
    return number != nullptr
               ? NetServerLevelId{.number = *number, .serial = levels_[*number - 1]->serial}
               : NetServerLevelId{};
}

NetObjectId NetServerLevels::MemberId(NetServerLevelId id, uint32 number) const noexcept {
    const Level* level = LevelOf(id);
    if (level == nullptr || number >= level->members.Size()) {
        return NetObjectId{};
    }

    const uint32 index = level->members[number].index;
    const NetServerReplication::Slot& slot = owner_->slots_[index];
    return slot.state == NetServerReplication::SlotState::Live ? NetObjectId(index, slot.generation)
                                                               : NetObjectId{};
}

Result<NetObjectId> NetServerLevels::AddLate(NetServerLevelId id, const NetLateMemberDesc& desc,
                                             const NetValueContext& context) noexcept {
    owner_->RequireNotSending();
    using Added = Result<NetObjectId>;
    // 회수된 객체의 끝을 먼저 적는다.
    owner_->DropLostObjects(owner_->revision_ + 1);
    Level* level = LevelOf(id);
    const bool listed = desc.member != NetLateMemberDesc::NotInRoster;
    if (level == nullptr || desc.entity == Guid{} ||
        (listed && desc.member >= level->members.Size()) || !owner_->IsValidDesc(desc.object) ||
        !desc.object.origin.IsNull()) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    const uint32* found = level->lateOf.Find(desc.entity);
    const bool known = found != nullptr;
    const uint32 at = known ? *found : static_cast<uint32>(level->lates.Size());
    if (known && level->lates[at].member != desc.member) {
        return Added::Failure(ErrorCode::InvalidArgument);
    }

    if (known || listed) {
        // 명단에서 끝난 뒤 다시 켰으면 추가 block의 끝이 마지막이다.
        const NetMemberEnd end = known ? level->lates[at].end : level->members[desc.member].end;
        if (end != NetMemberEnd::Detached) {
            return Added::Failure(end == NetMemberEnd::None ? ErrorCode::AlreadyExists
                                                            : ErrorCode::InvalidArgument);
        }
    }

    if (!known) {
        if (auto grown = level->lates.TryEnsureCapacity(level->lates.Size() + 1); !grown) {
            return Added::Failure(grown.Error());
        }

        if (auto inserted = level->lateOf.Insert(Guid(desc.entity), uint32{at}); !inserted) {
            return Added::Failure(inserted.Error());
        }
    }

    const auto fail = [&](ErrorCode error) noexcept {
        if (!known) {
            level->lateOf.Erase(desc.entity);
        }

        return Added::Failure(error);
    };
    auto taken = owner_->TakeSlot();
    if (!taken) {
        return fail(taken.Error());
    }

    const uint32 index = taken.Value();
    owner_->slots_[index].level = id.number;
    owner_->slots_[index].entry = LateEntry | at;
    if (auto filled = owner_->FillSlot(index, desc.object, context); !filled) {
        owner_->slots_[index].level = 0;
        owner_->slots_[index].entry = 0;
        owner_->ReleaseSlot(index);
        return fail(filled.Error());
    }

    if (!known) {
        (void)level->lates.TryPushBack(Late{.entity = desc.entity, .member = desc.member});
        if (listed) {
            level->members[desc.member].late = at + 1;
        }
    }

    Late& late = level->lates[at];
    late.partsHash = desc.partsHash;
    late.index = index;
    late.end = NetMemberEnd::None;
    ++late.revision;
    MarkDirty(id.number);
    return Added::Success(NetObjectId(index, owner_->slots_[index].generation));
}

Result<void> NetServerLevels::AddEndedLate(NetServerLevelId id, const Guid& entity,
                                           uint32 number) noexcept {
    owner_->RequireNotSending();
    // 회수된 객체의 끝을 먼저 적는다.
    owner_->DropLostObjects(owner_->revision_ + 1);
    Level* level = LevelOf(id);
    const bool listed = number != NetLateMemberDesc::NotInRoster;
    if (level == nullptr || entity == Guid{} || (listed && number >= level->members.Size())) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32* found = level->lateOf.Find(entity);
    if (found != nullptr && level->lates[*found].member != number) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if ((found != nullptr && level->lates[*found].end != NetMemberEnd::Detached) ||
        (listed && level->members[number].end != NetMemberEnd::Detached)) {
        return Result<void>::Failure(ErrorCode::AlreadyExists);
    }

    if (found != nullptr) {
        Late& late = level->lates[*found];
        late.end = NetMemberEnd::Destroyed;
        // 옛 자리의 끝을 듣는 연결이 이 판까지 들은 것으로 적히지 않게 한다(NoteForgotten).
        late.index = 0;
        ++late.revision;
        if (listed) {
            level->members[number].end = NetMemberEnd::Destroyed;
        }

        MarkDirty(id.number);
        return Result<void>::Success();
    }

    if (auto grown = level->lates.TryEnsureCapacity(level->lates.Size() + 1); !grown) {
        return grown;
    }

    const auto at = static_cast<uint32>(level->lates.Size());
    if (auto inserted = level->lateOf.Insert(Guid(entity), uint32{at}); !inserted) {
        return Result<void>::Failure(inserted.Error());
    }

    (void)level->lates.TryPushBack(
        Late{.entity = entity, .revision = 1, .member = number, .end = NetMemberEnd::Destroyed});
    if (listed) {
        level->members[number].late = at + 1;
        level->members[number].end = NetMemberEnd::Destroyed;
    }

    MarkDirty(id.number);
    return Result<void>::Success();
}

// 이 레벨의 추가 block이 바뀌었다.
void NetServerLevels::MarkDirty(uint32 number) noexcept {
    for (const UniquePtr<Peer>& peer : peers_) {
        Entry* entry = peer ? OpenEntry(*peer, number) : nullptr;
        if (entry != nullptr) {
            entry->dirty = true;
            peer->dirty = true;
        }
    }
}

void NetServerLevels::NoteEnd(uint32 index, NetMemberEnd end) noexcept {
    const NetServerReplication::Slot& slot = owner_->slots_[index];
    Level& level = *levels_[slot.level - 1];
    if ((slot.entry & LateEntry) == 0) {
        level.members[slot.entry].end = end;
        return;
    }

    // 살아 있는 것은 언제나 마지막에 켠 자리다.
    Late& late = level.lates[slot.entry & ~LateEntry];
    late.end = end;
    ++late.revision;
    if (late.member != NetLateMemberDesc::NotInRoster) {
        level.members[late.member].end = end;
    }

    MarkDirty(slot.level);
}

void NetServerLevels::NoteForgotten(uint32 connection, uint32 index) noexcept {
    const NetServerReplication::Slot& slot = owner_->slots_[index];
    Peer& peer = *PeerOf(connection);
    Entry* entry = OpenEntry(peer, slot.level);
    if (entry == nullptr) {
        return;
    }

    const Level& level = *levels_[slot.level - 1];
    if ((slot.entry & LateEntry) == 0) {
        if (level.members[slot.entry].late == 0) {
            return;
        }
    } else if (const uint32 at = slot.entry & ~LateEntry;
               at < entry->heard.Size() && entry->heard[at].index == index) {
        HeardLate& heard = entry->heard[at];
        heard.index = 0;
        // 이 자리의 끝을 들었다. 그 뒤에 다시 켠 것은 아직 듣지 못했다.
        if (level.lates[at].index == index) {
            heard.revision = level.lates[at].revision;
        }
    }

    entry->dirty = true;
    peer.dirty = true;
}

Result<void> NetServerLevels::TryAddPeer(uint32 connection) noexcept {
    auto made = UniquePtr<Peer>::TryMake(NetAllocator(), NetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto sized = made.Value()->serialOf.TryResize(levels_.Size()); !sized) {
        return sized;
    }

    if (auto sized = made.Value()->awaited.TryResize(levels_.Size()); !sized) {
        return sized;
    }

    if (connection > peers_.Size()) {
        if (auto grown = peers_.TryResize(connection); !grown) {
            return grown;
        }
    }

    peers_[connection - 1] = Move(made.Value());
    return Result<void>::Success();
}

void NetServerLevels::RemovePeer(uint32 connection) noexcept {
    Peer& peer = *PeerOf(connection);
    for (Entry& entry : peer.entries) {
        if (entry.link == NetLevelLink::Closing && !entry.closeDelivered) {
            FinishClosed(entry);
        } else if (entry.level != 0) {
            const uint32 number = entry.level;
            entry.level = 0;
            --levels_[number - 1]->holders;
            TryRelease(number);
        }

        SetLink(entry, NetLevelLink::Closing);
    }

    peers_[connection - 1].Reset();
}

bool NetServerLevels::IsSettled(uint32 connection) const noexcept {
    const Peer* peer = PeerOf(connection);
    return peer == nullptr || (!peer->dirty && peer->sent.IsEmpty());
}

bool NetServerLevels::Holds(Peer& peer, const Guid& key) noexcept {
    const uint32* serial = peer.byKey.Find(key);
    return serial != nullptr && FindEntry(peer, *serial)->link != NetLevelLink::Closing;
}

uint32 NetServerLevels::PublishedNumber(const Guid& key) const noexcept {
    const uint32* number = byKey_.Find(key);
    return number != nullptr && levels_[*number - 1]->published ? *number : 0;
}

Result<void> NetServerLevels::TryListPublished(Array<NetLevelRosterItem>& out) const noexcept {
    out.Clear();
    if (auto reserved = out.TryReserve(publishedCount_); !reserved) {
        return reserved;
    }

    for (const UniquePtr<Level>& level : levels_) {
        if (!level || !level->published || level->removed) {
            continue;
        }

        NetLevelRosterItem item;
        if (auto named = item.name.TryAssign(level->name.View()); !named) {
            return named;
        }

        item.key = level->key;
        item.memberCount = static_cast<uint32>(level->members.Size());
        item.rosterHash = level->rosterHash;
        item.isPersistent = level->persistent;
        item.isPlaced = level->placed;
        item.place = level->place;
        (void)out.TryPushBack(Move(item)); // 자리를 앞에서 잡았다
    }

    algo::Sort(out.View(),
               [](const NetLevelRosterItem& left, const NetLevelRosterItem& right) noexcept {
                   return GuidLess(left.key, right.key);
               });
    return Result<void>::Success();
}

bool NetServerLevels::IsMissing(Peer& peer, NetServerLevelId id, bool isKept) const noexcept {
    const Level* level = LevelOf(id);
    return level != nullptr && level->published && !(isKept && peer.awaited[id.number - 1]) &&
           !Holds(peer, level->key);
}

bool NetServerLevels::HasCells(uint32 connection, Span<const NetServerLevelId> levels,
                               bool isKept) const noexcept {
    Peer& peer = *PeerOf(connection);
    for (const NetServerLevelId id : levels) {
        if (IsMissing(peer, id, isKept)) {
            return false;
        }
    }

    return true;
}

void NetServerLevels::AdvanceWaits(NetWatchedTime watched) noexcept {
    watched_ = watched;
    const uint64 limitNs = NetMsToNs(owner_->interest_.CellWaitMs());
    for (uint32 number = 1; number <= levels_.Size(); ++number) {
        Level* level = levels_[number - 1].Get();
        if (level == nullptr || !level->isAwaited) {
            continue;
        }

        if (!level->hasWaitStart) {
            level->hasWaitStart = true;
            level->waitStart = watched;
        }

        if (watched.NsSince(level->waitStart) < limitNs) {
            continue;
        }

        level->isAwaited = false;
        for (uint32 connection = 1; connection <= peers_.Size(); ++connection) {
            Peer* peer = PeerOf(connection);
            if (peer != nullptr && peer->awaited[number - 1]) {
                peer->awaited[number - 1] = false;
                NoteCells(connection);
            }
        }
    }
}

void NetServerLevels::NoteCells(uint32 connection) noexcept {
    if (owner_->interest_.HasCellObjects()) {
        owner_->interest_.ForceFull(connection);
    }
}

bool NetServerLevels::IsPersistent(uint32 level) const noexcept {
    return levels_[level - 1]->persistent;
}

bool NetServerLevels::IsReady(uint32 connection) const noexcept {
    const Peer* peer = PeerOf(connection);
    return peer != nullptr && peer->ready;
}

bool NetServerLevels::HasUnsent(uint32 connection) const noexcept {
    const Peer* peer = PeerOf(connection);
    return peer != nullptr && peer->dirty;
}

const NetLevelMismatch* NetServerLevels::MismatchOf(uint32 connection) const noexcept {
    const Peer* peer = PeerOf(connection);
    return peer != nullptr && peer->mismatched ? &peer->mismatch : nullptr;
}

NetLevelLink NetServerLevels::LinkOf(uint32 connection, const Guid& key) const noexcept {
    const Peer* peer = PeerOf(connection);
    if (peer == nullptr) {
        return NetLevelLink::None;
    }

    for (usize at = peer->entries.Size(); at-- != 0;) {
        if (peer->entries[at].key == key && !peer->entries[at].finished) {
            return peer->entries[at].link;
        }
    }

    return NetLevelLink::None;
}

void NetServerLevels::ReportStats(NetStatBlock& stats) const noexcept {
    stats.Set(StatReplLevelBlocks, static_cast<double>(publishedCount_));
    stats.Set(StatReplLevelBlockPending, static_cast<double>(pendingLinks_));
}

} // namespace rocks::net
