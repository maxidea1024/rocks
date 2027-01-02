#include "NetFieldReports.h"
#include "NetReplicationLog.h"
#include "NetServerReferences.h"
#include "NetStateWire.h"
#include "NetStateWriter.h"
#include "NetSumReferences.h"
#include "NetTrafficMeter.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpcOutbox.h>
#include <NetReplication/NetServerLevels.h>
#include <NetReplication/NetServerReplication.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::net {

namespace {

// 색인을 한 번에 늘리는 단위다.
constexpr usize IndexGrowth = 1024;
// 빈 자리가 이만큼 모이기 전에는 새 자리를 먼저 쓴다. 옛 번호를 쥔 참조가 새 객체를 만나는 일이
// 드물어진다.
constexpr uint32 MinFreeSlots = 1024;

} // namespace

NetServerReplication::NetServerReplication(ObjectRegistry& registry,
                                           const ObjectAccessContext& access,
                                           NetSchemaCache& schemas,
                                           const NetSchemaTable& table) noexcept
    : registry_(&registry), access_(access), table_(&table),
      capture_(registry, access, schemas, store_), slots_(NetAllocator()), customs_(NetAllocator()),
      indexOf_(NetAllocator()), connections_(NetAllocator()), writers_(NetAllocator()),
      changedObjects_(NetAllocator()), audienceChanged_(NetAllocator()), touched_(NetAllocator()),
      switching_(NetAllocator()), untouchedCandidates_(NetAllocator()), message_(NetAllocator()),
      traffic_(NetAllocator()), allowedMissing_(NetAllocator()) {
}

NetServerReplication::~NetServerReplication() {
    RequireNotSending();
}

void NetServerReplication::RequireNotSending() const noexcept {
    if (IsSending()) {
        platform::Fatal(
            "NetServerReplication was changed from a NetMessageSender, a NetFilter or a "
            "NetPrioritizer that it called, or from a job that writes the connections");
    }
}

void NetServerReplication::RequireReadable(const Connection* connection) noexcept {
    if (connection != nullptr && !connection->claim.IsMine()) {
        platform::Fatal("The state of another connection was read from a NetFilter, a "
                        "NetPrioritizer or a job that judges or writes the connections");
    }
}

NetInterest& NetServerReplication::Interest() noexcept {
    RequireNotSending();
    return interest_;
}

Result<void> NetServerReplication::TryInitialize(const NetServerReplicationDesc& desc) noexcept {
    if (maxObjects_ != 0 || desc.maxObjects < 2 || desc.maxObjects - 1 > NetObjectId::MaxIndex ||
        desc.lastRevision == NetRevisionPending || desc.maxGroups > NetMaxGroups ||
        desc.maxTokens > NetMaxTokens) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto sized = traffic_.TryResize(table_->Count()); !sized) {
        return sized;
    }

    const uint32 indexBits = NetBitsForRange(desc.maxObjects - 1);
    auto references =
        UniquePtr<NetServerReferences>::TryMake(NetAllocator(), *this, *registry_, access_, *table_,
                                                desc.placed, indexBits, desc.maxTokens);
    if (!references) {
        return Result<void>::Failure(references.Error());
    }

    auto meter = UniquePtr<NetTrafficMeter>::TryMake(NetAllocator());
    if (!meter) {
        return Result<void>::Failure(meter.Error());
    }

    if (auto ready = meter.Value()->TryInitialize(table_->Count()); !ready) {
        return ready;
    }

    auto reports = UniquePtr<NetFieldReports>::TryMake(NetAllocator());
    if (!reports) {
        return Result<void>::Failure(reports.Error());
    }

    auto levels = UniquePtr<NetServerLevels>::TryMake(NetAllocator(), *this);
    if (!levels) {
        return Result<void>::Failure(levels.Error());
    }

    auto rpcs =
        UniquePtr<NetRpcOutbox>::TryMake(NetAllocator(), *this, *registry_, access_, desc.placed);
    if (!rpcs) {
        return Result<void>::Failure(rpcs.Error());
    }

    if (auto ready = rpcs.Value()->TryInitialize(); !ready) {
        return ready;
    }

    allowedMissing_.Clear();
    if (auto copied = allowedMissing_.TryAppend(desc.allowedMissing); !copied) {
        return copied;
    }

    if (auto covered = TryCoverSlots(1, desc.maxObjects); !covered) {
        return covered;
    }

    if (slots_.IsEmpty()) {
        (void)slots_.TryPushBack(Slot(NetAllocator())); // 자리 0은 null이다
    }

    if (auto ready = rpcMeter_.TryInitialize(*table_); !ready) {
        return ready;
    }

    auto writer = TryMakeWriter(*references.Value(), desc.maxTokens);
    if (!writer) {
        return Result<void>::Failure(writer.Error());
    }

    auto large = TryMakeWriter(*references.Value(), desc.maxTokens);
    if (!large) {
        return Result<void>::Failure(large.Error());
    }

    // 앞의 시도가 여기까지 왔다가 실패했을 수 있다.
    writers_.Clear();
    if (auto added = writers_.TryPushBack(Move(writer.Value())); !added) {
        return added;
    }

    if (auto attached = capture_.TryAttach(); !attached) {
        return attached;
    }

    references_ = Move(references.Value());
    meter_ = Move(meter.Value());
    missingTargets_ = Move(reports.Value());
    largeWriter_ = Move(large.Value());
    maxTokens_ = desc.maxTokens;
    levels_ = Move(levels.Value());
    rpcs_ = Move(rpcs.Value());
    maxObjects_ = desc.maxObjects;
    maxGroups_ = desc.maxGroups;
    checksumInterval_ = desc.checksumInterval;
    indexBits_ = indexBits;
    skipUntouched_ = desc.skipUntouched;
    recordGuards_ = desc.recordGuards;
    revision_ = desc.lastRevision;
    worldEpoch_ = desc.worldEpoch;
    return Result<void>::Success();
}

NetValueContext NetServerReplication::WithReferences(const NetValueContext& context) noexcept {
    NetValueContext own = context;
    own.references = references_.Get();
    references_->SetStats(context.stats);
    return own;
}

NetValueContext NetServerReplication::WithReferences(const NetValueContext& context,
                                                     NetStateWriter& writer) noexcept {
    NetValueContext own = context;
    own.references = &writer.tokens;
    return own;
}

Result<void> NetServerReplication::TryReserveQueues(usize count) noexcept {
    if (count <= queueSlots_) {
        return Result<void>::Success();
    }

    for (const UniquePtr<NetStateWriter>& writer : writers_) {
        if (auto reserved = writer->queue.TryReserve(count); !reserved) {
            return reserved;
        }
    }

    queueSlots_ = count;
    return Result<void>::Success();
}

Result<UniquePtr<NetStateWriter>>
NetServerReplication::TryMakeWriter(NetServerReferences& references,
                                    uint32 maxTokens) const noexcept {
    auto made = UniquePtr<NetStateWriter>::TryMake(NetAllocator(), references, registry_->Names());
    if (made) {
        if (auto ready = made.Value()->TryInitialize(table_->Count(), maxTokens, rpcMeter_);
            !ready) {
            return Result<UniquePtr<NetStateWriter>>::Failure(ready.Error());
        }
    }

    return made;
}

NetServerReplication::Connection* NetServerReplication::ConnectionOf(uint32 number) const noexcept {
    return number != 0 && number <= connections_.Size() ? connections_[number - 1].Get() : nullptr;
}

NetServerReplication::Record& NetServerReplication::RecordOf(Connection& connection,
                                                             uint32 index) noexcept {
    Page* page = connection.pages.Find(index);
    if (page == nullptr) {
        platform::Fatal("A replication record was changed before its slot was taken");
    }

    return page->records[index % NetRecordPageSlots];
}

NetServerReplication::Record* NetServerReplication::TryTakeRecord(Connection& connection,
                                                                  uint32 index) noexcept {
    Page* page = connection.pages.Find(index);
    if (page == nullptr) {
        // 보낼 순서도 이 연결이 아는 만큼 커져야 한다. 레코드보다 먼저 잡는다.
        page = TryReserveQueues(connection.pages.SlotsAfterTake()) ? connection.pages.TryTake(index)
                                                                   : nullptr;
    }

    if (page == nullptr) {
        // 한계면 다시 해도 같다. 메모리면 부른 쪽이 다시 할 수도 있다.
        connection.isTableFull = connection.isTableFull || connection.pages.IsFull();
        connection.hasFailed = connection.hasFailed || connection.isTableFull;
        return nullptr;
    }

    connection.pages.NoteIdle(index); // 이번에 쓰지 않을 수도 있다
    return &page->records[index % NetRecordPageSlots];
}

void NetServerReplication::SetState(Connection& connection, uint32 index,
                                    NetRecordState state) noexcept {
    RecordOf(connection, index).state = state;
    const uint64 bit = uint64{1} << (index % WordBits);
    uint64& word = connection.known[index / WordBits];
    word = state != NetRecordState::None ? word | bit : word & ~bit;
}

const NetServerReplication::Record* NetServerReplication::FindRecord(const Connection& connection,
                                                                     uint32 index) noexcept {
    return connection.pages.Covers(index)
               ? &connection.pages.Read(index).records[index % NetRecordPageSlots]
               : nullptr;
}

bool NetServerReplication::IsPageIdle(const Page& page) noexcept {
    bool isIdle = true;
    for (const Record& record : page.records) {
        isIdle = isIdle && record.state == NetRecordState::None && record.outstanding == 0;
    }

    return isIdle;
}

void NetServerReplication::ReleasePages() noexcept {
    if (keepsPages_) {
        return;
    }

    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection) {
            connection->pages.ReleaseIdle(
                [](const Page& page, uint32) noexcept { return IsPageIdle(page); });
        }
    }

    interest_.ReleasePages();
}

bool NetServerReplication::ArePagesRight(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    if (target == nullptr) {
        return true;
    }

    bool isRight = interest_.ArePagesRight(connection);
    for (uint32 index = 0; index < slots_.Size(); ++index) {
        // page가 없으면 읽히는 것은 처음 값이다. known이 켜져 있으면 어긋난다.
        const bool isKnown = (target->known[index / WordBits] >> (index % WordBits) & 1) != 0;
        isRight = isRight && isKnown == (FindRecord(*target, index)->state != NetRecordState::None);
    }

    target->pages.VisitPages([&](const Page& page, uint32 first) noexcept {
        isRight = isRight && (!IsPageIdle(page) || target->pages.IsNoted(first));
        for (uint32 at = 0; at < NetRecordPageSlots; ++at) {
            // 다시 쓰는 page와 새 page가 같아야 한다.
            const Record& record = page.records[at];
            isRight = isRight && (record.state != NetRecordState::None || record.outstanding != 0 ||
                                  (record == Record{} && page.waitingSince[at] == 0));
        }
    });
    return isRight;
}

bool NetServerReplication::HasFailed(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    return target != nullptr && (target->hasFailed || interest_.HasFailed(connection));
}

bool NetServerReplication::IsTableFull(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    return target != nullptr && (target->isTableFull || interest_.IsTableFull(connection));
}

void NetServerReplication::SetKeepsPages(bool isKept) noexcept {
    RequireNotSending();
    keepsPages_ = isKept;
}

void NetServerReplication::LimitPages(uint32 chunks) noexcept {
    RequireNotSending();
    pageChunks_ = chunks;
    interest_.LimitPages(chunks);
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection) {
            connection->pages.LimitChunks(chunks);
        }
    }
}

// 자리 slotCount개를 물을 수 있게 한다. 레코드의 자리는 객체를 들일 때 잡는다.
Result<void> NetServerReplication::TryCover(Connection& connection, uint32 slotCount) noexcept {
    const usize words = (slotCount + WordBits - 1) / WordBits;
    for (PendingObjects& pending : connection.pending) {
        if (auto grown = NetTryGrowTo(pending.bits, words); !grown) {
            return grown;
        }
    }

    for (Array<uint64>* bits : {&connection.allowed, &connection.known}) {
        if (auto grown = NetTryGrowTo(*bits, words); !grown) {
            return grown;
        }
    }

    if (auto grown = NetTryGrowTo(connection.streams, slotCount); !grown) {
        return grown;
    }

    return connection.pages.TryCover(slotCount);
}

Result<void> NetServerReplication::TryCoverSlots(uint32 needed, uint32 limit) noexcept {
    if (needed <= coveredSlots_) {
        return Result<void>::Success();
    }

    const uint32 slotCount = NetGrownCapacity(coveredSlots_, needed, limit);
    // 어느 연결이든 slots_의 자리를 모두 담고 있어야 한다. 그래서 자리를 늘리기 전에 잡는다.
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection) {
            if (auto covered = TryCover(*connection, slotCount); !covered) {
                return covered;
            }
        }
    }

    if (auto covered = interest_.TryCover(slotCount); !covered) {
        return covered;
    }

    for (Array<uint64>* bits : {&customs_, &changedObjects_, &audienceChanged_}) {
        if (auto grown = NetTryGrowTo(*bits, (slotCount + WordBits - 1) / WordBits); !grown) {
            return grown;
        }
    }

    for (Array<uint32>* list : {&touched_, &switching_}) {
        if (auto reserved = list->TryReserve(slotCount); !reserved) {
            return reserved;
        }
    }

    if (auto reserved = slots_.TryReserve(slotCount); !reserved) {
        return reserved;
    }

    // 하나라도 못 잡으면 올리지 않는다. 다음에 남은 것부터 다시 잡는다.
    coveredSlots_ = slotCount;
    return Result<void>::Success();
}

uint32 NetServerReplication::PopFreeSlot() noexcept {
    const uint32 index = firstFree_;
    firstFree_ = slots_[index].nextFree;
    lastFree_ = firstFree_ == 0 ? 0 : lastFree_;
    --freeCount_;
    ++slots_[index].generation;
    return index;
}

// 자리 하나를 고른다. 실패하면 아무것도 바뀌지 않는다.
Result<uint32> NetServerReplication::TakeSlot() noexcept {
    const auto next = static_cast<uint32>(slots_.Size());
    if (freeCount_ != 0 && (freeCount_ >= MinFreeSlots || next == maxObjects_)) {
        return Result<uint32>::Success(PopFreeSlot());
    }

    if (next == maxObjects_) {
        return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto covered = TryCoverSlots(next + 1, maxObjects_); !covered) {
        return Result<uint32>::Failure(covered.Error());
    }

    (void)slots_.TryPushBack(Slot(NetAllocator()));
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

// 부른 쪽이 parts의 자리를 잡아 두었다. 실패하면 아무것도 바뀌지 않는다.
Result<void> NetServerReplication::TryAddPart(uint32 index, ObjectHandle object, uint32 serial,
                                              TypeId as, const NetValueContext& context) noexcept {
    auto added = capture_.Add(object, NetStateOrigin::Spawned, WithReferences(context), as);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    const TypeId sent = store_.Type(added.Value())->Type().Id();
    const uint32 schema = table_->Find(sent);
    auto done = schema == NetSchemaTable::NotFound ? Result<void>::Failure(ErrorCode::NotFound)
                                                   : Result<void>::Success();
    TypeId actual{};
    if (done && as != TypeId{}) {
        const auto type = registry_->AcquireType(access_, object);
        done = type ? Result<void>::Success() : Result<void>::Failure(type.Error());
        actual = type && type.Value().Id() != sent ? type.Value().Id() : TypeId{};
    }

    Slot& slot = slots_[index];
    if (done && actual != TypeId{}) {
        const auto options = OptionsOf(slot);
        done = options ? options.Value()->partTypes.TryEnsureCapacity(
                             options.Value()->partTypes.Size() + 1)
                       : Result<void>::Failure(options.Error());
    }

    if (done && object.slot >= indexOf_.Size()) {
        done = indexOf_.TryResize((object.slot / IndexGrowth + 1) * IndexGrowth);
    }

    if (!done) {
        capture_.Remove(object);
        return done;
    }

    indexOf_[object.slot] = index;
    (void)slot.parts.TryPushBack(
        NetObjectPart{.object = object, .schema = schema, .serial = serial});
    if (actual != TypeId{}) {
        (void)slot.options->partTypes.TryPushBack(PartType{.object = object, .type = actual});
    }

    capture_.MarkUsers(object); // 등록 전에 null로 담은 참조다
    return done;
}

// 규칙은 TryAddPart와 같다.
Result<void> NetServerReplication::TryAddBasePart(uint32 index, const NetBasePart& part,
                                                  const NetValueContext& context) noexcept {
    Array<NetObjectPart>& parts = slots_[index].parts;
    if (part.object.IsNull()) {
        if (part.type == TypeId{}) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const uint32 schema = table_->Find(part.type);
        if (schema == NetSchemaTable::NotFound) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        return parts.TryPushBack(NetObjectPart{.schema = schema});
    }

    if (auto added = TryAddPart(index, part.object, 0, {}, context); !added) {
        return added;
    }

    // 순서가 어긋난 채 보내면 받는 쪽이 다른 타입의 객체에 값을 쓴다.
    if (part.type != TypeId{} && table_->Find(part.type) != parts.Last().schema) {
        DropPart(slots_[index], parts.Last());
        (void)parts.TryPopBack();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 부분 하나의 등록을 푼다. parts에서 빼는 것은 부른 쪽이 한다.
void NetServerReplication::DropPart(Slot& slot, const NetObjectPart& part) noexcept {
    if (part.object.IsNull()) {
        return;
    }

    capture_.Remove(part.object);
    // 먼저 회수된 객체의 Registry 자리는 다른 객체가 쓰고 있을 수 있다. 같은 복제 객체의 새
    // 부분일 수도 있으므로 번호로는 가려내지 못한다.
    if (!capture_.IsSlotUsed(part.object.slot)) {
        indexOf_[part.object.slot] = 0;
    }

    capture_.MarkUsers(part.object); // 다음 패스에 null이 된다
    if (slot.options) {
        // 남기면 같은 객체를 다시 더할 때 옛 타입이 실린다.
        Array<PartType>& types = slot.options->partTypes;
        for (usize entry = 0; entry < types.Size(); ++entry) {
            if (types[entry].object == part.object) {
                (void)types.TryRemoveAtSwap(entry);
                break;
            }
        }
    }
}

bool NetServerReplication::IsValidDesc(const NetObjectDesc& desc) const noexcept {
    return maxObjects_ != 0 && !desc.root.IsNull() && desc.subobjects.Size() < NetMaxObjectParts &&
           (desc.owner == 0 || ConnectionOf(desc.owner) != nullptr) &&
           (desc.controller == 0 || ConnectionOf(desc.controller) != nullptr) &&
           (desc.group.IsNull() || groups_.Contains(desc.group)) && desc.origin.IsValid() &&
           IsValidSchedule(desc.schedule) &&
           (!desc.origin.companion || desc.subobjects.Size() == 1);
}

Result<NetObjectId> NetServerReplication::Register(const NetObjectDesc& desc,
                                                   const NetValueContext& context) noexcept {
    RequireNotSending();
    using Registered = Result<NetObjectId>;
    if (!IsValidDesc(desc)) {
        return Registered::Failure(ErrorCode::InvalidArgument);
    }

    // 타입을 다시 읽지 못해 멈춘 객체를 다시 등록하는 것일 수 있다.
    DropLostObjects(revision_ + 1);
    auto taken = TakeSlot();
    if (!taken) {
        return Registered::Failure(taken.Error());
    }

    const uint32 index = taken.Value();
    if (auto filled = FillSlot(index, desc, context); !filled) {
        ReleaseSlot(index);
        return Registered::Failure(filled.Error());
    }

    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (!connections_[number - 1]) {
            continue;
        }

        Connection& connection = *connections_[number - 1];
        connection.checksRequired =
            connection.checksRequired || IsRequired(slots_[index], connection, index);
        if (InScope(index, number)) {
            Enter(number, index);
        }
    }

    return Registered::Success(NetObjectId(index, slots_[index].generation));
}

Result<void> NetServerReplication::FillSlot(uint32 index, const NetObjectDesc& desc,
                                            const NetValueContext& context) noexcept {
    Slot& slot = slots_[index];
    auto done = slot.parts.TryReserve(desc.subobjects.Size() + 1);
    if (done) {
        done = TryAddPart(index, desc.root, 0, {}, context);
    }

    for (usize number = 0; done && number < desc.subobjects.Size(); ++number) {
        done = TryAddBasePart(index, desc.subobjects[number], context);
    }

    UniquePtr<NetKeptOrigin> origin;
    if (done && !desc.origin.IsNull()) {
        auto made = UniquePtr<NetKeptOrigin>::TryMake(NetAllocator(), NetAllocator());
        done = made ? made.Value()->TryAssign(desc.origin) : Result<void>::Failure(made.Error());
        if (done) {
            origin = Move(made.Value());
        }
    }

    uint32 custom = 0;
    if (done && desc.filter == NetObjectFilter::Custom) {
        auto number = filters_.TryIntern(desc.custom.name);
        done = number ? Result<void>::Success() : Result<void>::Failure(number.Error());
        custom = number ? number.Value() : 0;
    }

    if (done && !desc.group.IsNull()) {
        done = groups_.TryAddUser(desc.group, index);
    }

    if (!done) {
        for (const NetObjectPart& part : slot.parts) {
            DropPart(slot, part);
        }

        slot.parts.Empty();
        return done;
    }

    slot.state = SlotState::Live;
    slot.filter = desc.filter;
    slot.required = desc.required;
    slot.schedule = desc.schedule;
    // 레벨에 놓인 객체를 받는 쪽에서 지우면 되살릴 길이 없다.
    slot.keepWhenOutOfScope = desc.keepWhenOutOfScope || slot.level != 0;
    slot.keptWhenDying = false;
    slot.owner = desc.owner;
    slot.controller = desc.controller;
    slot.group = desc.group;
    slot.origin = Move(origin);
    if (slot.origin) {
        references_->NoteOrigin(slot.origin->Get());
    }

    slot.revision = 0;
    slot.structure = 0;
    slot.baseParts = static_cast<uint16>(slot.parts.Size());
    slot.lastSerial = 0;
    slot.knownBy = 0;
    const bool late = slot.level != 0 && (slot.entry & NetServerLevels::LateEntry) != 0;
    slot.touch = late ? NetTouch::Late : NetTouch::NotJudged;
    interest_.Fill(index, desc.filter == NetObjectFilter::Spatial);
    interest_.SetOwner(index, desc.owner);
    slot.custom = custom;
    slot.customData = desc.custom.data;
    FillFilter(index, NetObjectId(index, slot.generation));
    ++liveCount_;
    return done;
}

NetServerReplication::Slot* NetServerReplication::SlotOf(NetObjectId id) noexcept {
    return IsRegistered(id) ? &slots_[id.Index()] : nullptr;
}

void NetServerReplication::Unregister(NetObjectId id) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr) {
        return;
    }

    if (!slot->keptWhenDying) {
        // 부분과 연결마다의 기록이 있는 동안 한다.
        rpcs_->ReleaseHeld(slot->parts[0].object);
        rpcs_->Seal(id.Index());
    }

    FinishUnregister(id);
}

void NetServerReplication::UnregisterWithLevel(NetObjectId id) noexcept {
    RequireNotSending();
    if (const Slot* slot = SlotOf(id); slot != nullptr) {
        rpcs_->DropHeld(slot->parts[0].object, NetRpcDrop::WithLevel);
        FinishUnregister(id);
    }
}

void NetServerReplication::FinishUnregister(NetObjectId id) noexcept {
    const uint32 index = id.Index();
    Slot* slot = &slots_[index];
    if (slot->level != 0) {
        levels_->NoteEnd(index,
                         slot->keptWhenDying ? NetMemberEnd::Detached : NetMemberEnd::Destroyed);
    }

    ++slot->knownBy; // 아래에서 연결을 도는 동안 자리를 놓지 않는다
    EndSlot(index);
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (connections_[number - 1]) {
            Leave(number, index);
        }
    }

    ReleaseKnown(index);
}

void NetServerReplication::EndSlot(uint32 index) noexcept {
    Slot& slot = slots_[index];
    for (const NetObjectPart& part : slot.parts) {
        DropPart(slot, part);
    }

    ClearSlot(index);
    interest_.Drop(index);
    PutCustom(index, false);
    slot.state = SlotState::Dying;
    --liveCount_;
    ++awaitingCount_;
    if (slot.knownBy == 0) {
        RetireSlot(index);
    }
}

uint8 NetServerReplication::DyingEnd(const Slot& slot) noexcept {
    return static_cast<uint8>(slot.keptWhenDying ? NetRecordEnd::Detached
                                                 : NetRecordEnd::Destroyed);
}

void NetServerReplication::StopReplication(NetObjectId id,
                                           const NetValueContext& context) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr) {
        return;
    }

    // 흐름에 든 것은 놓기 전에 모두 간다. 등록된 동안 넣는다.
    rpcs_->ReleaseHeld(slot->parts[0].object);
    slot->keptWhenDying = slot->level != 0;

    // 마지막 값이 두 쪽에서 같다고 믿지 않는다. 저장된 그대로여도 전체를 보내고 끝낸다.
    EndUntouched(*slot, NetTouch::Resent);
    // 마지막 값은 다음 패스의 순번을 받는다. 그래야 이번 패스를 이미 받은 연결에도 간다.
    const uint32 index = id.Index();
    const uint32 revision = revision_ + 1;
    bool complete = revision < NetRevisionPending;
    // 처음 상태를 다 담지 못한 부분은 남길 값이 없다. 부분 하나를 잃었다고 객체 전체를 없애지는
    // 않는다.
    for (const NetObjectPart& part : slot->parts) {
        if (complete && !part.object.IsNull()) {
            (void)capture_.CaptureNow(part.object, revision, WithReferences(context));
        }
    }

    DropLostObjects(revision);
    slot = SlotOf(id);
    if (slot == nullptr) {
        return; // 루트를 잃었다
    }

    for (const NetObjectPart& part : slot->parts) {
        complete = complete && (part.object.IsNull() || capture_.Find(part.object).IsValid());
    }

    if (!complete) {
        const NetSchema& schema = table_->At(slot->parts[0].schema)->Schema();
        if (slot->keptWhenDying) {
            Log::Error(LogNetRepl,
                       "The last values of object {Index} of {Type} could not be read; clients "
                       "keep the ones they have",
                       index, schema.Name());
        } else {
            Log::Error(LogNetRepl, "Object {Index} of {Type} could not be kept on clients", index,
                       schema.Name());
        }

        Unregister(id);
        return;
    }

    bool restarted = false;
    for (NetObjectPart& part : slot->parts) {
        if (part.object.IsNull()) {
            continue;
        }

        // 부분끼리의 참조는 남으므로 모두 담은 뒤에 번호를 거둔다. 앞에서 뺀 부분을 가리키던 필드는
        // 여기서 다시 읽는다.
        NetFieldMask unread;
        part.last = capture_.Finish(part.object, revision, WithReferences(context), &unread);
        if (slot->options) {
            const NetFieldMask& always = table_->At(part.schema)->Schema().InitialFields();
            for (InitialOnlyFields& entry : slot->options->initialOnly) {
                restarted =
                    (entry.object == part.object && TrySwitch(entry, unread, always)) || restarted;
            }
        }

        const uint32 newest = store_.Revision(part.last);
        slot->revision = newest > slot->revision ? newest : slot->revision;
    }

    for (const NetObjectPart& part : slot->parts) {
        if (!part.object.IsNull()) {
            indexOf_[part.object.slot] = 0;
            capture_.MarkUsers(part.object);
        }
    }

    slot->revision = slot->structure > slot->revision ? slot->structure : slot->revision;
    OpenFields(*slot, revision);
    // 가까움은 남는다. 번호를 기다리는 연결이 마지막 값을 받을지를 그것으로 정한다.
    interest_.Drop(index);
    PutCustom(index, false);
    slot->state = SlotState::Stopping;
    slot->nextStopped = 0;
    (lastStopped_ == 0 ? firstStopped_ : slots_[lastStopped_].nextStopped) = index;
    lastStopped_ = index;
    --liveCount_;
    ++awaitingCount_;
    if (slot->level != 0) {
        levels_->NoteEnd(index, NetMemberEnd::Detached);
    }

    ++slot->knownBy;
    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        Connection* connection = ConnectionOf(number);
        if (connection == nullptr) {
            continue;
        }

        const Record& record = *FindRecord(*connection, index);
        if (record.state == NetRecordState::Creating && !record.everSent) {
            SetPending(*connection, index, false);
            Forget(*connection, index);
        } else if (record.paused) {
            // 범위 밖의 값은 보내지 않는다.
            BeginDestroy(*connection, index, static_cast<uint8>(NetRecordEnd::Detached));
        } else if (record.state != NetRecordState::None) {
            if (restarted && record.state != NetRecordState::Destroying) {
                NextEpoch(RecordOf(*connection, index));
            }

            Refresh(*connection, index);
        }
    }

    ReleaseKnown(index);
}

// 쥐고 있던 상태와 설정을 버린다.
void NetServerReplication::ClearSlot(uint32 index) noexcept {
    Slot& slot = slots_[index];
    EndUntouched(slot, NetTouch::NotJudged);
    for (const NetObjectPart& part : slot.parts) {
        if (part.last.IsValid()) {
            store_.Remove(part.last);
        }
    }

    slot.parts.Empty();
    slot.origin.Reset();
    if (!slot.group.IsNull()) {
        groups_.RemoveUser(slot.group, index);
        slot.group = NetGroupId{};
    }

    if (slot.options) {
        for (const FieldGroup& entry : slot.options->fieldGroups) {
            groups_.RemoveUser(entry.group, index);
        }

        slot.options.Reset();
    }
}

// 풀린 객체를 아는 연결이 더는 없다.
void NetServerReplication::RetireSlot(uint32 index) noexcept {
    ClearSlot(index);
    --awaitingCount_;
    Slot& slot = slots_[index];
    if (slot.level != 0 && (slot.entry & NetServerLevels::LateEntry) == 0) {
        slot.state = SlotState::Held; // 명단의 번호는 레벨과 함께 놓는다
        return;
    }

    slot.level = 0;
    slot.entry = 0;
    ReleaseSlot(index);
}

// 먼저 끝낸 객체의 마지막 값은 나중에 끝낸 것을 가리킬 수 있다. 그 값이 다 전해지기 전에 번호를
// 다시 쓰면 받는 쪽에서 참조가 사라지므로, 끝낸 순서로만 놓는다.
void NetServerReplication::RetireStopped() noexcept {
    while (firstStopped_ != 0 && slots_[firstStopped_].knownBy == 0) {
        const uint32 index = firstStopped_;
        firstStopped_ = slots_[index].nextStopped;
        lastStopped_ = firstStopped_ == 0 ? 0 : lastStopped_;
        RetireSlot(index);
    }
}

Result<void> NetServerReplication::AddSubobject(NetObjectId id, ObjectHandle object,
                                                const NetValueContext& context,
                                                TypeId as) noexcept {
    RequireNotSending();
    DropLostObjects(revision_ + 1); // Register와 같다
    Slot* slot = SlotOf(id);
    // 딸린 것은 Actor와 그 자리만 간다.
    if (slot == nullptr || (slot->origin && slot->origin->Get().companion)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (slot->parts.Size() >= NetMaxObjectParts) {
        return Result<void>::Failure(ErrorCode::CapacityExceeded);
    }

    if (auto reserved = slot->parts.TryEnsureCapacity(slot->parts.Size() + 1); !reserved) {
        return reserved;
    }

    // 살아 있는 것과 겹치지 않는 번호다. 0은 쓰지 않는다.
    uint16 serial = slot->lastSerial;
    for (bool taken = true; taken;) {
        serial = static_cast<uint16>(serial + 1);
        taken = serial == 0;
        for (const NetObjectPart& part : slot->parts) {
            taken = taken || part.serial == serial;
        }
    }

    const uint32 index = id.Index();
    if (auto added = TryAddPart(index, object, serial, as, context); !added) {
        return added;
    }

    if (auto copied = CopyFieldGroups(*slot, slot->parts.Last().schema); !copied) {
        DropPart(*slot, slot->parts.Last());
        (void)slot->parts.TryRemoveAt(slot->parts.Size() - 1);
        return copied;
    }

    // 다음 패스가 처음 상태를 담으면 바뀐 객체가 된다. 구성은 지금부터 달라졌다.
    slot->lastSerial = serial;
    slot->structure = revision_ + 1;
    NoteTouch(index, NetTouch::Structure);
    return Result<void>::Success();
}

// 필드 그룹은 이름으로 정하므로 새 부분의 같은 이름에도 적용한다.
Result<void> NetServerReplication::CopyFieldGroups(Slot& slot, uint32 schema) noexcept {
    if (!slot.options) {
        return Result<void>::Success();
    }

    Array<FieldGroup>& entries = slot.options->fieldGroups;
    for (const FieldGroup& entry : entries) {
        if (entry.schema == schema) {
            return Result<void>::Success(); // 같은 타입의 부분이 이미 있다
        }
    }

    const usize known = entries.Size();
    const Span<const String> names = table_->At(schema)->Schema().Groups();
    if (auto reserved = entries.TryEnsureCapacity(known + names.Size()); !reserved) {
        return reserved;
    }

    for (usize number = 0; number < names.Size(); ++number) {
        for (usize entry = 0; entry < known; ++entry) {
            const FieldGroup from = entries[entry];
            if (table_->At(from.schema)->Schema().Groups()[from.number].View() ==
                names[number].View()) {
                (void)entries.TryPushBack(FieldGroup{
                    .schema = schema, .number = static_cast<uint32>(number), .group = from.group});
                break;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> NetServerReplication::RemoveSubobject(ObjectHandle object) noexcept {
    RequireNotSending();
    const NetObjectId id = Find(object);
    Slot* slot = SlotOf(id);
    if (slot == nullptr || slot->parts[0].object == object) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const uint32 index = id.Index();
    usize number = 1;
    while (!(slot->parts[number].object == object)) {
        ++number;
    }

    DropSubobject(index, number, revision_ + 1);
    return Result<void>::Success();
}

void NetServerReplication::DropSubobject(uint32 index, usize number, uint32 revision) noexcept {
    Slot& slot = slots_[index];
    const ObjectHandle object = slot.parts[number].object;
    const uint32 schema = slot.parts[number].schema;
    DropPart(slot, slot.parts[number]);
    if (number < slot.baseParts) {
        slot.parts[number].object = ObjectHandle{};
    } else {
        (void)slot.parts.TryRemoveAt(number);
    }

    if (slot.options) {
        Array<ClosedFields>& closed = slot.options->closed;
        for (usize entry = 0; entry < closed.Size(); ++entry) {
            if (closed[entry].object == object) {
                (void)closed.TryRemoveAtSwap(entry);
                break;
            }
        }
    }

    DropInitialOnly(slot, object);
    DropFieldGroups(index, schema);
    slot.structure = revision;
    NoteTouch(index, NetTouch::Structure);
    Touch(index);
}

TypeId NetServerReplication::OwnTypeOf(const Slot& slot, ObjectHandle part) noexcept {
    if (slot.options) {
        for (const PartType& entry : slot.options->partTypes) {
            if (entry.object == part) {
                return entry.type;
            }
        }
    }

    return TypeId{};
}

TypeId NetServerReplication::OwnTypeOf(NetObjectId id, ObjectHandle part) const noexcept {
    return IsRegistered(id) ? OwnTypeOf(slots_[id.Index()], part) : TypeId{};
}

// 이 타입의 부분이 더는 없으면 그 필드 그룹 설정도 지운다. 남기면 같은 타입을 다시 더할 때 옛
// 설정이 살아난다.
void NetServerReplication::DropFieldGroups(uint32 index, uint32 schema) noexcept {
    Slot& slot = slots_[index];
    if (!slot.options) {
        return;
    }

    for (const NetObjectPart& part : slot.parts) {
        if (!part.object.IsNull() && part.schema == schema) {
            return;
        }
    }

    Array<FieldGroup>& entries = slot.options->fieldGroups;
    for (usize entry = entries.Size(); entry-- != 0;) {
        if (entries[entry].schema != schema) {
            continue;
        }

        const NetGroupId group = entries[entry].group;
        (void)entries.TryRemoveAtSwap(entry);
        if (!UsesGroup(slot, group)) {
            groups_.RemoveUser(group, index);
        }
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

NetObjectReference NetServerReplication::FindReference(ObjectHandle object) const noexcept {
    const NetObjectId id = Find(object);
    if (id.IsNull()) {
        return NetObjectReference{};
    }

    const Array<NetObjectPart>& parts = slots_[id.Index()].parts;
    uint32 number = 0;
    while (!(parts[number].object == object)) {
        ++number;
    }

    const uint32 serial = parts[number].serial;
    return NetObjectReference{
        .object = id, .part = serial != 0 ? NetObjectReference::AddedPart + serial : number};
}

Result<bool> NetServerReplication::IsPlaced(ObjectHandle object) const noexcept {
    return references_->IsPlaced(object);
}

bool NetServerReplication::HasPart(const NetObjectReference& reference) const noexcept {
    return PartOf(reference) != nullptr;
}

const NetObjectPart*
NetServerReplication::PartOf(const NetObjectReference& reference) const noexcept {
    const Span<const NetObjectPart> parts = Parts(reference.object);
    for (usize number = 0; number < parts.Size(); ++number) {
        const NetObjectPart& part = parts[number];
        if ((part.serial != 0 ? NetObjectReference::AddedPart + part.serial : number) ==
            reference.part) {
            return !part.object.IsNull() ? &part : nullptr;
        }
    }

    return nullptr;
}

bool NetServerReplication::IsRegistered(NetObjectId id) const noexcept {
    return !id.IsNull() && id.Index() < slots_.Size() &&
           slots_[id.Index()].state == SlotState::Live &&
           slots_[id.Index()].generation == id.Generation();
}

Span<const NetObjectPart> NetServerReplication::Parts(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].parts.View() : Span<const NetObjectPart>();
}

NetObjectOrigin NetServerReplication::OriginOf(NetObjectId id) const noexcept {
    const bool has = IsRegistered(id) && slots_[id.Index()].origin;
    return has ? slots_[id.Index()].origin->Get() : NetObjectOrigin{};
}

bool NetServerReplication::IsCompanion(NetObjectId id) const noexcept {
    return IsRegistered(id) && slots_[id.Index()].origin &&
           slots_[id.Index()].origin->Get().companion;
}

uint32 NetServerReplication::OwnerOf(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].owner : 0;
}

NetGroupId NetServerReplication::GroupOf(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].group : NetGroupId{};
}

NetObjectFilter NetServerReplication::FilterOf(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].filter : NetObjectFilter::OwnerOnly;
}

uint32 NetServerReplication::ControllerOf(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].controller : 0;
}

uint64 NetServerReplication::PredictedBitsOf(NetObjectId id) const noexcept {
    uint64 bits = 0;
    if (IsRegistered(id)) {
        for (const NetObjectPart& part : slots_[id.Index()].parts) {
            bits += part.object.IsNull() ? 0 : table_->At(part.schema)->Schema().PredictedBits();
        }
    }

    return bits;
}

bool NetServerReplication::IsInStreamedLevel(NetObjectId id) const noexcept {
    const uint32 level = IsRegistered(id) ? slots_[id.Index()].level : 0;
    return level != 0 && !levels_->IsPersistent(level);
}

void NetServerReplication::Rescope(uint32 connection, uint32 index, bool revealed) noexcept {
    const Slot& slot = slots_[index];
    Connection& target = *ConnectionOf(connection);
    const Record& record = *FindRecord(target, index);
    const bool inScope = InScope(index, connection);
    const bool stopping = slot.state == SlotState::Stopping;
    // 옛 mask나 역할로 쓴 레코드의 확정을 받아들이지 않도록 처음부터 다시 보낸다.
    if (revealed && (inScope || stopping || slot.keepWhenOutOfScope) &&
        (record.state == NetRecordState::Creating || record.state == NetRecordState::Present)) {
        NextEpoch(RecordOf(target, index));
    }

    // 끝내는 중인 객체는 이미 아는 연결에 마지막 값을 보내고 있다. 범위는 더 바뀌지 않는다.
    if (stopping) {
        Refresh(target, index);
        return;
    }

    target.checksRequired = target.checksRequired || IsRequired(slot, target, index);
    interest_.NoteOpened(connection, index);
    FollowScope(connection, index, inScope, NetScopeCause::Gates);
}

Result<void> NetServerReplication::SetOwner(NetObjectId id, uint32 connection) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr || (connection != 0 && ConnectionOf(connection) == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 previous = slot->owner;
    if (previous == connection) {
        return Result<void>::Success();
    }

    slot->owner = connection;
    NoteAudience(id.Index());
    interest_.SetOwner(id.Index(), connection);
    NoteTouch(id.Index(), NetTouch::Owner);
    for (const uint32 number : {previous, connection}) {
        if (ConnectionOf(number) != nullptr) {
            Rescope(number, id.Index(), true);
        }
    }

    return Result<void>::Success();
}

Result<void> NetServerReplication::SetController(NetObjectId id, uint32 connection) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr || (connection != 0 && ConnectionOf(connection) == nullptr)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 previous = slot->controller;
    if (previous == connection) {
        return Result<void>::Success();
    }

    slot->controller = connection;
    NoteTouch(id.Index(), NetTouch::Owner);
    for (const uint32 number : {previous, connection}) {
        if (ConnectionOf(number) != nullptr) {
            Rescope(number, id.Index(), true);
        }
    }

    return Result<void>::Success();
}

bool NetServerReplication::IsValidSchedule(const NetObjectSchedule& schedule) noexcept {
    return math::IsFinite(schedule.priority) && schedule.priority > 0.0f &&
           schedule.minInterval != 0;
}

NetObjectSchedule NetServerReplication::ScheduleOf(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].schedule : NetObjectSchedule{};
}

Result<void> NetServerReplication::SetSchedule(NetObjectId id,
                                               const NetObjectSchedule& schedule) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr || !IsValidSchedule(schedule)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    slot->schedule = schedule;
    return Result<void>::Success();
}

void NetServerReplication::SetViewTargets(uint32 connection,
                                          Span<const NetObjectId> targets) noexcept {
    RequireNotSending();
    Connection* target = ConnectionOf(connection);
    if (target == nullptr) {
        return;
    }

    uint32 before[NetMaxViewTargets] = {};
    uint32 count = 0;
    bool isChanged = false;
    for (uint32 at = 0; at < NetMaxViewTargets; ++at) {
        before[at] = target->viewTargets[at];
        target->viewTargets[at] = 0;
    }

    for (const NetObjectId id : targets) {
        if (IsRegistered(id) && count < NetMaxViewTargets) {
            target->viewTargets[count++] = id.Index();
        }
    }

    for (uint32 at = 0; at < NetMaxViewTargets; ++at) {
        isChanged = isChanged || before[at] != target->viewTargets[at];
    }

    // 보낼 것이 있으면 새 갈래로 옮긴다.
    for (uint32 at = 0; isChanged && at < NetMaxViewTargets; ++at) {
        for (const uint32 index : {before[at], target->viewTargets[at]}) {
            if (index != 0) {
                Refresh(*target, index);
            }
        }
    }

    target->checksRequired = target->checksRequired || isChanged;
}

Result<NetGroupId> NetServerReplication::AddGroup(StringView name) noexcept {
    RequireNotSending();
    return groups_.TryAdd(name, maxGroups_);
}

Result<void> NetServerReplication::RemoveGroup(NetGroupId group) noexcept {
    RequireNotSending();
    return groups_.Remove(group);
}

bool NetServerReplication::HasFieldGroup(const Slot& slot, NetGroupId group) const noexcept {
    if (slot.options) {
        for (const FieldGroup& entry : slot.options->fieldGroups) {
            if (entry.group == group) {
                return true;
            }
        }
    }

    return false;
}

bool NetServerReplication::UsesGroup(const Slot& slot, NetGroupId group) const noexcept {
    return slot.group == group || HasFieldGroup(slot, group);
}

Result<void> NetServerReplication::SetGroupMember(NetGroupId group, uint32 connection,
                                                  bool member) noexcept {
    RequireNotSending();
    if (!groups_.Contains(group) || ConnectionOf(connection) == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (groups_.IsMember(group, connection) == member) {
        return Result<void>::Success();
    }

    if (auto set = groups_.SetMember(group, connection, member); !set) {
        return set;
    }

    groups_.Users(group).ForEach([&](uint32 index) noexcept {
        Rescope(connection, index, HasFieldGroup(slots_[index], group));
    });

    return Result<void>::Success();
}

Result<void> NetServerReplication::SetFilter(NetObjectId id, NetObjectFilter filter,
                                             bool keepWhenOutOfScope, Name customName) noexcept {
    if (!IsRegistered(id)) {
        RequireNotSending();
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    NetObjectAudience audience = AudienceOf(slots_[id.Index()]);
    audience.filter = filter;
    audience.keepWhenOutOfScope = keepWhenOutOfScope;
    audience.custom.name = customName;
    audience.judgeAs = NetObjectId{};
    const auto set = SetAudience(id, audience);
    return set ? Result<void>::Success() : Result<void>::Failure(set.Error());
}

Result<bool> NetServerReplication::SetAudience(NetObjectId id,
                                               const NetObjectAudience& audience) noexcept {
    return ApplyAudience(id, audience, false);
}

Result<bool> NetServerReplication::ApplyAudience(NetObjectId id, const NetObjectAudience& audience,
                                                 bool isNameLost) noexcept {
    using Changed = Result<bool>;
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr || (audience.owner != 0 && ConnectionOf(audience.owner) == nullptr) ||
        (!audience.group.IsNull() && !groups_.Contains(audience.group))) {
        return Changed::Failure(ErrorCode::InvalidArgument);
    }

    const uint32 index = id.Index();
    const Doors before = DoorsOf(*slot);
    const NetGroupId group = before.group;
    const uint32 owner = before.owner;
    const bool keep = audience.keepWhenOutOfScope || slot->level != 0;
    const bool regrouped = group != audience.group;
    const bool refiltered = slot->filter != audience.filter;
    const bool rescoped = refiltered || slot->keepWhenOutOfScope != keep;
    const bool isCustom = audience.filter == NetObjectFilter::Custom;
    // 이름을 적지 못했던 것이면 다시 해 본다.
    const bool isRenamed =
        isCustom && (refiltered || !(filters_.At(slot->custom).name == audience.custom.name));
    const bool isRevalued = slot->customData != audience.custom.data;
    const NetObjectId judge = !isCustom                               ? id
                              : !audience.judgeAs.IsNull()            ? audience.judgeAs
                              : refiltered || isRenamed || isRevalued ? id
                                                                      : slot->judgeAs;
    if (!regrouped && !rescoped && owner == audience.owner && !isRenamed && !isRevalued &&
        judge == slot->judgeAs) {
        return Changed::Success(false);
    }

    if (regrouped && !audience.group.IsNull()) {
        if (auto added = groups_.TryAddUser(audience.group, index); !added) {
            return Changed::Failure(added.Error());
        }
    }

    auto custom = !isRenamed   ? Result<uint32>::Success(isCustom ? slot->custom : 0)
                  : isNameLost ? Result<uint32>::Failure(ErrorCode::OutOfMemory)
                               : filters_.TryIntern(audience.custom.name);
    // 하나씩 바꾸며 범위를 다시 정하면 계속 받을 연결이 그사이에 나간다.
    slot->filter = audience.filter;
    slot->keepWhenOutOfScope = keep;
    slot->owner = audience.owner;
    slot->group = audience.group;
    slot->custom = custom ? custom.Value() : 0;
    slot->customData = audience.custom.data;
    NoteAudience(index);
    interest_.SetOwner(index, audience.owner);
    FollowFilter(index, before);
    if (refiltered || isRenamed || isRevalued || !(judge == slot->judgeAs)) {
        slot->awaitsPlace = slot->awaitsPlace || refiltered;
        FollowCustom(index, isRenamed, judge);
    }

    if (regrouped || rescoped) {
        NoteTouch(index, NetTouch::Group);
    }

    if (regrouped && !group.IsNull() && !HasFieldGroup(*slot, group)) {
        groups_.RemoveUser(group, index);
    }

    if (owner != audience.owner) {
        NoteTouch(index, NetTouch::Owner);
    }

    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (connections_[number - 1]) {
            const bool revealed =
                owner != audience.owner && (number == owner || number == audience.owner);
            Rescope(number, index, revealed);
        }
    }

    return custom ? Changed::Success(true) : Changed::Failure(custom.Error());
}

Result<bool> NetServerReplication::CopyAudience(NetObjectId id, NetObjectId leader) noexcept {
    if (!IsRegistered(leader)) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    // 적지 못한 이름을 빈 이름으로 옮기면 그런 필터가 없다는 틀린 오류가 남는다.
    const Slot& from = slots_[leader.Index()];
    return ApplyAudience(id, AudienceOf(from),
                         from.filter == NetObjectFilter::Custom && from.custom == 0);
}

bool NetServerReplication::HasAudienceOf(NetObjectId id, NetObjectId leader) const noexcept {
    if (!IsRegistered(id) || !IsRegistered(leader)) {
        return false;
    }

    const Slot& slot = slots_[id.Index()];
    const Slot& from = slots_[leader.Index()];
    const bool isCustom = slot.filter == NetObjectFilter::Custom;
    return slot.filter == from.filter && slot.owner == from.owner && slot.group == from.group &&
           slot.keepWhenOutOfScope == (from.keepWhenOutOfScope || slot.level != 0) &&
           slot.custom == from.custom && slot.customData == from.customData &&
           (!isCustom || slot.judgeAs == from.judgeAs);
}

Result<void> NetServerReplication::SetObjectGroup(NetObjectId id, NetGroupId group) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr || (!group.IsNull() && !groups_.Contains(group))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const NetGroupId previous = slot->group;
    if (previous == group) {
        return Result<void>::Success();
    }

    const uint32 index = id.Index();
    if (!group.IsNull()) {
        if (auto added = groups_.TryAddUser(group, index); !added) {
            return added;
        }
    }

    slot->group = group;
    NoteAudience(index);
    NoteTouch(index, NetTouch::Group);
    if (!previous.IsNull() && !HasFieldGroup(*slot, previous)) {
        groups_.RemoveUser(previous, index);
    }

    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (connections_[number - 1]) {
            Rescope(number, index, false);
        }
    }

    return Result<void>::Success();
}

Result<NetServerReplication::SlotOptions*> NetServerReplication::OptionsOf(Slot& slot) noexcept {
    if (!slot.options) {
        auto made = UniquePtr<SlotOptions>::TryMake(NetAllocator(), NetAllocator());
        if (!made) {
            return Result<SlotOptions*>::Failure(made.Error());
        }

        slot.options = Move(made.Value());
    }

    return Result<SlotOptions*>::Success(slot.options.Get());
}

Result<void> NetServerReplication::SetFieldGroup(NetObjectId id, StringView field,
                                                 NetGroupId group) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr || (!group.IsNull() && !groups_.Contains(group))) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto options = OptionsOf(*slot);
    if (!options) {
        return Result<void>::Failure(options.Error());
    }

    // 같은 이름을 쓰는 schema마다 하나다. 이름 하나는 언제나 한 그룹이다.
    Array<FieldGroup>& entries = options.Value()->fieldGroups;
    const auto nameOf = [this](const FieldGroup& entry) noexcept {
        return table_->At(entry.schema)->Schema().Groups()[entry.number].View();
    };
    NetGroupId previous;
    for (const FieldGroup& entry : entries) {
        previous = nameOf(entry) == field ? entry.group : previous;
    }

    if (previous == group && !group.IsNull()) {
        return Result<void>::Success();
    }

    Array<FieldGroup> next(NetAllocator());
    for (const FieldGroup& entry : entries) {
        if (!(nameOf(entry) == field)) {
            if (auto pushed = next.TryPushBack(entry); !pushed) {
                return pushed;
            }
        }
    }

    bool found = false;
    for (usize number = 0; number < slot->parts.Size(); ++number) {
        const uint32 schema = slot->parts[number].schema;
        bool seen = slot->parts[number].object.IsNull();
        for (usize earlier = 0; earlier < number; ++earlier) {
            seen = seen ||
                   (!slot->parts[earlier].object.IsNull() && slot->parts[earlier].schema == schema);
        }

        const Span<const String> names = table_->At(schema)->Schema().Groups();
        for (usize name = 0; !seen && name < names.Size(); ++name) {
            if (!(names[name].View() == field)) {
                continue;
            }

            found = true;
            if (group.IsNull()) {
                continue;
            }

            if (auto pushed = next.TryPushBack(FieldGroup{
                    .schema = schema, .number = static_cast<uint32>(name), .group = group});
                !pushed) {
                return pushed;
            }
        }
    }

    if (!found) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const uint32 index = id.Index();
    if (!group.IsNull()) {
        if (auto added = groups_.TryAddUser(group, index); !added) {
            return added;
        }
    }

    entries = Move(next);
    NoteTouch(index, NetTouch::Group);
    if (!previous.IsNull() && !UsesGroup(*slot, previous)) {
        groups_.RemoveUser(previous, index);
    }

    for (uint32 number = 1; number <= connections_.Size(); ++number) {
        if (connections_[number - 1] &&
            groups_.IsMember(previous, number) != groups_.IsMember(group, number)) {
            Rescope(number, index, true);
        }
    }

    return Result<void>::Success();
}

Result<void> NetServerReplication::SetFieldReplicated(ObjectHandle object, Guid field,
                                                      bool replicated) noexcept {
    RequireNotSending();
    const NetObjectId id = Find(object);
    Slot* slot = SlotOf(id);
    const NetStateRef ref = capture_.Find(object);
    if (slot == nullptr || !ref.IsValid()) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const NetTypeSchema& type = *store_.Type(ref);
    const uint32 number = type.Type().NetFieldIndex(field);
    if (number == NetFieldIndexNone) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    ClosedFields* entry = nullptr;
    if (slot->options) {
        for (ClosedFields& closed : slot->options->closed) {
            entry = closed.object == object ? &closed : entry;
        }
    }

    if (entry == nullptr) {
        if (replicated) {
            return Result<void>::Success();
        }

        auto options = OptionsOf(*slot);
        if (!options) {
            return Result<void>::Failure(options.Error());
        }

        auto pushed = options.Value()->closed.TryEmplaceBack(ClosedFields{.object = object});
        if (!pushed) {
            return Result<void>::Failure(pushed.Error());
        }

        entry = pushed.Value();
    }

    NoteTouch(id.Index(), NetTouch::Group);
    const NetTypeSchema::FieldRange range = type.SchemaFields(number);
    for (uint32 at = range.first; at < range.first + range.count; ++at) {
        if (!replicated) {
            entry->fields.Set(at);
            entry->opening.Clear(at);
        } else if (entry->fields.Test(at)) {
            entry->opening.Set(at);
        }
    }

    if (replicated) {
        Touch(id.Index());
        return Result<void>::Success();
    }

    // 너무 커서 보내지 못하던 객체는 필드를 빼면 갈 수 있다.
    for (const UniquePtr<Connection>& connection : connections_) {
        if (connection && FindRecord(*connection, id.Index())->blocked) {
            Refresh(*connection, id.Index());
        }
    }

    return Result<void>::Success();
}

void NetServerReplication::Resend(uint32 connection, NetObjectId id) noexcept {
    RequireNotSending();
    if (ConnectionOf(connection) != nullptr && IsRegistered(id)) {
        NoteTouch(id.Index(), NetTouch::Resent);
        Rescope(connection, id.Index(), true);
    }
}

Result<uint32> NetServerReplication::VerifyDirty(uint32 portion,
                                                 const NetValueContext& context) noexcept {
    RequireNotSending();
    if (!references_->IsPlacedCurrent()) {
        // 표시를 빠뜨린 것이 아니라 아직 못 했거나, 패스 뒤에 레벨이 바뀌었다. 다음 패스에 본다.
        return Result<uint32>::Success(0);
    }

    const uint32 placed = references_->VerifyPlaced();
    if (context.stats != nullptr) {
        context.stats->Add(StatReplMissedDirty, placed);
    }

    references_->SetChecking(true);
    auto missed = capture_.VerifyDirty(portion, WithReferences(context));
    references_->SetChecking(false);
    return missed ? Result<uint32>::Success(missed.Value() + placed)
                  : Result<uint32>::Failure(missed.Error());
}

void NetServerReplication::Touch(uint32 index) noexcept {
    Slot& slot = slots_[index];
    if (!slot.touched) {
        // TakeSlot이 자리 수만큼 잡아 두었다.
        slot.touched = true;
        (void)touched_.TryPushBack(index);
    }
}

void NetServerReplication::EndUntouched(Slot& slot, NetTouch why) noexcept {
    slot.maybeUntouched = false;
    if (slot.untouched) {
        slot.untouched = false;
        --untouchedCount_;
        slot.touch = why;
    }
}

void NetServerReplication::NoteAudience(uint32 index) noexcept {
    const usize word = index / WordBits;
    audienceChanged_[word] |= uint64{1} << (index % WordBits);
    // 다 꺼내기 전에 지나간 자리를 다시 켤 수 있다.
    audienceNext_ = word < audienceNext_ ? word : audienceNext_;
    hasAudienceChanged_ = true;
    ++audienceMarks_;
}

NetObjectId NetServerReplication::TakeAudienceChanged() noexcept {
    RequireNotSending();
    for (; hasAudienceChanged_ && audienceNext_ < audienceChanged_.Size(); ++audienceNext_) {
        uint64& word = audienceChanged_[audienceNext_];
        while (word != 0) {
            const uint32 index = static_cast<uint32>(audienceNext_ * WordBits) +
                                 platform::PlatformMath::CountTrailingZeros64(word);
            word &= word - 1;
            // 켠 뒤에 등록이 풀렸으면 붙은 것에는 그때 알렸다.
            if (const NetObjectId id = IdAt(index); IsRegistered(id)) {
                return id;
            }
        }
    }

    audienceNext_ = 0;
    hasAudienceChanged_ = false;
    return NetObjectId{};
}

void NetServerReplication::NoteTouch(uint32 index, NetTouch why) noexcept {
    Slot& slot = slots_[index];
    if (slot.maybeUntouched) {
        slot.maybeUntouched = false;
        slot.touch = why;
    }

    if (slot.untouched) {
        EndUntouched(slot, why);
        Touch(index);
    }
}

void NetServerReplication::MarkTouched(NetObjectId id, NetTouch why) noexcept {
    RequireNotSending();
    if (IsRegistered(id)) {
        NoteTouch(id.Index(), why);
    }
}

void NetServerReplication::NoteChanged(uint32 index, NetStateRef part) noexcept {
    Slot& slot = slots_[index];
    if (!slot.untouched) {
        return;
    }

    EndUntouched(slot, NetTouch::Value);
    for (usize number = 0; number < slot.parts.Size(); ++number) {
        if (!slot.parts[number].object.IsNull() && StateOf(slot.parts[number]) == part) {
            slot.touchPart = static_cast<uint16>(number);
        }
    }

    const Span<const uint32> revisions = store_.FieldRevisions(part);
    for (usize field = revisions.Size(); field-- != 0;) {
        slot.touchField =
            revisions[field] == revision_ ? static_cast<uint16>(field) : slot.touchField;
    }
}

void NetServerReplication::SetFirstTouch(NetObjectId id, NetTouch touch, uint32 part,
                                         uint32 field) noexcept {
    RequireNotSending();
    Slot* slot = SlotOf(id);
    if (slot == nullptr || slot->level == 0 || slot->revision != 0 || slot->untouched ||
        slot->maybeUntouched || slot->touch == NetTouch::Late) {
        return;
    }

    const bool grouped =
        !slot->group.IsNull() || (slot->options && (!slot->options->fieldGroups.IsEmpty() ||
                                                    !slot->options->closed.IsEmpty()));
    if (!skipUntouched_) {
        touch = NetTouch::Disabled;
    } else if (touch != NetTouch::None) {
        slot->touchPart = static_cast<uint16>(part);
        slot->touchField = static_cast<uint16>(field);
    } else if (slot->owner != 0 || slot->controller != 0) {
        touch = NetTouch::Owner;
    } else if (grouped) {
        touch = NetTouch::Group;
    } else if (HasResend(*slot)) {
        touch = NetTouch::Resent;
    } else if (LacksBasePart(*slot) || slot->touched) {
        touch = NetTouch::Structure;
    } else {
        slot->maybeUntouched =
            static_cast<bool>(untouchedCandidates_.TryPushBack(uint32{id.Index()}));
        // 처음 상태를 담지 못하면 이 까닭으로 남는다.
        touch = NetTouch::Memory;
    }

    slot->touch = touch;
}

NetTouch NetServerReplication::TouchOf(NetObjectId id) const noexcept {
    return IsRegistered(id) ? slots_[id.Index()].touch : NetTouch::NotJudged;
}

void NetServerReplication::ConfirmUntouched() noexcept {
    for (const uint32 index : untouchedCandidates_) {
        Slot& slot = slots_[index];
        bool complete = slot.maybeUntouched && slot.state == SlotState::Live && !slot.touched;
        slot.maybeUntouched = false;
        for (usize number = 0; complete && number < slot.parts.Size(); ++number) {
            const NetObjectPart& part = slot.parts[number];
            const NetStateRef ref = part.object.IsNull() ? NetStateRef{} : StateOf(part);
            // 필드의 순번이 모두 이 패스의 것이어야, 뒤에 바뀌면 전체가 간다.
            complete = ref.IsValid() && store_.Creation(ref) == revision_;
        }

        if (complete) {
            slot.untouched = true;
            slot.touch = NetTouch::None;
            slot.revision = 0;
            ++untouchedCount_;
            for (const UniquePtr<Connection>& connection : connections_) {
                if (!connection) {
                    continue;
                }

                // 담기 전에 찍었으면 상태를 기다리고 있다. 이제 갈 것이 없다.
                const Record& record = *FindRecord(*connection, index);
                if (record.initial && !NeedsInitial(record, slot)) {
                    EndInitial(*connection, RecordOf(*connection, index));
                }
            }
        }
    }

    untouchedCandidates_.Clear();
}

NetReplicationMemory NetServerReplication::Memory() const noexcept {
    NetJobRunner::RequireOutsideJob("NetServerReplication::Memory was read from a job");
    NetReplicationMemory used;
    used.storeBytes = store_.MemoryBytes() + capture_.MemoryBytes();
    for (const UniquePtr<Connection>& connection : connections_) {
        if (!connection) {
            continue;
        }

        usize words = connection->knownTokens.Capacity() + connection->allowed.Capacity() +
                      connection->known.Capacity();
        for (const PendingObjects& pending : connection->pending) {
            words += pending.bits.Capacity();
        }

        used.connectionBytes += sizeof(Connection) + words * sizeof(uint64) +
                                connection->pages.MemoryBytes() + connection->streams.Capacity() +
                                interest_.ConnectionBytes(connection->number);
    }

    return used;
}

usize NetServerReplication::ObjectBytes() const noexcept {
    const usize numbers = indexOf_.Capacity() + touched_.Capacity() + switching_.Capacity() +
                          untouchedCandidates_.Capacity();
    usize bytes = slots_.Capacity() * sizeof(Slot) +
                  (customs_.Capacity() + changedObjects_.Capacity() + audienceChanged_.Capacity()) *
                      sizeof(uint64) +
                  numbers * sizeof(uint32) + interest_.ObjectBytes();
    for (const Slot& slot : slots_) {
        bytes += slot.parts.Capacity() * sizeof(NetObjectPart);
        bytes += slot.options ? sizeof(SlotOptions) : 0;
        bytes += slot.origin ? sizeof(NetKeptOrigin) : 0;
    }

    return bytes;
}

Result<uint32> NetServerReplication::AddConnection(uint64 firstPacket) noexcept {
    RequireNotSending();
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

    if (auto covered = TryCover(*made.Value(), coveredSlots_); !covered) {
        return Result<uint32>::Failure(covered.Error());
    }

    made.Value()->pages.LimitChunks(pageChunks_);
    if (auto reserved = TryReserveQueues(made.Value()->pages.SlotsAfterTake()); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto reserved = made.Value()->pages.TryReserve(); !reserved) {
        return Result<uint32>::Failure(reserved.Error());
    }

    if (auto ready = made.Value()->history.TryInitialize(); !ready) {
        return Result<uint32>::Failure(ready.Error());
    }

    if (number > connections_.Size()) {
        if (auto grown = connections_.TryResize(number); !grown) {
            return Result<uint32>::Failure(grown.Error());
        }
    }

    if (auto added = rpcs_->TryAddPeer(number); !added) {
        return Result<uint32>::Failure(added.Error());
    }

    if (auto added = levels_->TryAddPeer(number); !added) {
        rpcs_->RemovePeer(number);
        return Result<uint32>::Failure(added.Error());
    }

    if (auto added = interest_.TryAddConnection(number); !added) {
        levels_->RemovePeer(number);
        rpcs_->RemovePeer(number);
        return Result<uint32>::Failure(added.Error());
    }

    made.Value()->firstPacket = firstPacket;
    made.Value()->number = number;
    made.Value()->serial = ++lastConnectionSerial_;
    made.Value()->checksRequired = true;
    made.Value()->queuedRevision = revision_;
    made.Value()->traffic.SetOn(meter_->IsDetailed());
    connections_[number - 1] = Move(made.Value());
    for (uint32 index = 1; index < slots_.Size(); ++index) {
        if (InScope(index, number)) {
            Enter(number, index);
        }
    }

    if (HasFailed(number)) {
        const bool isFull = IsTableFull(number);
        RemoveConnection(number);
        return Result<uint32>::Failure(isFull ? ErrorCode::CapacityExceeded
                                              : ErrorCode::OutOfMemory);
    }

    return Result<uint32>::Success(number);
}

void NetServerReplication::SetLogNumber(uint32 connection, uint32 shown) noexcept {
    RequireNotSending();
    if (Connection* known = ConnectionOf(connection); known != nullptr) {
        known->shown = shown;
    }
}

uint32 NetServerReplication::LogNumberOf(uint32 connection) const noexcept {
    const Connection* known = ConnectionOf(connection);
    return known != nullptr && known->shown != 0 ? known->shown : connection;
}

void NetServerReplication::RemoveConnection(uint32 connection) noexcept {
    RequireNotSending();
    Connection* removed = ConnectionOf(connection);
    if (removed == nullptr) {
        return;
    }

    TakeNotes(*removed);
    rpcs_->RemovePeer(connection); // 남은 것을 범위에서 나간 것으로 세지 않는다
    for (uint32 index = 1; index < slots_.Size(); ++index) {
        Slot& slot = slots_[index];
        // 끝내는 중인 객체에도 남기지 않는다. 다음 연결이 이 번호를 쓴다.
        if (slot.owner == connection) {
            slot.owner = 0;
            NoteAudience(index);
        }

        slot.controller = slot.controller == connection ? 0 : slot.controller;

        if (FindRecord(*removed, index)->state != NetRecordState::None) {
            Forget(*removed, index);
        }
    }

    levels_->RemovePeer(connection);
    groups_.RemoveConnection(connection);
    interest_.RemoveConnection(connection);
    connections_[connection - 1].Reset();
}

// 이 연결이 객체를 안다는 기록을 지운다. 마지막이었으면 풀린 자리를 놓는다.
void NetServerReplication::Forget(Connection& connection, uint32 index) noexcept {
    ClearRecord(connection, index);
    if (slots_[index].level != 0) {
        levels_->NoteForgotten(connection.number, index);
    }

    ReleaseKnown(index);
}

void NetServerReplication::ClearRecord(Connection& connection, uint32 index) noexcept {
    rpcs_->Drop(connection.number, index,
                slots_[index].state == SlotState::Live ? NetRpcDrop::OutOfScope
                                                       : NetRpcDrop::WithObject);
    Record& record = RecordOf(connection, index);
    SetState(connection, index, NetRecordState::None);
    record.everSent = false;
    record.paused = false;
    record.large = false;
    ClearBlocked(connection, index);
    EndInitial(connection, record);
    // 다시 알 때까지 미루면, 레벨을 다시 여는 동안 옛 흐름의 늦은 RPC가 맞는 것으로 보인다.
    StartStream(connection, index);
    ResetIfIdle(connection, index);
}

void NetServerReplication::ResetIfIdle(Connection& connection, uint32 index) noexcept {
    Page& page = *connection.pages.Find(index);
    Record& record = page.records[index % NetRecordPageSlots];
    if (record.state == NetRecordState::None && record.outstanding == 0) {
        record = Record{};
        page.waitingSince[index % NetRecordPageSlots] = 0;
        connection.pages.NoteIdle(index);
    }
}

void NetServerReplication::ReleaseKnown(uint32 index) noexcept {
    Slot& slot = slots_[index];
    if (--slot.knownBy != 0) {
        return;
    }

    if (slot.state == SlotState::Dying) {
        RetireSlot(index);
    } else if (slot.state == SlotState::Stopping) {
        RetireStopped();
    }
}

// 지금까지 보낸 레코드와 끊는다. 그 결말은 회차가 달라 버린다. 회차가 한 바퀴 돌아 옛 결말과
// 겹치려 하면 옛 결말이 모두 올 때까지 멈춘다.
void NetServerReplication::NextEpoch(Record& record) noexcept {
    record.sent = 0;
    record.acked = 0;
    record.inFlight = 0;
    record.rpcsStalled = false;
    if (record.outstanding == 0) {
        record.epochsUsed = 0;
        record.held = false;
    } else if (++record.epochsUsed >= EpochCount) {
        record.held = true;
        record.epochsUsed = EpochCount;
    }

    record.epoch = static_cast<uint8>((record.epoch + 1) % EpochCount);
}

// 앞의 회차가 상대에게 갔을 수 있을 때에만 올린다. 범위의 끝을 드나들기만 해서는 한 바퀴 돌지
// 않는다.
void NetServerReplication::StartStream(Connection& connection, uint32 index) noexcept {
    Record& record = RecordOf(connection, index);
    if (record.streamSent) {
        ++connection.streams[index];
        record.streamSent = false;
    }
}

void NetServerReplication::Enter(uint32 connection, uint32 index) noexcept {
    Connection& target = *ConnectionOf(connection);
    const Record& known = *FindRecord(target, index);
    if (known.state == NetRecordState::Creating || known.state == NetRecordState::Present) {
        RecordOf(target, index).paused = false;
        Refresh(target, index);
        return;
    }

    // 레벨에 놓인 객체는 레벨의 번호가 도착해야 보낸다(OpenBinding).
    if (slots_[index].level != 0 || HasFailed(connection)) {
        return;
    }

    Record* taken = TryTakeRecord(target, index);
    if (taken == nullptr) {
        target.hasFailed = true;
        return;
    }

    Record& record = *taken;

    // 파괴를 보내는 중이었으면 확인을 기다리지 않는다. 받는 쪽은 패킷을 번호 순으로 처리하므로,
    // 파괴가 도착했으면 새로 만들고 사라졌으면 있던 객체에 전체 상태를 쓴다.
    if (record.state == NetRecordState::None) {
        ++slots_[index].knownBy;
    }

    NextEpoch(record);
    StartStream(target, index);
    SetState(target, index, NetRecordState::Creating);
    Refresh(target, index);
}

void NetServerReplication::Leave(uint32 connection, uint32 index) noexcept {
    Connection& target = *ConnectionOf(connection);
    const Record& record = *FindRecord(target, index);
    if (record.state == NetRecordState::Creating && !record.everSent) {
        SetPending(target, index, false);
        Forget(target, index);
        return;
    }

    if (record.state != NetRecordState::Creating && record.state != NetRecordState::Present) {
        return;
    }

    const Slot& slot = slots_[index];
    if (slot.state == SlotState::Live && slot.keepWhenOutOfScope) {
        Pause(target, index);
        ClearBlocked(target, index); // 돌아오면 다시 해 본다
        Refresh(target, index);
        return;
    }

    BeginDestroy(target, index,
                 slot.state == SlotState::Live ? static_cast<uint8>(NetRecordEnd::OutOfScope)
                                               : DyingEnd(slot));
}

void NetServerReplication::BeginDestroy(Connection& connection, uint32 index, uint8 end) noexcept {
    // 없어지는 객체의 마지막 신뢰 RPC는 파괴 레코드가 나른다.
    const bool carries = end == static_cast<uint8>(NetRecordEnd::Destroyed) &&
                         rpcs_->IsSealed(connection.number, index);
    if (!carries) {
        rpcs_->Drop(connection.number, index,
                    end == static_cast<uint8>(NetRecordEnd::OutOfScope) ? NetRpcDrop::OutOfScope
                                                                        : NetRpcDrop::WithObject);
    }

    StartDestroying(connection, index, end);
}

void NetServerReplication::StartDestroying(Connection& connection, uint32 index,
                                           uint8 end) const noexcept {
    Record& record = RecordOf(connection, index);
    NextEpoch(record);
    SetState(connection, index, NetRecordState::Destroying);
    record.end = end;
    record.paused = false;
    record.large = false;
    ClearBlocked(connection, index);
    EndInitial(connection, record);
    SetPending(connection, index, CanSend(record, index));
}

// 받는 쪽은 객체를 이미 갖고 있으므로 만들라고 하지 않는다. 확정 순번 0부터 갱신으로 간다.
void NetServerReplication::OpenBinding(Connection& connection, uint32 index) noexcept {
    Record& record = RecordOf(connection, index);
    ROCKS_ASSERT(record.state == NetRecordState::Binding);
    if (record.end != NotEnded) {
        Forget(connection, index); // 끝을 번호와 함께 들었다
        return;
    }

    // 이 연결이 자리를 알므로 끝난 것이어도 아직 정리되지 않았다.
    const Slot& slot = slots_[index];
    ROCKS_ASSERT(slot.state != SlotState::Held && slot.state != SlotState::Free);
    const bool reaches = Reaches(index, connection.number);
    if (slot.state == SlotState::Dying) {
        StartStream(connection, index); // 붙일 RPC가 있으면 받는 쪽은 회차를 처음 듣는다
        BeginDestroy(connection, index, DyingEnd(slot));
    } else if (slot.state == SlotState::Stopping && !reaches) {
        BeginDestroy(connection, index, static_cast<uint8>(NetRecordEnd::Detached));
    } else {
        // 회차를 두면 이 자리를 쓰던 옛 레코드의 결말이 확정 순번을 올려 전체 상태가 빠진다.
        NextEpoch(record);
        StartStream(connection, index);
        SetState(connection, index, NetRecordState::Present);
        if (!reaches) {
            Pause(connection, index);
        } else if (!NeedsInitial(record, slot)) {
            EndInitial(connection, record); // 손대지 않은 객체에는 레코드가 가지 않는다
        }

        if (slot.state == SlotState::Live) {
            interest_.NoteOpened(connection.number, index);
        }

        Refresh(connection, index);
    }
}

void NetServerReplication::Refresh(Connection& connection, uint32 index,
                                   bool isLosing) const noexcept {
    const Record& record = *FindRecord(connection, index);
    const Slot& slot = slots_[index];
    // 마지막 값과 RPC까지 확인한 연결에는 이제 끊는다고 알린다.
    if (slot.state == SlotState::Stopping && record.state == NetRecordState::Present &&
        record.inFlight == 0 && !record.messageInFlight && !record.held &&
        record.sent >= slot.revision && !rpcs_->HasCalls(connection.number, index)) {
        rpcs_->EndIdle(connection.number, index);
        StartDestroying(connection, index, static_cast<uint8>(NetRecordEnd::Detached));
        return;
    }

    SetPending(connection, index, CanSend(record, index), isLosing);
}

bool NetServerReplication::IsRequired(const Slot& slot, const Connection& connection,
                                      uint32 index) noexcept {
    bool isRequired = slot.required == NetRequired::All || slot.controller == connection.number ||
                      (slot.required == NetRequired::Owner && slot.owner == connection.number);
    for (const uint32 target : connection.viewTargets) {
        isRequired = isRequired || target == index;
    }

    return isRequired;
}

void NetServerReplication::SetPending(Connection& connection, uint32 index, bool on,
                                      bool isLosing) const noexcept {
    const Record& record = *FindRecord(connection, index);
    const Phase phase = record.state == NetRecordState::Destroying     ? Phase::Destroy
                        : record.large                                 ? Phase::Large
                        : IsRequired(slots_[index], connection, index) ? Phase::Required
                                                                       : Phase::Rest;
    const uint64 bit = uint64{1} << (index % WordBits);
    bool wasOn = false;
    for (usize number = 0; number < PhaseCount; ++number) {
        PendingObjects& pending = connection.pending[number];
        uint64& word = pending.bits[index / WordBits];
        const bool was = (word & bit) != 0;
        const bool is = on && number == static_cast<usize>(phase);
        wasOn = wasOn || was;
        word = is ? word | bit : word & ~bit;
        pending.count = pending.count + (is ? 1 : 0) - (was ? 1 : 0);
    }

    if (on && !wasOn && !isLosing) {
        connection.pages.Find(index)->waitingSince[index % NetRecordPageSlots] =
            static_cast<uint16>(revision_);
    }

    connection.isQueueStale = connection.isQueueStale || (on && phase == Phase::Rest);
}

void NetServerReplication::SetBlocked(Connection& connection, uint32 index) noexcept {
    Record& record = RecordOf(connection, index);
    if (!record.blocked) {
        record.blocked = true;
        ++connection.blocked;
        // 쌓아 두면 이 객체 하나 때문에 상한에 닿아 연결이 닫힌다.
        rpcs_->Suspend(connection.number, index, NetRpcDrop::ObjectTooLarge);
    }

    EndInitial(connection, record);
}

void NetServerReplication::ClearBlocked(Connection& connection, uint32 index) noexcept {
    Record& record = RecordOf(connection, index);
    connection.blocked -= record.blocked ? 1 : 0;
    record.blocked = false;
}

void NetServerReplication::Pause(Connection& connection, uint32 index) noexcept {
    Record& record = RecordOf(connection, index);
    record.paused = true;
    rpcs_->Suspend(connection.number, index, NetRpcDrop::OutOfScope);
    EndInitial(connection, record);
}

bool NetServerReplication::IsRequiredFor(uint32 connection, NetObjectId id) const noexcept {
    const Connection* target = ConnectionOf(connection);
    return target != nullptr && IsRegistered(id) &&
           IsRequired(slots_[id.Index()], *target, id.Index());
}

uint32 NetServerReplication::SentRevision(uint32 connection, NetObjectId id) const noexcept {
    const Connection* target = ConnectionOf(connection);
    RequireReadable(target);
    const Record* record =
        target != nullptr && IsRegistered(id) ? FindRecord(*target, id.Index()) : nullptr;
    return record != nullptr ? record->sent : 0;
}

NetRecordState NetServerReplication::RecordState(uint32 connection, NetObjectId id) const noexcept {
    const Connection* target = ConnectionOf(connection);
    RequireReadable(target);
    if (target == nullptr || id.IsNull() || id.Index() >= slots_.Size() ||
        slots_[id.Index()].generation != id.Generation()) {
        return NetRecordState::None;
    }

    const Record* record = FindRecord(*target, id.Index());
    if (record == nullptr) {
        return NetRecordState::None;
    }

    return record->paused ? NetRecordState::Paused : record->state;
}

NetRpcPeer NetServerReplication::RpcPeerOf(uint32 connection, NetObjectId id) const noexcept {
    const NetRecordState state = RecordState(connection, id);
    if (state == NetRecordState::None) {
        return NetRpcPeer{};
    }

    const Connection& target = *ConnectionOf(connection);
    const Record& record = *FindRecord(target, id.Index());
    // 멈춘 동안 바뀐 역할은 돌아올 때 간다.
    return NetRpcPeer{.state = state,
                      .stream = target.streams[id.Index()],
                      .owned = slots_[id.Index()].owner == connection,
                      .roleConfirmed = state == NetRecordState::Present && !CarriesRole(record)};
}

bool NetServerReplication::IsSettled(uint32 connection) const noexcept {
    const Connection* target = ConnectionOf(connection);
    RequireReadable(target);
    if (target == nullptr) {
        return true;
    }

    if (target->outstanding != 0 || target->blocked != 0 || !levels_->IsSettled(connection)) {
        return false;
    }

    for (const PendingObjects& pending : target->pending) {
        if (pending.count != 0) {
            return false;
        }
    }

    return true;
}

} // namespace rocks::net
