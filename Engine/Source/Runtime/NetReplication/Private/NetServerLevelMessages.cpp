#include "NetLevelWire.h"
#include "NetReplicationLog.h"
#include "NetStateWire.h"

#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetServerLevels.h>
#include <Platform/PlatformMath.h>

// NetServerLevels의 메시지다: 보고를 읽고, 항목의 상태에서 보낼 것을 만들고, 도착을 받는다. 레벨의
// 등록은 NetServerLevels.cpp에 있다.
namespace rocks::net {
namespace {

// 연결마다 두는 항목의 상한이다. 닫음의 도착을 기다리는 것도 센다.
constexpr usize MaxEntries = usize{2} * NetMaxLoadedLevels;
// 레벨 메시지의 공통 앞부분이다: 종류, 월드, serial.
constexpr usize LevelHeaderBytes = 6;
// 조각의 앞부분이다: 종류, last, 이어진 번호의 수, 끝의 유무, 모두 그대로인지, 끝맺음.
constexpr usize PieceHeaderBits =
    LevelHeaderBytes * NetBitsPerByte + 2 + NetLevelMemberCountBits + 2 + NetBitsPerByte;
constexpr usize MemberBits = 2; // 구성원마다 많아야 이만큼이다. 끝난 것에는 그대로인지가 없다
constexpr usize MaxToldPlaces = 16;
// 명단이 남았는데 이보다 작은 자리에는 넣지 않고 기다린다.
constexpr usize MinPieceBytes = 1024;

// 같은 자리로 보는 차이다.
constexpr double PlaceTolerance = 1.0; // cm
constexpr double ScaleTolerance = 0.001;
// 사원수의 내적으로 견준다. 0.1도의 절반의 cos을 제곱한 것이다.
constexpr double MinRotationCosSquared = 0.999'999'238'5;

double Dot(const double (&left)[4], const double (&right)[4]) noexcept {
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2] + left[3] * right[3];
}

void WriteStart(NetBitWriter& writer, uint8 kind, uint8 worldEpoch, uint32 serial) noexcept {
    WriteLevelHeader(writer, kind, worldEpoch);
    writer.WriteBits(serial, NetLevelSerialBits);
}

} // namespace

bool NetServerLevels::IsSamePlace(const Entry& entry, const Level& level) noexcept {
    if (entry.placed != level.placed) {
        return false;
    }

    if (!entry.placed) {
        return true;
    }

    const NetLevelPlace& theirs = entry.place;
    const NetLevelPlace& ours = level.place;
    for (usize axis = 0; axis < 3; ++axis) {
        if (platform::PlatformMath::Abs(theirs.location[axis] - ours.location[axis]) >
                PlaceTolerance ||
            platform::PlatformMath::Abs(theirs.scale[axis] - ours.scale[axis]) > ScaleTolerance) {
            return false;
        }
    }

    const double both = Dot(theirs.rotation, ours.rotation);
    const double lengths =
        Dot(theirs.rotation, theirs.rotation) * Dot(ours.rotation, ours.rotation);
    return both * both >= MinRotationCosSquared * lengths;
}

void NetServerLevels::Compare(Peer& peer, const Entry& entry, const Level& level) noexcept {
    const auto members = static_cast<uint32>(level.members.Size());
    if (entry.memberCount != members || entry.rosterHash != level.rosterHash) {
        Log::Error(LogNetRepl,
                   "Level {Name} differs from the one the connection loaded: {Members} replicated "
                   "actors and hash {Hash} here, {TheirMembers} and {TheirHash} there. {Skipped} "
                   "actors were skipped here because their type is unknown",
                   level.name.View(), members, level.rosterHash, entry.memberCount,
                   entry.rosterHash, level.skippedObjects);
        peer.mismatched = true;
        peer.mismatch = NetLevelMismatch{.key = level.key,
                                         .serverMembers = members,
                                         .clientMembers = entry.memberCount,
                                         .serverHash = level.rosterHash,
                                         .clientHash = entry.rosterHash};
        return;
    }

    // 같은 연결이 되풀이해 올려도 레벨마다 한 번만 알린다. 상대가 로그를 늘리지 못하게 수도 묶는다.
    if (!IsSamePlace(entry, level) && !peer.toldPlaces.Contains(level.key) &&
        peer.toldPlaces.Size() < MaxToldPlaces && peer.toldPlaces.TryPushBack(level.key)) {
        Log::Error(
            LogNetRepl,
            "Level {Name} was loaded by a connection at another place than here. Actors that "
            "do not replicate their transform stay apart",
            level.name.View());
    }
}

NetFrameOutcome NetServerLevels::ReadReport(uint32 connection, Span<const uint8> message,
                                            NetStatBlock* stats) noexcept {
    owner_->RequireNotSending();
    Peer* peer = PeerOf(connection);
    if (peer == nullptr) {
        return NetFrameOutcome::Rejected;
    }

    NetBitReader reader(message);
    const auto kind = static_cast<uint8>(reader.ReadBits(NetBitsPerByte));
    const uint8 epoch = ReadLevelEpoch(reader);
    const bool ready = reader.ReadBool();
    const auto count = static_cast<uint32>(reader.ReadBits(NetLevelItemCountBits));
    if (reader.HasFailed() || kind != NetLevelReportMessageKind ||
        message.Size() > NetMaxLevelMessageBytes) {
        return NetFrameOutcome::Rejected;
    }

    // 내용이 다른 연결은 곧 닫힌다. 그사이 온 것은 견주지도 알리지도 않는다.
    if (epoch != (owner_->worldEpoch_ & NetWorldEpochMask) || peer->mismatched) {
        return NetFrameOutcome::Accepted;
    }

    // 끝까지 맞는지 먼저 본다. 틀린 메시지는 아무것도 바꾸지 않는다.
    NetBitReader check = reader;
    for (uint32 at = 0; at < count && !check.HasFailed(); ++at) {
        (void)ReadLevelReportItem(check);
    }

    if (!FinishLevelMessage(check)) {
        return NetFrameOutcome::Rejected;
    }

    for (uint32 at = 0; at < count; ++at) {
        const NetLevelReportItem item = ReadLevelReportItem(reader);
        if (at < peer->appliedItems) {
            continue;
        }

        if (const NetFrameOutcome outcome = ApplyItem(connection, *peer, item, stats);
            outcome != NetFrameOutcome::Accepted) {
            return outcome;
        }

        if (peer->mismatched) {
            return NetFrameOutcome::Accepted;
        }

        ++peer->appliedItems;
    }

    peer->appliedItems = 0;
    peer->ready = peer->ready || ready;
    return NetFrameOutcome::Accepted;
}

bool NetServerLevels::WriteReport(const NetLevelReportItem& item,
                                  NetBitWriter& writer) const noexcept {
    WriteLevelHeader(writer, NetLevelReportMessageKind, owner_->worldEpoch_);
    writer.WriteBool(false); // 봇은 접속할 때 이미 다 올렸다고 했다
    writer.WriteBits(1, NetLevelItemCountBits);
    WriteLevelReportItem(writer, item);
    writer.AlignToByte();
    return !writer.HasOverflowed();
}

bool NetServerLevels::WriteMatchingReport(const Guid& key, uint32 serial,
                                          NetBitWriter& writer) const noexcept {
    const uint32 number = PublishedNumber(key);
    if (number == 0) {
        return false;
    }

    const Level& level = *levels_[number - 1];
    return WriteReport({.serial = serial,
                        .loaded = true,
                        .key = key,
                        .memberCount = static_cast<uint32>(level.members.Size()),
                        .rosterHash = level.rosterHash,
                        .placed = level.placed,
                        .place = level.place},
                       writer);
}

bool NetServerLevels::WriteUnloadReport(uint32 serial, NetBitWriter& writer) const noexcept {
    return WriteReport({.serial = serial}, writer);
}

NetFrameOutcome NetServerLevels::ApplyItem(uint32 connection, Peer& peer,
                                           const NetLevelReportItem& item,
                                           NetStatBlock* stats) noexcept {
    if (!item.loaded) {
        Entry* entry = FindEntry(peer, item.serial);
        if (entry == nullptr || entry->unloaded) {
            return NetFrameOutcome::Rejected;
        }

        entry->unloaded = true;
        peer.byKey.Erase(entry->key);
        if (PublishedNumber(entry->key) != 0) {
            NoteCells(connection); // 바닥이 없는 채로 다음 전체 판정까지 두지 않는다
        }

        if (entry->closeDelivered) {
            EraseEntry(peer, *entry);
        } else if (entry->link != NetLevelLink::Closing) {
            Close(connection, peer, *entry);
        }

        return NetFrameOutcome::Accepted;
    }

    if (item.serial <= peer.lastSerial || peer.byKey.Contains(item.key) ||
        peer.byKey.Count() >= NetMaxLoadedLevels) {
        return NetFrameOutcome::Rejected;
    }

    if (peer.entries.Size() - peer.finishedCount >= MaxEntries ||
        !peer.entries.TryEnsureCapacity(peer.entries.Size() + 1) ||
        !peer.byKey.Insert(Guid(item.key), uint32{item.serial})) {
        return NetFrameOutcome::Retry;
    }

    Entry entry(NetAllocator());
    entry.key = item.key;
    entry.rosterHash = item.rosterHash;
    entry.placed = item.placed;
    entry.place = item.place;
    entry.serial = item.serial;
    entry.memberCount = item.memberCount;
    entry.linkTick = owner_->serverTick_;
    (void)peer.entries.TryPushBack(Move(entry));
    ++pendingLinks_;
    peer.lastSerial = item.serial;
    peer.dirty = true;
    if (stats != nullptr) {
        stats->Add(StatReplLevelReports);
    }

    if (const uint32 number = PublishedNumber(item.key); number != 0) {
        peer.awaited[number - 1] = false;
        NoteCells(connection);
        Compare(peer, peer.entries.Last(), *levels_[number - 1]);
    }

    return NetFrameOutcome::Accepted;
}

// 항목을 닫는다. 구성원의 끝을 하나씩 알리지 않는다. 받는 쪽은 레벨과 함께 버린다.
void NetServerLevels::Close(uint32 connection, Peer& peer, Entry& entry) noexcept {
    if (entry.level != 0) {
        NetServerReplication::Connection& target = *owner_->ConnectionOf(connection);
        const auto drop = [&](uint32 index) noexcept {
            if (NetServerReplication::FindRecord(target, index)->state == NetRecordState::None) {
                return;
            }

            // 날아가던 레코드의 결말이 기록을 되살리지 못하게 한다.
            NetServerReplication::NextEpoch(NetServerReplication::RecordOf(target, index));
            owner_->SetPending(target, index, false);
            owner_->ClearRecord(target, index);
        };
        for (const Member& member : levels_[entry.level - 1]->members) {
            if (NetServerReplication::FindRecord(target, member.index)->state !=
                NetRecordState::None) {
                drop(member.index);
                owner_->ReleaseKnown(member.index);
            }
        }

        // 추가 block의 자리는 닫음이 도착할 때까지 이 연결이 쥔다. 놓으면 그 번호를 쓴 새 객체의
        // 생성이 닫음을 앞질러 도착한다.
        for (const HeardLate& heard : entry.heard) {
            if (heard.index != 0) {
                drop(heard.index);
            }
        }

        peer.serialOf[entry.level - 1] = 0;
    }

    SetLink(entry, NetLevelLink::Closing);
    entry.dirty = true;
    peer.dirty = true;
}

// 묶을 구성원이 없어 바로 열었던 항목이다. 상대는 들은 것이 없으므로 닫을 것도 없다.
void NetServerLevels::Unopen(Peer& peer, Entry& entry) noexcept {
    ROCKS_ASSERT(levels_[entry.level - 1]->members.IsEmpty());
    peer.serialOf[entry.level - 1] = 0;
    --levels_[entry.level - 1]->holders;
    entry.level = 0;
    entry.rosterSent = false;
    entry.heard.Empty();
    SetLink(entry, NetLevelLink::Waiting);
}

void NetServerLevels::FinishClosed(Entry& entry) noexcept {
    entry.closeDelivered = true;
    if (entry.level == 0) {
        return;
    }

    for (const HeardLate& heard : entry.heard) {
        if (heard.index != 0) {
            owner_->ReleaseKnown(heard.index);
        }
    }

    entry.heard.Empty();
    const uint32 number = entry.level;
    entry.level = 0;
    --levels_[number - 1]->holders;
    TryRelease(number);
}

void NetServerLevels::SendMessages(uint32 connection, NetMessageSender& sender,
                                   NetStatBlock* stats) noexcept {
    owner_->RequireNotSending();
    Peer* peer = PeerOf(connection);
    if (peer == nullptr || !peer->dirty || peer->mismatched || owner_->HasFailed(connection)) {
        return;
    }

    const NetServerReplication::Sending sending(*owner_);
    if (sender.MessageRoom().largest == 0) {
        return; // 닫는 중이다
    }

    if (!message_.TryResize(NetMaxLevelMessageBytes)) {
        if (stats != nullptr) {
            stats->Add(StatReplDeferred);
        }

        return;
    }

    // 같은 레벨을 바로 다시 올렸으면 앞의 닫음이 새 번호보다 먼저 가야 한다. 두 항목의 번호가 같다.
    const auto each = [&](auto&& send) noexcept {
        for (Entry& entry : peer->entries) {
            if (entry.dirty && !send(entry)) {
                return false;
            }
        }

        return true;
    };
    const bool done =
        each([&](Entry& entry) noexcept { return SendClosed(*peer, entry, sender); }) &&
        each([&](Entry& entry) noexcept { return SendReload(*peer, entry, sender, stats); }) &&
        each([&](Entry& entry) noexcept { return SendRoster(connection, *peer, entry, sender); }) &&
        each([&](Entry& entry) noexcept {
            return SendLates(connection, *peer, entry, sender, stats);
        });
    if (!done) {
        return; // 다음에 이어 간다
    }

    for (Entry& entry : peer->entries) {
        entry.dirty = false;
    }

    peer->dirty = false;
}

bool NetServerLevels::Send(Peer& peer, const NetBitWriter& writer, const SentMessage* tracked,
                           NetMessageSender& sender) noexcept {
    const Span<const uint8> bytes = writer.View();
    ROCKS_ASSERT(!writer.HasOverflowed());
    // 보낸 뒤에는 실패할 수 없으므로 적을 자리를 먼저 잡는다.
    if (bytes.Size() > sender.MessageRoom().now ||
        (tracked != nullptr && !peer.sent.TryEnsureCapacity(peer.sent.Size() + 1))) {
        return false;
    }

    const auto sequence = sender.TrySendMessage(bytes);
    if (!sequence) {
        return false;
    }

    if (tracked != nullptr) {
        SentMessage sent = *tracked;
        sent.sequence = sequence.Value();
        (void)peer.sent.TryPushBack(sent);
    }

    return true;
}

bool NetServerLevels::SendClosed(Peer& peer, Entry& entry, NetMessageSender& sender) noexcept {
    if (entry.link != NetLevelLink::Closing || entry.closeSent) {
        return true;
    }

    NetBitWriter writer(Span<uint8>(message_.Data(), message_.Size()));
    WriteStart(writer, NetLevelClosedMessageKind, owner_->worldEpoch_, entry.serial);
    const SentMessage tracked{.serial = entry.serial, .kind = MessageKind::Closed};
    entry.closeSent = Send(peer, writer, &tracked, sender);
    return entry.closeSent;
}

bool NetServerLevels::SendReload(Peer& peer, Entry& entry, NetMessageSender& sender,
                                 NetStatBlock* stats) noexcept {
    if (!entry.reloadWanted || entry.reloadSent || entry.unloaded) {
        return true;
    }

    NetBitWriter writer(Span<uint8>(message_.Data(), message_.Size()));
    WriteStart(writer, NetLevelReloadMessageKind, owner_->worldEpoch_, entry.serial);
    entry.reloadSent = Send(peer, writer, nullptr, sender);
    if (entry.reloadSent && stats != nullptr) {
        stats->Add(StatReplLevelReloads);
    }

    return entry.reloadSent;
}

bool NetServerLevels::SendRoster(uint32 connection, Peer& peer, Entry& entry,
                                 NetMessageSender& sender) noexcept {
    uint32 number = entry.level;
    if (entry.link == NetLevelLink::Waiting) {
        const uint32* found = byKey_.Find(entry.key);
        if (found == nullptr || !levels_[*found - 1]->published) {
            return true; // 이쪽에 아직 없다
        }

        number = *found;
        if (!entry.heard.TryResize(levels_[number - 1]->lates.Size())) {
            return false;
        }

        // 묶을 것이 없으면 알릴 것도 없다.
        if (levels_[number - 1]->members.IsEmpty()) {
            Start(connection, peer, entry, number);
            entry.rosterSent = true;
            SetLink(entry, NetLevelLink::Open);
            return true;
        }
    } else if (entry.link != NetLevelLink::Sending) {
        return true;
    }

    while (!entry.rosterSent) {
        // 조각 사이에 추가 block이 늘었을 수 있다.
        if (!entry.heard.TryResize(levels_[number - 1]->lates.Size()) ||
            !SendPiece(connection, peer, entry, number, sender)) {
            return false;
        }
    }

    return true;
}

// 이 연결이 번호를 알기 시작한다. 이때부터 자리를 놓지 않는다.
void NetServerLevels::Start(uint32 connection, Peer& peer, Entry& entry, uint32 number) noexcept {
    NetServerReplication::Connection& target = *owner_->ConnectionOf(connection);
    Level& level = *levels_[number - 1];
    entry.level = number;
    ++level.holders;
    peer.serialOf[number - 1] = entry.serial;
    SetLink(entry, NetLevelLink::Sending);
    for (const Member& member : level.members) {
        NetServerReplication::Record& record = NetServerReplication::RecordOf(target, member.index);
        ROCKS_ASSERT(record.state == NetRecordState::None);
        NetServerReplication::SetState(target, member.index, NetRecordState::Binding);
        record.end = NetServerReplication::NotEnded;
        ++owner_->slots_[member.index].knownBy;
    }
}

bool NetServerLevels::SendPiece(uint32 connection, Peer& peer, Entry& entry, uint32 number,
                                NetMessageSender& sender) noexcept {
    const Level& level = *levels_[number - 1];
    const auto count = static_cast<uint32>(level.members.Size());
    const usize room = sender.MessageRoom().now;
    const usize bytes = room < NetMaxLevelMessageBytes ? room : NetMaxLevelMessageBytes;
    const uint32 first = entry.nextMember;
    uint32 end = first;
    usize bits = PieceHeaderBits;
    bool anyEnded = false;
    bool allUntouched = true;
    runs_.Clear();
    for (; end < count; ++end) {
        const uint32 index = level.members[end].index;
        const uint8 generation = owner_->slots_[index].generation;
        const bool follows = !runs_.IsEmpty() && runs_.Last().generation == generation &&
                             runs_.Last().first + runs_.Last().length == index;
        const usize cost = MemberBits + (follows ? 0 : NetLevelRunBits);
        if (bits + cost > bytes * NetBitsPerByte) {
            break;
        }

        if (follows) {
            ++runs_.Last().length;
        } else if (!runs_.TryPushBack(
                       NetLevelRun{.first = index, .length = 1, .generation = generation})) {
            return false;
        }

        bits += cost;
        const bool ended = level.members[end].end != NetMemberEnd::None;
        anyEnded = anyEnded || ended;
        allUntouched = allUntouched && (ended || owner_->slots_[index].untouched);
    }

    const bool last = end == count;
    if (end == first || (!last && bytes < MinPieceBytes)) {
        return false;
    }

    NetBitWriter writer(Span<uint8>(message_.Data(), message_.Size()));
    WriteStart(writer, NetLevelBlockMessageKind, owner_->worldEpoch_, entry.serial);
    writer.WriteBool(false); // 명단
    writer.WriteBool(last);
    WriteLevelRuns(writer, runs_.View());
    writer.WriteBool(anyEnded);
    for (uint32 at = first; anyEnded && at < end; ++at) {
        const NetMemberEnd how = level.members[at].end;
        writer.WriteBool(how != NetMemberEnd::None);
        if (how != NetMemberEnd::None) {
            writer.WriteBool(how == NetMemberEnd::Detached);
        }
    }

    // 상대의 이 객체가 저장된 것과 다르면 상대가 스스로 바꾼 것이다(6.57절).
    writer.WriteBool(allUntouched);
    for (uint32 at = first; !allUntouched && at < end; ++at) {
        if (level.members[at].end == NetMemberEnd::None) {
            writer.WriteBool(owner_->slots_[level.members[at].index].untouched);
        }
    }

    writer.AlignToByte();
    // 보낸 뒤에는 실패할 수 없다. 잡지 못하면 아직 약속한 것이 없으므로 다음 패스에 다시 한다.
    NetServerReplication::Connection& target = *owner_->ConnectionOf(connection);
    for (const Member& member : level.members) {
        if (first == 0 && owner_->TryTakeRecord(target, member.index) == nullptr) {
            return false;
        }
    }

    const SentMessage tracked{.serial = entry.serial, .kind = MessageKind::Roster};
    if (!Send(peer, writer, last ? &tracked : nullptr, sender)) {
        return false;
    }

    entry.told = true;
    if (first == 0) {
        Start(connection, peer, entry, number);
    }

    // 여기 적은 끝은 다시 보내지 않는다. 이 뒤에 끝난 것은 번호가 도착한 뒤에 레코드로 간다.
    for (uint32 at = first; anyEnded && at < end; ++at) {
        const Member& member = level.members[at];
        if (member.end == NetMemberEnd::None) {
            continue;
        }

        NetServerReplication::Record& record = NetServerReplication::RecordOf(target, member.index);
        record.end =
            static_cast<uint8>(member.end == NetMemberEnd::Detached ? NetRecordEnd::Detached
                                                                    : NetRecordEnd::Destroyed);
        NetServerReplication::EndInitial(target, record);
        if (member.late != 0 && level.lates[member.late - 1].end != NetMemberEnd::None) {
            entry.heard[member.late - 1].revision = level.lates[member.late - 1].revision;
        }
    }

    entry.nextMember = end;
    entry.rosterSent = last;
    return true;
}

// 추가 block이다. Actor마다 이 연결이 아직 듣지 못한 마지막 상태 하나를 보낸다.
bool NetServerLevels::SendLates(uint32 connection, Peer& peer, Entry& entry,
                                NetMessageSender& sender, NetStatBlock* stats) noexcept {
    if (entry.level == 0 || entry.link == NetLevelLink::Closing) {
        return true;
    }

    NetServerReplication::Connection& target = *owner_->ConnectionOf(connection);
    const Level& level = *levels_[entry.level - 1];
    if (!entry.heard.TryResize(level.lates.Size())) {
        return false;
    }

    for (uint32 at = 0; at < level.lates.Size(); ++at) {
        const Late& late = level.lates[at];
        HeardLate& heard = entry.heard[at];
        // 앞 번호의 끝을 먼저 들어야 한다. 레코드로 가는 중이면 NoteForgotten이 다시 부르게 한다.
        if (heard.revision == late.revision || heard.index != 0) {
            continue;
        }

        if (late.member != NetLateMemberDesc::NotInRoster) {
            const NetServerReplication::Record& record =
                *NetServerReplication::FindRecord(target, level.members[late.member].index);
            const bool told = record.state == NetRecordState::None ||
                              (record.state == NetRecordState::Binding &&
                               record.end != NetServerReplication::NotEnded);
            if (!told) {
                continue;
            }
        }

        // 켰다가 끊은 것을 이 연결은 듣지 못했다. 그쪽의 객체는 처음부터 그쪽의 것이었다.
        if (late.end == NetMemberEnd::Detached) {
            heard.revision = late.revision;
            continue;
        }

        const bool alive = late.end == NetMemberEnd::None;
        if (alive && owner_->TryTakeRecord(target, late.index) == nullptr) {
            return false;
        }

        NetBitWriter writer(Span<uint8>(message_.Data(), message_.Size()));
        WriteLate(entry, late, writer);
        const SentMessage tracked{.serial = entry.serial, .late = at, .kind = MessageKind::Late};
        if (!Send(peer, writer, &tracked, sender)) {
            return false;
        }

        entry.told = true;
        heard.revision = late.revision;
        if (alive) {
            NetServerReplication::Record& record =
                NetServerReplication::RecordOf(target, late.index);
            ROCKS_ASSERT(record.state == NetRecordState::None);
            NetServerReplication::SetState(target, late.index, NetRecordState::Binding);
            record.end = NetServerReplication::NotEnded;
            ++owner_->slots_[late.index].knownBy;
            heard.index = late.index;
        }

        if (stats != nullptr) {
            stats->Add(StatReplLevelLateBinds);
        }
    }

    return true;
}

// 구성원은 언제나 하나다. 끝난 것은 번호가 없다.
void NetServerLevels::WriteLate(const Entry& entry, const Late& late,
                                NetBitWriter& writer) const noexcept {
    const bool alive = late.end == NetMemberEnd::None;
    WriteStart(writer, NetLevelBlockMessageKind, owner_->worldEpoch_, entry.serial);
    writer.WriteBool(true); // 추가 block
    writer.WriteBool(true);
    if (!alive) {
        WriteLevelRuns(writer, Span<const NetLevelRun>());
        WriteGuid(writer, late.entity);
        writer.AlignToByte();
        return;
    }

    const NetServerReplication::Slot& slot = owner_->slots_[late.index];
    const NetLevelRun run{.first = late.index, .length = 1, .generation = slot.generation};
    WriteLevelRuns(writer, Span<const NetLevelRun>(&run, 1));
    WriteGuid(writer, late.entity);
    writer.WriteBits(late.partsHash, NetLevelHashBits);
    writer.WriteBounded(slot.baseParts - 1u, NetMaxObjectParts - 1);
    for (uint32 part = 0; part < slot.baseParts; ++part) {
        writer.WriteBounded(slot.parts[part].schema, owner_->table_->Count() - 1);
    }

    writer.AlignToByte();
}

void NetServerLevels::OnMessageDelivered(uint32 connection, uint32 sequence) noexcept {
    Peer* peer = PeerOf(connection);
    if (peer == nullptr || peer->sent.IsEmpty() || peer->sent[0].sequence != sequence) {
        return;
    }

    const SentMessage sent = peer->sent[0];
    (void)peer->sent.TryRemoveAt(0);
    Entry* entry = FindEntry(*peer, sent.serial);
    if (entry == nullptr) {
        return;
    }

    if (sent.kind == MessageKind::Closed) {
        FinishClosed(*entry);
        if (entry->unloaded) {
            EraseEntry(*peer, *entry);
        }

        return;
    }

    if (entry->link == NetLevelLink::Closing) {
        return; // 그사이 닫았다
    }

    NetServerReplication::Connection& target = *owner_->ConnectionOf(connection);
    if (sent.kind == MessageKind::Late) {
        // 끝난 추가 block에는 번호가 없다.
        if (const uint32 index = entry->heard[sent.late].index; index != 0) {
            owner_->OpenBinding(target, index);
        }

        return;
    }

    SetLink(*entry, NetLevelLink::Open);
    for (const Member& member : levels_[entry->level - 1]->members) {
        owner_->OpenBinding(target, member.index);
    }
}

} // namespace rocks::net
