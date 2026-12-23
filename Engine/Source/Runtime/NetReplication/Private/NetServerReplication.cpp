#include "NetReplicationLog.h"
#include "NetStateWire.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetServerReplication.h>
#include <Platform/Fatal.h>
#include <Platform/PlatformMath.h>

namespace rocks::net {

namespace {

constexpr uint32 PendingBits = 64;
// 색인을 한 번에 늘리는 단위다.
constexpr usize IndexGrowth = 1024;
// 빈 자리가 이만큼 모이기 전에는 새 자리를 먼저 쓴다. 옛 번호를 쥔 참조가 새 객체를 만나는 일이
// 드물어진다.
constexpr uint32 MinFreeSlots = 1024;

// NetPacketItem::id의 배치다: 자리 24 bit, 회차 4 bit.
constexpr uint32 EpochBits = NetPacketItem::IdBits - NetObjectId::IndexBits;
constexpr uint32 EpochCount = 1u << EpochBits;

constexpr uint32 ItemOf(uint32 index, uint8 epoch) noexcept {
    return index | uint32{epoch} << NetObjectId::IndexBits;
}

NetFieldMask Without(NetFieldMask mask, const NetFieldMask& removed) noexcept {
    for (usize word = 0; word < NetFieldMask::WordCount; ++word) {
        mask.words[word] &= ~removed.words[word];
    }

    return mask;
}

NetFieldMask Join(NetFieldMask mask, const NetFieldMask& added) noexcept {
    for (usize word = 0; word < NetFieldMask::WordCount; ++word) {
        mask.words[word] |= added.words[word];
    }

    return mask;
}

// 이 연결에 보이는 필드다. first면 InitialOnly도 든다. 그룹에 든 연결이 아직 없으므로 그룹 필드는
// 아무에게도 가지 않는다(NW6b).
NetFieldMask VisibleFields(const NetSchema& schema, bool owner, bool first) noexcept {
    NetFieldMask fields = owner ? schema.OwnerFields() : schema.OtherFields();
    if (first) {
        fields = Join(fields, schema.InitialFields());
    }

    for (usize group = 0; group < schema.Groups().Size(); ++group) {
        fields = Without(fields, schema.GroupFields(group));
    }

    return fields;
}

} // namespace

NetServerReplication::NetServerReplication(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           NetSchemaCache& schemas,
                                           const NetSchemaTable& table) noexcept
    : table_(&table), capture_(registry, access, schemas, store_), slots_(NetAllocator()),
      indexOf_(NetAllocator()), connections_(NetAllocator()), written_(NetAllocator()),
      lost_(NetAllocator()), traffic_(NetAllocator()) {
}

NetServerReplication::~NetServerReplication() = default;

Result<void> NetServerReplication::TryInitialize(const NetServerReplicationDesc& desc) noexcept {
    if (maxObjects_ != 0 || desc.maxObjects < 2 || desc.maxObjects - 1 > NetObjectId::MaxIndex ||
        desc.lastRevision == NetRevisionPending) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto reserved = written_.TryReserve(NetMaxPacketItems); !reserved) {
        return reserved;
    }

    if (auto reserved = lost_.TryReserve(NetMaxPacketItems); !reserved) {
        return reserved;
    }

    if (auto sized = traffic_.TryResize(table_->Count()); !sized) {
        return sized;
    }

    // 자리 0은 null이다.
    if (slots_.IsEmpty()) {
        if (auto pushed = slots_.TryPushBack(Slot(NetAllocator())); !pushed) {
            return pushed;
        }
    }

    if (auto attached = capture_.TryAttach(); !attached) {
        return attached;
    }

    maxObjects_ = desc.maxObjects;
    indexBits_ = NetBitsForRange(desc.maxObjects - 1);
    recordGuards_ = desc.recordGuards;
    revision_ = desc.lastRevision;
    return Result<void>::Success();
}

NetServerReplication::Connection* NetServerReplication::ConnectionOf(uint32 number) const noexcept {
    return number != 0 && number <= connections_.Size() ? connections_[number - 1].Get() : nullptr;
}

NetServerReplication::Record& NetServerReplication::RecordOf(Connection& connection,
                                                             uint32 index) noexcept {
    return connection.pages[index / PageRecords]->records[index % PageRecords];
}

const NetServerReplication::Record* NetServerReplication::FindRecord(const Connection& connection,
                                                                     uint32 index) noexcept {
    const uint32 page = index / PageRecords;
    return page < connection.pages.Size() ? &connection.pages[page]->records[index % PageRecords]
                                          : nullptr;
}

// 자리 slotCount개를 담는다. 미리 잡아 두므로 범위와 소유가 바뀌는 일은 실패하지 않는다.
Result<void> NetServerReplication::TryCover(Connection& connection, uint32 slotCount) noexcept {
    const usize words = (slotCount + PendingBits - 1) / PendingBits;
    for (PendingObjects& pending : connection.pending) {
        while (pending.bits.Size() < words) {
            if (auto pushed = pending.bits.TryPushBack(0); !pushed) {
                return pushed;
            }
        }
    }

    const usize pages = (slotCount + PageRecords - 1) / PageRecords;
    while (connection.pages.Size() < pages) {
        auto page = UniquePtr<Page>::TryMake(NetAllocator());
        if (!page) {
            return Result<void>::Failure(page.Error());
        }

        if (auto pushed = connection.pages.TryPushBack(Move(page.Value())); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 자리 하나를 고른다. 실패하면 아무것도 바뀌지 않는다.
Result<uint32> NetServerReplication::TakeSlot() noexcept {
    const auto next = static_cast<uint32>(slots_.Size());
    if (freeCount_ != 0 && (freeCount_ >= MinFreeSlots || next == maxObjects_)) {
        const uint32 index = firstFree_;
        firstFree_ = slots_[index].nextFree;
        lastFree_ = firstFree_ == 0 ? 0 : lastFree_;
        --freeCount_;
        ++slots_[index].generation;
        return Result<uint32>::Success(index);
    }

    if (next == maxObjects_) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    // 어느 연결이든 slots_의 자리를 모두 담고 있어야 한다. 그래서 자리를 늘리기 전에 잡는다.
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection) {
            if (auto covered = TryCover(*connection, next + 1); !covered) {
                return Result<uint32>::Failure(covered.Error());
            }
        }
    }

    if (auto grown = slots_.TryEnsureCapacity(next + 1); !grown) {
        return Result<uint32>::Failure(grown.Error());
    }

    if (auto pushed = slots_.TryPushBack(Slot(NetAllocator())); !pushed) {
        return Result<uint32>::Failure(pushed.Error());
    }

    return Result<uint32>::Success(next);
}

void NetServerReplication::ReleaseSlot(uint32 index) noexcept {
    Slot& slot = slots_[index];
    slot.state = SlotState::Free;
    slot.nextFree = 0;
    if (lastFree_ == 0) {
        firstFree_ = index;
    } else {
        slots_[lastFree_].nextFree = index;
    }

    lastFree_ = index;
    ++freeCount_;
}

Result<NetObjectId> NetServerReplication::Register(const NetObjectDesc& desc,
                                                   const NetValueContext& context) noexcept {
    using Registered = Result<NetObjectId>;
    if (maxObjects_ == 0 || desc.root.IsNull() || desc.subobjects.Size() >= NetMaxObjectParts ||
        (desc.owner != 0 && ConnectionOf(desc.owner) == nullptr)) {
        return Registered::Failure(ErrorCode::InvalidArgument);
    }

    auto taken = TakeSlot();
    if (!taken) {
        return Registered::Failure(taken.Error());
    }

    const uint32 index = taken.Value();
    Slot& slot = slots_[index];
    const usize partCount = desc.subobjects.Size() + 1;
    auto done = slot.parts.TryReserve(partCount);
    for (usize number = 0; done && number < partCount; ++number) {
        const ObjectHandle object = number == 0 ? desc.root : desc.subobjects[number - 1];
        auto added = capture_.Add(object, NetStateOrigin::Spawned, context);
        if (!added) {
            done = Result<void>::Failure(added.Error());
            break;
        }

        // 용량을 잡아 두었다. 여기서 넣어야 실패했을 때 아래가 이것까지 뺀다.
        const uint32 schema = table_->Find(store_.Type(added.Value())->Type().Id());
        (void)slot.parts.TryPushBack(NetObjectPart{object, schema});
        if (schema == NetSchemaTable::NotFound) {
            done = Result<void>::Failure(ErrorCode::NotFound);
        } else if (object.slot >= indexOf_.Size()) {
            done = indexOf_.TryResize((object.slot / IndexGrowth + 1) * IndexGrowth);
        }
    }

    if (!done) {
        for (const NetObjectPart& part : slot.parts) {
            capture_.Remove(part.object);
        }

        slot.parts.Empty();
        ReleaseSlot(index);
        return Registered::Failure(done.Error());
    }

    for (const NetObjectPart& part : slot.parts) {
        indexOf_[part.object.slot] = index;
    }

    slot.state = SlotState::Live;
    slot.filter = desc.filter;
    slot.required = desc.required;
    slot.owner = desc.owner;
    slot.revision = 0;
    slot.knownBy = 0;
    ++liveCount_;
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (connections_[number - 1] && InScope(slot, number)) {
            Enter(number, index);
        }
    }

    return Registered::Success(NetObjectId(index, slot.generation));
}

void NetServerReplication::Unregister(NetObjectId id) noexcept {
    if (!IsRegistered(id)) {
        return;
    }

    const uint32 index = id.Index();
    Slot& slot = slots_[index];
    for (const NetObjectPart& part : slot.parts) {
        // 먼저 회수된 객체의 Registry 자리는 다른 객체가 쓰고 있을 수 있다.
        if (indexOf_[part.object.slot] == index) {
            indexOf_[part.object.slot] = 0;
        }

        capture_.Remove(part.object);
    }

    slot.parts.Empty();
    slot.state = SlotState::Dying;
    --liveCount_;
    ++awaitingCount_;
    ++slot.knownBy; // 아래에서 연결을 도는 동안 자리를 놓지 않는다
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (connections_[number - 1]) {
            Leave(number, index);
        }
    }

    if (--slot.knownBy == 0) {
        --awaitingCount_;
        ReleaseSlot(index);
    }
}

NetObjectId NetServerReplication::Find(ObjectHandle object) const noexcept {
    if (object.IsNull() || object.slot >= indexOf_.Size() || indexOf_[object.slot] == 0) {
        return NetObjectId{};
    }

    const uint32 index = indexOf_[object.slot];
    for (const NetObjectPart& part : slots_[index].parts) {
        if (part.object == object) {
            return NetObjectId(index, slots_[index].generation);
        }
    }

    return NetObjectId{};
}

bool NetServerReplication::IsRegistered(NetObjectId id) const noexcept {
    return !id.IsNull() && id.Index() < slots_.Size() &&
           slots_[id.Index()].state == SlotState::Live &&
           slots_[id.Index()].generation == id.Generation();
}

Span<const NetObjectPart> NetServerReplication::Parts(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].parts.View() : Span<const NetObjectPart>();
}

uint32 NetServerReplication::OwnerOf(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].owner : 0;
}

bool NetServerReplication::InScope(const Slot& slot, uint32 connection) const noexcept {
    return slot.state == SlotState::Live &&
           (slot.filter == NetObjectFilter::Always || slot.owner == connection);
}

Result<void> NetServerReplication::SetOwner(NetObjectId id, uint32 connection) noexcept {
    if (!IsRegistered(id) || (connection != 0 && ConnectionOf(connection) == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 index = id.Index();
    Slot& slot = slots_[index];
    const uint32 previous = slot.owner;
    if (previous == connection) {
        return Result<void>::Success();
    }

    slot.owner = connection;
    for (const uint32 number : {previous, connection}) {
        if (ConnectionOf(number) == nullptr) {
            continue;
        }

        if (!InScope(slot, number)) {
            Leave(number, index);
        } else if (RecordState(number, id) == NetRecordState::None ||
                   RecordState(number, id) == NetRecordState::Destroying) {
            Enter(number, index);
        } else {
            // 보이는 필드가 달라졌다.
            ResetSent(number, index);
        }
    }

    return Result<void>::Success();
}

Result<uint32> NetServerReplication::AddConnection() noexcept {
    if (maxObjects_ == 0) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    uint32 number = 1;
    while (number <= connections_.Size() && connections_[number - 1]) {
        ++number;
    }

    auto made = UniquePtr<Connection>::TryMake(NetAllocator(), NetAllocator());
    if (!made) {
        return Result<uint32>::Failure(made.Error());
    }

    if (auto covered = TryCover(*made.Value(), static_cast<uint32>(slots_.Size())); !covered) {
        return Result<uint32>::Failure(covered.Error());
    }

    if (number > connections_.Size()) {
        if (auto grown = connections_.TryResize(number); !grown) {
            return Result<uint32>::Failure(grown.Error());
        }
    }

    connections_[number - 1] = Move(made.Value());
    for (uint32 index = 1; index < slots_.Size(); ++index) {
        if (InScope(slots_[index], number)) {
            Enter(number, index);
        }
    }

    return Result<uint32>::Success(number);
}

void NetServerReplication::RemoveConnection(uint32 connection) noexcept {
    Connection* removed = ConnectionOf(connection);
    if (removed == nullptr) {
        return;
    }

    for (uint32 index = 1; index < slots_.Size(); ++index) {
        Slot& slot = slots_[index];
        if (slot.state == SlotState::Live && slot.owner == connection) {
            slot.owner = 0;
        }

        if (RecordOf(*removed, index).state != NetRecordState::None) {
            Forget(*removed, index);
        }
    }

    connections_[connection - 1].Reset();
}

// 이 연결이 객체를 안다는 기록을 지운다. 마지막이었으면 풀린 자리를 놓는다.
void NetServerReplication::Forget(Connection& connection, uint32 index) noexcept {
    Record& record = RecordOf(connection, index);
    record.state = NetRecordState::None;
    record.everSent = false;
    SetOversize(connection, record, false);
    Slot& slot = slots_[index];
    if (--slot.knownBy == 0 && slot.state == SlotState::Dying) {
        --awaitingCount_;
        ReleaseSlot(index);
    }
}

// 지금까지 보낸 레코드와 끊는다. 그 결말은 회차가 달라 버린다. 회차가 한 바퀴 돌아 옛 결말과
// 겹치려 하면 옛 결말이 모두 올 때까지 멈춘다.
void NetServerReplication::NextEpoch(Record& record) noexcept {
    record.sent = 0;
    record.acked = 0;
    record.inFlight = 0;
    if (record.outstanding == 0) {
        record.epochsUsed = 0;
        record.held = false;
    } else if (++record.epochsUsed >= EpochCount) {
        record.held = true;
        record.epochsUsed = EpochCount;
    }

    record.epoch = static_cast<uint8>((record.epoch + 1) % EpochCount);
}

void NetServerReplication::Enter(uint32 connection, uint32 index) noexcept {
    Connection& target = *ConnectionOf(connection);
    Record& record = RecordOf(target, index);
    if (record.state == NetRecordState::Creating || record.state == NetRecordState::Present) {
        return;
    }

    // 파괴를 보내는 중이었으면 확인을 기다리지 않는다. 받는 쪽은 패킷을 번호 순으로 처리하므로,
    // 파괴가 도착했으면 새로 만들고 사라졌으면 있던 객체에 전체 상태를 쓴다.
    if (record.state == NetRecordState::None) {
        ++slots_[index].knownBy;
    }

    NextEpoch(record);
    record.state = NetRecordState::Creating;
    Refresh(target, index);
}

void NetServerReplication::Leave(uint32 connection, uint32 index) noexcept {
    Connection& target = *ConnectionOf(connection);
    Record& record = RecordOf(target, index);
    if (record.state == NetRecordState::Creating && !record.everSent) {
        SetPending(target, index, false);
        Forget(target, index);
        return;
    }

    if (record.state == NetRecordState::Creating || record.state == NetRecordState::Present) {
        NextEpoch(record);
        record.state = NetRecordState::Destroying;
    }

    Refresh(target, index);
}

void NetServerReplication::ResetSent(uint32 connection, uint32 index) noexcept {
    Connection& target = *ConnectionOf(connection);
    NextEpoch(RecordOf(target, index));
    Refresh(target, index);
}

bool NetServerReplication::CanSend(const Record& record, uint32 index) const noexcept {
    if (record.held) {
        return false;
    }

    switch (record.state) {
    case NetRecordState::Creating:
    case NetRecordState::Destroying:
        // 하나만 보내고 결말을 기다린다.
        return record.inFlight == 0;
    case NetRecordState::Present:
        return slots_[index].revision > record.sent;
    case NetRecordState::None:
        break;
    }

    return false;
}

void NetServerReplication::Refresh(Connection& connection, uint32 index) noexcept {
    SetPending(connection, index, CanSend(RecordOf(connection, index), index));
}

void NetServerReplication::SetPending(Connection& connection, uint32 index, bool on) noexcept {
    const Phase phase = RecordOf(connection, index).state == NetRecordState::Destroying
                            ? Phase::Destroy
                        : slots_[index].required ? Phase::Required
                                                 : Phase::Rest;
    const uint64 bit = uint64{1} << (index % PendingBits);
    for (usize number = 0; number < PhaseCount; ++number) {
        uint64& word = connection.pending[number].bits[index / PendingBits];
        word = on && number == static_cast<usize>(phase) ? word | bit : word & ~bit;
    }
}

void NetServerReplication::SetOversize(Connection& connection, Record& record, bool on) noexcept {
    if (record.oversize != on) {
        record.oversize = on;
        connection.oversized = on ? connection.oversized + 1 : connection.oversized - 1;
    }
}

Result<void> NetServerReplication::BeginPass(uint32 serverTick, uint8 worldEpoch,
                                             const NetValueContext& context) noexcept {
    if (revision_ + 1 >= NetRevisionPending) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    // 중간에 실패해도 그 앞의 객체는 이 순번으로 담겼다. 순번을 쓴 것으로 치고 담긴 것을 보낸다.
    const auto captured = capture_.Capture(++revision_, context);
    serverTick_ = serverTick;
    worldEpoch_ = worldEpoch;
    for (const NetStateRef ref : capture_.Changed()) {
        slots_[indexOf_[store_.Object(ref).slot]].revision = revision_;
    }

    for (const UniquePtr<Connection>& connection : connections_) {
        for (const NetStateRef ref : capture_.Changed()) {
            if (connection) {
                Refresh(*connection, indexOf_[store_.Object(ref).slot]);
            }
        }
    }

    if (context.stats != nullptr) {
        context.stats->Set(StatReplSlotsAwaitingReuse, static_cast<double>(awaitingCount_));
    }

    return captured ? Result<void>::Success() : Result<void>::Failure(captured.Error());
}

bool NetServerReplication::WriteState(uint32 connection, NetPacketWriter& packet,
                                      const NetValueContext& context) noexcept {
    Connection* target = ConnectionOf(connection);
    if (target == nullptr || revision_ == 0) {
        return false;
    }

    // 메시지가 앞을 차지한 패킷에서는 들어가지 않아도 다음 패킷에 들어갈 수 있다.
    const bool roomy = packet.RemainingContentBytes() >= NetGuaranteedContentBytes;
    NetBitWriter& writer = packet.BeginFrame(NetFrameKind::State);
    WriteStateHeader(writer, NetStateHeader{.worldEpoch = worldEpoch_,
                                            .revision = revision_,
                                            .serverTick = serverTick_,
                                            .indexBits = indexBits_});
    written_.Clear();
    const bool more = WritePhase(connection, Phase::Destroy, packet, roomy, context) ||
                      WritePhase(connection, Phase::Required, packet, roomy, context) ||
                      WritePhase(connection, Phase::Rest, packet, roomy, context);
    if (written_.IsEmpty() || !packet.EndFrame()) {
        if (written_.IsEmpty()) {
            packet.CancelFrame();
        }

        written_.Clear();
    }

    CommitWritten(*target, context);
    for (const uint32 index : lost_) {
        DropLost(index);
    }

    lost_.Clear();
    return more && packet.HasLedgerSpace();
}

// 자리가 모자라 멈췄으면 참이다.
bool NetServerReplication::WritePhase(uint32 number, Phase phase, NetPacketWriter& packet,
                                      bool roomy, const NetValueContext& context) noexcept {
    Connection& connection = *ConnectionOf(number);
    NetBitWriter& writer = packet.Bits();
    PendingObjects& pending = connection.pending[static_cast<usize>(phase)];
    const auto count = static_cast<uint32>(slots_.Size());
    const uint32 first = pending.cursor < count ? pending.cursor : 0;
    // first부터 끝까지 본 뒤 처음부터 first 앞까지 본다.
    for (uint32 pass = 0; pass < 2; ++pass) {
        uint32 index = pass == 0 ? first : 0;
        const uint32 end = pass == 0 ? count : first;
        while (index < end) {
            const uint64 rest = pending.bits[index / PendingBits] >> (index % PendingBits);
            if (rest == 0) {
                index = (index / PendingBits + 1) * PendingBits;
                continue;
            }

            index += platform::PlatformMath::CountTrailingZeros64(rest);
            if (index >= end) {
                break;
            }

            if (packet.RemainingItems() == 0) {
                pending.cursor = index;
                return true;
            }

            Record& record = RecordOf(connection, index);
            const NetBitMark mark = writer.Mark();
            const usize start = writer.BitPosition();
            const WriteOutcome outcome = WriteRecord(number, record, index, writer, context);
            if (outcome != WriteOutcome::Written) {
                writer.RollBack(mark);
            }

            switch (outcome) {
            case WriteOutcome::Written:
                packet.Track(NetPacketItem{
                    .kind = static_cast<uint32>(
                        record.state == NetRecordState::Destroying ? NetRecordKind::Destroy
                        : record.state == NetRecordState::Creating ? NetRecordKind::Create
                                                                   : NetRecordKind::Update),
                    .id = ItemOf(index, record.epoch),
                    .first = record.sent,
                    .second = revision_});
                (void)written_.TryPushBack(Written{
                    index, static_cast<uint32>(writer.BitPosition() - start), record.state});
                break;
            case WriteOutcome::Nothing:
                SetPending(connection, index, false);
                break;
            case WriteOutcome::NotReady:
                break;
            case WriteOutcome::Lost:
                if (lost_.Size() < lost_.Capacity()) {
                    (void)lost_.TryPushBack(index);
                }

                break;
            case WriteOutcome::Full:
                if (!roomy || !written_.IsEmpty()) {
                    pending.cursor = index;
                    return true;
                }

                // 어느 패킷에도 들어가지 않는다. 큰 레코드의 길은 NW6b에서 넣는다.
                if (!record.oversize) {
                    Log::Error(LogNetRepl,
                               "Object {Index} of {Type} does not fit in one packet and was not "
                               "sent to connection {Connection}",
                               index, table_->At(slots_[index].parts[0].schema)->Schema().Name(),
                               number);
                }

                SetOversize(connection, record, true);
                SetPending(connection, index, false);
                if (context.stats != nullptr) {
                    context.stats->Add(StatReplOversize);
                }

                break;
            }

            ++index;
        }
    }

    return false;
}

NetServerReplication::WriteOutcome
NetServerReplication::WriteRecord(uint32 number, const Record& record, uint32 index,
                                  NetBitWriter& writer, const NetValueContext& context) noexcept {
    const Slot& slot = slots_[index];
    if (record.state == NetRecordState::Destroying) {
        writer.WriteBits(static_cast<uint8>(NetRecordKind::Destroy), NetRecordKindBits);
        writer.WriteBits(index, indexBits_);
        writer.WriteBool(slot.state == SlotState::Live); // 범위에서만 나갔다
        return writer.HasOverflowed() ? WriteOutcome::Full : WriteOutcome::Written;
    }

    const bool create = record.state == NetRecordState::Creating;
    for (const NetObjectPart& part : slot.parts) {
        const NetStateRef ref = capture_.Find(part.object);
        if (!ref.IsValid()) {
            return WriteOutcome::Lost;
        }

        if (store_.Creation(ref) == NetRevisionPending) {
            return WriteOutcome::NotReady;
        }
    }

    writer.WriteBits(static_cast<uint8>(create ? NetRecordKind::Create : NetRecordKind::Update),
                     NetRecordKindBits);
    writer.WriteBits(index, indexBits_);
    NetRecordGuardWriter guard(writer, recordGuards_);
    const WriteOutcome outcome = WriteObject(number, record, slot, create, writer, context);
    guard.Finish();
    return outcome == WriteOutcome::Written && writer.HasOverflowed() ? WriteOutcome::Full
                                                                      : outcome;
}

NetServerReplication::WriteOutcome
NetServerReplication::WriteObject(uint32 number, const Record& record, const Slot& slot,
                                  bool create, NetBitWriter& writer,
                                  const NetValueContext& context) noexcept {
    const bool owner = slot.owner == number;
    const auto partCount = static_cast<uint32>(slot.parts.Size());
    const auto fieldsOf = [&](const NetObjectPart& part) noexcept {
        const NetStateRef ref = capture_.Find(part.object);
        NetFieldMask fields = VisibleFields(store_.Type(ref)->Schema(), owner, record.sent == 0);
        if (create) {
            return fields;
        }

        const Span<const uint32> revisions = store_.FieldRevisions(ref);
        NetFieldMask changed;
        for (usize field = 0; field < revisions.Size(); ++field) {
            if (revisions[field] > record.sent && fields.Test(field)) {
                changed.Set(field);
            }
        }

        return changed;
    };

    if (create) {
        writer.WriteBits(slot.generation, NetObjectId::GenerationBits);
        writer.WriteBool(owner);
        writer.WriteBounded(partCount - 1, NetMaxObjectParts - 1);
        for (const NetObjectPart& part : slot.parts) {
            writer.WriteBounded(part.schema, table_->Count() - 1);
        }
    } else {
        NetFieldMask parts;
        for (uint32 part = 0; part < partCount; ++part) {
            if (!fieldsOf(slot.parts[part]).IsEmpty()) {
                parts.Set(part);
            }
        }

        if (parts.IsEmpty()) {
            return WriteOutcome::Nothing;
        }

        // 부분의 수는 받는 쪽이 생성 때 알았다. 하나면 그것이다.
        if (partCount > 1) {
            WriteFieldMask(writer, parts, partCount);
        }
    }

    for (const NetObjectPart& part : slot.parts) {
        const NetFieldMask fields = fieldsOf(part);
        if (!create && fields.IsEmpty()) {
            continue;
        }

        const NetStateRef ref = capture_.Find(part.object);
        const NetSchema& schema = store_.Type(ref)->Schema();
        const auto count = static_cast<uint32>(schema.Fields().Size());
        if (count == 0) {
            continue;
        }

        WriteFieldMask(writer, fields, count);
        for (uint32 field = 0; field < count && !writer.HasOverflowed(); ++field) {
            if (fields.Test(field)) {
                schema.WriteSince(field, store_.State(ref), record.sent, writer,
                                  NetAudience::Observer, context);
            }
        }
    }

    return WriteOutcome::Written;
}

void NetServerReplication::CommitWritten(Connection& connection,
                                         const NetValueContext& context) noexcept {
    for (const Written& written : written_) {
        Record& record = RecordOf(connection, written.index);
        record.sent = revision_;
        record.everSent = true;
        ++record.inFlight;
        ++record.outstanding;
        ++connection.outstanding;
        SetOversize(connection, record, false);
        SetPending(connection, written.index, false);
        if (const Slot& slot = slots_[written.index]; slot.state == SlotState::Live) {
            NetSchemaTraffic& traffic = traffic_[slot.parts[0].schema];
            ++traffic.records;
            traffic.creates += written.state == NetRecordState::Creating ? 1 : 0;
            traffic.bits += written.bits;
        }

        if (context.stats != nullptr) {
            context.stats->Add(StatReplRecordsSent);
        }
    }
}

// 등록을 풀지 않고 회수되었거나 타입을 다시 읽지 못해 복제가 멈춘 객체다.
void NetServerReplication::DropLost(uint32 index) noexcept {
    const Slot& slot = slots_[index];
    if (slot.state != SlotState::Live) {
        return;
    }

    Log::Error(LogNetRepl, "Object {Index} of {Type} disappeared without being unregistered", index,
               table_->At(slot.parts[0].schema)->Schema().Name());
    Unregister(NetObjectId(index, slot.generation));
}

void NetServerReplication::OnPacketFate(uint32 connection, const NetPacketFate& fate) noexcept {
    Connection* target = ConnectionOf(connection);
    if (target == nullptr) {
        return;
    }

    for (const NetPacketItem& item : fate.items) {
        const auto kind = static_cast<NetRecordKind>(item.kind);
        if (kind != NetRecordKind::Create && kind != NetRecordKind::Update &&
            kind != NetRecordKind::Destroy) {
            continue; // 다른 계층의 것이다
        }

        const uint32 index = item.id & NetObjectId::MaxIndex;
        if (index >= slots_.Size()) {
            continue;
        }

        Record& record = RecordOf(*target, index);
        if (record.outstanding == 0) {
            continue; // 이 번호를 전에 쓰던 연결의 것이다
        }

        --record.outstanding;
        --target->outstanding;
        const bool current = !record.held && item.id >> NetObjectId::IndexBits == record.epoch;
        if (record.outstanding == 0) {
            record.epochsUsed = 0;
            record.held = false;
        }

        if (current) {
            --record.inFlight;
            if (!fate.delivered) {
                record.sent = record.acked;
                if (slots_[index].state == SlotState::Live) {
                    ++traffic_[slots_[index].parts[0].schema].resent;
                }
            } else if (kind == NetRecordKind::Destroy) {
                Forget(*target, index);
            } else {
                record.state = NetRecordState::Present;
                if (item.first <= record.acked && item.second > record.acked) {
                    record.acked = item.second;
                    // 앞의 손실로 되돌린 곳을 뒤의 레코드가 이미 채웠을 수 있다.
                    record.sent = record.sent < record.acked ? record.acked : record.sent;
                }
            }

            // 뒤 구간의 확정이 먼저 와서 버려졌으면 그 구간을 다시 보낸다.
            if (record.inFlight == 0 && record.acked < record.sent) {
                record.sent = record.acked;
            }
        }

        Refresh(*target, index);
    }
}

NetRecordState NetServerReplication::RecordState(uint32 connection, NetObjectId id) const noexcept {
    const Connection* target = ConnectionOf(connection);
    if (target == nullptr || id.IsNull() || id.Index() >= slots_.Size() ||
        slots_[id.Index()].generation != id.Generation()) {
        return NetRecordState::None;
    }

    const Record* record = FindRecord(*target, id.Index());
    return record != nullptr ? record->state : NetRecordState::None;
}

bool NetServerReplication::IsSettled(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    if (target == nullptr) {
        return true;
    }

    if (target->outstanding != 0 || target->oversized != 0) {
        return false;
    }

    for (const PendingObjects& pending : target->pending) {
        for (const uint64 word : pending.bits) {
            if (word != 0) {
                return false;
            }
        }
    }

    return true;
}

} // namespace rocks::net
