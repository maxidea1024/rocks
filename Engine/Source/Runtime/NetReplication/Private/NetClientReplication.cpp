#include "NetClientReferences.h"
#include "NetClientWriteGuard.h"
#include "NetCompareReferences.h"
#include "NetCorruptRead.h"
#include "NetFieldChange.h"
#include "NetReplicationLog.h"
#include "NetRpcInbox.h"
#include "NetStateWire.h"
#include "NetSumReferences.h"
#include "NetTimedFields.h"

#include <Core/Containers/InlineArray.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetRpcStats.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::net {

namespace {

// TakeMismatch를 기다리는 객체의 상한이다.
constexpr usize MaxMismatches = 1024;

// indexOf_를 늘리는 단위다.
constexpr usize LiveIndexGrowth = 1024;

void Count(const NetValueContext& context, const NetStat& stat) noexcept {
    if (context.stats != nullptr) {
        context.stats->Add(stat);
    }
}

} // namespace

struct NetClientReplication::Structure {
    struct Added {
        uint32 serial = 0;
        uint32 schema = 0;
        TypeId type{};
    };

    NetFieldMask removed{}; // 빠진 기본 subobject. bit 0이 부분 1이다
    InlineArray<Added, NetMaxObjectParts> added;
};

NetClientReplication::Slot::Slot() noexcept : parts(NetAllocator()) {
}

NetClientReplication::NetClientReplication(ObjectRegistry& registry,
                                           const ObjectAccessContext& access, NetObjectHost& host,
                                           const NetSchemaTable& table,
                                           const NetClientReplicationDesc& desc) noexcept
    : registry_(&registry), access_(access), host_(&host), table_(&table), placed_(desc.placed),
      targets_(NetAllocator()), pages_(NetAllocator()), indexOf_(NetAllocator()),
      queue_(NetAllocator()), removals_(NetAllocator()), reportedOverwrites_(NetAllocator()),
      reportedSuppressions_(NetAllocator()), reportedCopies_(NetAllocator()),
      mismatches_(NetAllocator()), sumScratch_(NetAllocator()), waitStack_(NetAllocator()),
      waitVisited_(NetAllocator()), candidates_(NetAllocator()), placementType_(desc.placementType),
      partPlacementType_(desc.partPlacementType), maxObjects_(desc.maxObjects),
      maxNewNames_(desc.maxNewNames), worldEpoch_(desc.worldEpoch),
      recordGuards_(desc.recordGuards), checksum_(desc.checksum), verifyPlaced_(desc.verifyPlaced),
      levels_(*this) {
    if (desc.warnClientWrites) {
        AttachWriteGuard();
    }
}

NetClientReplication::~NetClientReplication() {
    const Working working(*this);
    UnwatchAll();
}

NetClientReplication::Working::Working(NetClientReplication& owner) noexcept : owner_(owner) {
    if (owner.working_) {
        platform::Fatal("NetClientReplication was changed from a function that it called");
    }

    owner.working_ = true;
}

NetClientReplication::Working::~Working() {
    // 도는 동안 게임 코드가 내린 레벨이다.
    owner_.levels_.FinishRemovals();
    owner_.working_ = false;
    if (owner_.endsPrediction_) {
        owner_.EndPrediction();
    }
}

// 묶음 안이면 통지가 뒤로 밀려 순서가 깨진다.
void NetClientReplication::RequireOutsideNotifyGroup() const noexcept {
    if (registry_->IsInNotifyGroup()) {
        platform::Fatal("NetClientReplication was changed inside a NotifyGroup");
    }
}

const NetClientReplication::Slot* NetClientReplication::SlotAt(uint32 index) const noexcept {
    const uint32 page = index / PageSlots;
    return page < pages_.Size() && pages_[page] ? &pages_[page]->slots[index % PageSlots] : nullptr;
}

const NetClientReplication::Slot* NetClientReplication::FindSlot(uint32 index) const noexcept {
    const Slot* slot = SlotAt(index);
    return slot == nullptr || slot->parts.IsEmpty() || slot->kept || slot->stale ? nullptr : slot;
}

NetClientReplication::Slot* NetClientReplication::FindStale(uint32 index) noexcept {
    auto* slot = const_cast<Slot*>(SlotAt(index));
    return slot != nullptr && slot->stale ? slot : nullptr;
}

NetClientReplication::Slot* NetClientReplication::FindSlot(uint32 index) noexcept {
    return const_cast<Slot*>(static_cast<const NetClientReplication*>(this)->FindSlot(index));
}

Result<NetClientReplication::Slot*> NetClientReplication::TrySlot(uint32 index) noexcept {
    const uint32 page = index / PageSlots;
    if (page >= pages_.Size()) {
        if (auto grown = pages_.TryResize(page + 1); !grown) {
            return Result<Slot*>::Failure(grown.Error());
        }
    }

    if (!pages_[page]) {
        auto made = UniquePtr<Page>::TryMake(NetAllocator());
        if (!made) {
            return Result<Slot*>::Failure(made.Error());
        }

        pages_[page] = Move(made.Value());
    }

    return Result<Slot*>::Success(&pages_[page]->slots[index % PageSlots]);
}

NetValueContext NetClientReplication::ForComparing() const noexcept {
    return NetValueContext{.references = compareReferences_.Get()};
}

NetValueContext
NetClientReplication::WithReferences(const NetValueContext& context) const noexcept {
    NetValueContext own = context;
    own.references = references_.Get();
    return own;
}

ObjectHandle NetClientReplication::Find(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && slot->parts[0].made
               ? store_.Object(slot->parts[0].ref)
               : ObjectHandle{};
}

ObjectHandle NetClientReplication::Find(const NetObjectReference& reference) const noexcept {
    const Slot* slot = SlotAt(reference.object.Index());
    if (slot == nullptr || slot->generation != reference.object.Generation()) {
        return ObjectHandle{};
    }

    for (usize number = 0; number < slot->parts.Size(); ++number) {
        const Part& part = slot->parts[number];
        if (part.made && PartNumber(*slot, number) == reference.part) {
            return slot->kept ? part.kept : store_.Object(part.ref);
        }
    }

    return ObjectHandle{};
}

NetObjectReference NetClientReplication::FindLive(ObjectHandle object) const noexcept {
    if (object.IsNull()) {
        return NetObjectReference{};
    }

    if (object.slot < indexOf_.Size()) {
        const uint32 index = indexOf_[object.slot];
        const Slot* slot = FindSlot(index);
        for (usize number = 0; slot != nullptr && number < slot->parts.Size(); ++number) {
            const Part& part = slot->parts[number];
            if (part.made && store_.Object(part.ref) == object) {
                return slot->detaching || slot->doomed
                           ? NetObjectReference{}
                           : NetObjectReference{.object = NetObjectId(index, slot->generation),
                                                .part = PartNumber(*slot, number)};
            }
        }
    }

    const NetObjectReference found = indexPartial_ ? FindReference(object) : NetObjectReference{};
    const Slot* slot = found.IsNull() ? nullptr : FindSlot(found.object.Index());
    return slot != nullptr && !slot->detaching && !slot->doomed ? found : NetObjectReference{};
}

SharedPtr<const NetTypeSchema>
NetClientReplication::TypeOf(const NetObjectReference& reference) const noexcept {
    const Slot* slot = FindSlot(reference.object.Index());
    if (slot == nullptr || slot->generation != reference.object.Generation()) {
        return {};
    }

    for (usize number = 0; number < slot->parts.Size(); ++number) {
        const Part& part = slot->parts[number];
        if (part.made && PartNumber(*slot, number) == reference.part) {
            return store_.Type(part.ref);
        }
    }

    return {};
}

void NetClientReplication::SetMade(uint32 index, NetStateRef ref, ObjectHandle object) noexcept {
    store_.SetObject(ref, object);
    if (object.slot >= indexOf_.Size() &&
        !indexOf_.TryResize((object.slot / LiveIndexGrowth + 1) * LiveIndexGrowth)) {
        indexPartial_ = true;
        return;
    }

    indexOf_[object.slot] = index;
}

uint32 NetClientReplication::PartNumber(const Slot& slot, usize part) noexcept {
    return part < slot.baseParts ? static_cast<uint32>(part)
                                 : NetObjectReference::AddedPart + slot.parts[part].serial;
}

const NetClientReplication::Part* NetClientReplication::FindPart(const Slot& slot,
                                                                 uint32 number) noexcept {
    for (usize part = 0; part < slot.parts.Size(); ++part) {
        if (PartNumber(slot, part) == number) {
            return &slot.parts[part];
        }
    }

    return nullptr;
}

NetStateRef NetClientReplication::StateOf(NetObjectId id, usize part) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && part < slot->parts.Size()
               ? slot->parts[part].ref
               : NetStateRef{};
}

NetStateRef NetClientReplication::StateOf(const NetObjectReference& reference) const noexcept {
    const Slot* slot = FindSlot(reference.object.Index());
    const Part* part = slot != nullptr && slot->generation == reference.object.Generation()
                           ? FindPart(*slot, reference.part)
                           : nullptr;
    return part != nullptr ? part->ref : NetStateRef{};
}

bool NetClientReplication::HasReceived(NetObjectId id, ObjectHandle object,
                                       Span<const PathStep> path) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    if (slot == nullptr || slot->generation != id.Generation() || object.IsNull()) {
        return false;
    }

    for (const Part& part : slot->parts) {
        if (part.ref.IsValid() && store_.Object(part.ref) == object) {
            const usize field = store_.Type(part.ref)->FindField(path);
            return field != NetTypeSchema::NoField && store_.FieldRevisions(part.ref)[field] != 0;
        }
    }

    return false;
}

bool NetClientReplication::IsWaitingFor(NetObjectId id, ObjectHandle object,
                                        Span<const PathStep> path,
                                        const Guid& entity) const noexcept {
    if (!references_ || !HasReceived(id, object, path)) {
        return false;
    }

    bool waits = false;
    for (const Part& part : FindSlot(id.Index())->parts) {
        if (!part.ref.IsValid() || store_.Object(part.ref) != object) {
            continue;
        }

        const usize wanted = store_.Type(part.ref)->FindField(path);
        uses_.VisitTargets(part.ref, [&](uint32 field, const NetReferenceTarget& target) noexcept {
            if (field == wanted && target.missing && target.placed) {
                const NetPlacedNames& names = references_->PlacedNames();
                waits =
                    waits || names.At(NetReferenceTarget::PartOf(target.key)).name.entity == entity;
            }
        });
    }

    return waits;
}

bool NetClientReplication::IsUnresolved(NetObjectId id, const Guid& field) const noexcept {
    const NetStateRef ref = StateOf(id);
    if (!ref.IsValid()) {
        return false;
    }

    const NetTypeSchema& type = *store_.Type(ref);
    const uint32 number = type.Type().NetFieldIndex(field);
    if (number == NetFieldIndexNone) {
        return false;
    }

    const NetTypeSchema::FieldRange range = type.SchemaFields(number);
    bool unresolved = false;
    uses_.VisitTargets(ref, [&](uint32 at, const NetReferenceTarget& target) noexcept {
        unresolved =
            unresolved || (at >= range.first && at < range.first + range.count && target.missing);
    });
    return unresolved;
}

bool NetClientReplication::IsWaitingForAsset(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && !slot->spawned &&
           !slot->discarded && !slot->doomed && slot->waitingAsset;
}

Result<void> NetClientReplication::ListWaitingForAsset(Array<NetObjectId>& out) const noexcept {
    for (const uint32 index : queue_) {
        const Slot* slot = FindSlot(index);
        const NetObjectId id =
            slot != nullptr ? NetObjectId(index, slot->generation) : NetObjectId{};
        if (!IsWaitingForAsset(id)) {
            continue;
        }

        if (auto added = out.TryPushBack(id); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

NetObjectOrigin NetClientReplication::OriginOf(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() ? OriginOf(slot->origin)
                                                                  : NetObjectOrigin{};
}

NetRole NetClientReplication::RoleOf(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() ? RoleFor(slot->controlling)
                                                                  : NetRole::None;
}

bool NetClientReplication::IsOwned(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && slot->owned;
}

Optional<uint8> NetClientReplication::StreamOf(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && slot->hasStream &&
                   !slot->detaching && !slot->doomed
               ? Optional<uint8>(slot->stream)
               : Optional<uint8>();
}

usize NetClientReplication::PartCount(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() ? slot->parts.Size() : 0;
}

NetObjectId NetClientReplication::TakeMismatch() noexcept {
    while (!mismatches_.IsEmpty()) {
        const NetObjectId id = mismatches_.Last();
        (void)mismatches_.TryPopBack();
        mismatchesFull_ = false;
        const Slot* slot = FindSlot(id.Index());
        if (slot != nullptr && slot->generation == id.Generation() && slot->mismatched &&
            !slot->doomed) {
            return id; // 그사이 없어졌거나 전체 상태를 받은 것은 건너뛴다
        }
    }

    return NetObjectId{};
}

void NetClientReplication::ReturnMismatch(NetObjectId id) noexcept {
    // 꺼낸 자리가 남아 있다.
    (void)mismatches_.TryPushBack(id);
}

Result<bool> NetClientReplication::OpenState(NetBitReader& reader, uint32 oldest,
                                             const NetValueContext& context) noexcept {
    if (auto ready = TryPrepare(); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    rpcs_->SetStats(context.stats);
    const NetStateHeader header = ReadStateHeader(reader);
    if (reader.HasFailed()) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    if (header.worldEpoch != (worldEpoch_ & NetWorldEpochMask)) {
        Count(context, StatReplEpochSkipped);
        return Result<bool>::Success(false);
    }

    // 번호의 폭은 세션 내내 같다.
    if (header.revision < oldest || (indexBits_ != 0 && header.indexBits != indexBits_)) {
        reader.MarkFailed();
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    indexBits_ = header.indexBits;
    references_->SetIndexBits(indexBits_);
    readRevision_ = header.revision;
    readServerTick_ = header.serverTick;
    stepRevision_ = header.revision;
    if (header.revision >= lastRevision_) {
        lastRevision_ = header.revision;
        lastServerTick_ = header.serverTick;
    }

    return Result<bool>::Success(true);
}

Result<void> NetClientReplication::TryPrepare() noexcept {
    if (!references_) {
        auto made = UniquePtr<NetClientReferences>::TryMake(
            NetAllocator(), *this, *registry_, access_, placed_, maxObjects_, maxNewNames_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        references_ = Move(made.Value());
    }

    if (!sumReferences_) {
        auto made = UniquePtr<NetSumReferences>::TryMake(NetAllocator(), registry_->Names(),
                                                         references_->PlacedNames());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        sumReferences_ = Move(made.Value());
    }

    if (!compareReferences_) {
        auto made = UniquePtr<NetCompareReferences>::TryMake(NetAllocator(), registry_->Names());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        compareReferences_ = Move(made.Value());
    }

    if (auto ready = TryPrepareRpcMeter(); !ready) {
        return ready;
    }

    if (!rpcs_) {
        auto made = UniquePtr<NetRpcInbox>::TryMake(NetAllocator(), *this);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        rpcs_ = Move(made.Value());
    }

    return Result<void>::Success();
}

Result<void> NetClientReplication::ReadState(NetBitReader& reader,
                                             const NetValueContext& given) noexcept {
    const Working working(*this);
    RequireOutsideNotifyGroup();
    if (failure_ != ErrorCode::None) {
        return Result<void>::Failure(failure_);
    }

    ++frame_;
    stepRevision_ = 0; // 머리를 읽으면 정해진다
    // 패킷은 번호 순으로만 온다.
    auto opened = OpenState(reader, lastRevision_, given);
    if (!opened) {
        return CloseRead(Result<void>::Failure(opened.Error()), given);
    }

    const NetValueContext context = WithReferences(given);
    return opened.Value() ? CloseRead(ReadRecords(reader, context), context)
                          : Result<void>::Success();
}

Result<void> NetClientReplication::ReadMessage(Span<const uint8> message,
                                               const NetValueContext& given) noexcept {
    const Working working(*this);
    RequireOutsideNotifyGroup();
    if (failure_ != ErrorCode::None) {
        return Result<void>::Failure(failure_);
    }

    ++frame_;
    stepRevision_ = 0;
    NetBitReader reader(message);
    const auto kind = static_cast<uint8>(reader.ReadBits(NetBitsPerByte));
    if (kind == NetLevelBlockMessageKind || kind == NetLevelClosedMessageKind ||
        kind == NetLevelReloadMessageKind) {
        if (auto ready = TryPrepare(); !ready) {
            return CloseRead(Move(ready), given);
        }

        rpcs_->SetStats(given.stats);
        const NetValueContext context = WithReferences(given);
        return CloseRead(levels_.Read(kind, reader, context), context);
    }

    if (kind == NetRpcMessageKind) {
        if (auto ready = TryPrepare(); !ready) {
            return CloseRead(Move(ready), given);
        }

        rpcs_->SetStats(given.stats);
        const NetValueContext context = WithReferences(given);
        return CloseRead(ReadRpc(reader, context), context);
    }

    if (kind != NetLargeRecordMessageKind) {
        return CloseRead(Corrupt(reader), given);
    }

    // 메시지는 그 뒤에 보낸 패킷보다 늦게 다 올 수 있다.
    auto opened = OpenState(reader, 0, given);
    if (!opened) {
        return CloseRead(Result<void>::Failure(opened.Error()), given);
    }

    const NetValueContext context = WithReferences(given);
    return opened.Value() ? CloseRead(ReadLargeRecord(reader, context), context)
                          : Result<void>::Success();
}

Result<void> NetClientReplication::ReadRpc(NetBitReader& reader,
                                           const NetValueContext& context) noexcept {
    const NetRpcHeader header = ReadRpcHeader(reader);
    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    if (header.worldEpoch != (worldEpoch_ & NetWorldEpochMask)) {
        Count(context, StatRpcEpochSkipped);
        return Result<void>::Success();
    }

    // 서버는 객체를 확인받은 뒤에만 보낸다. 그러므로 폭을 이미 안다.
    if (header.indexBits != indexBits_) {
        return Corrupt(reader);
    }

    uint32 serverTick = 0;
    const NetRpcItem item = ReadRpcMessage(reader, indexBits_, maxObjects_, &serverTick);
    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    const Slot* slot = FindSlot(item.object.Index());
    const bool mine =
        slot != nullptr && slot->generation == item.object.Generation() && !slot->detaching;
    return rpcs_->ReadLarge(reader, item, mine ? slot : nullptr, serverTick);
}

Result<void> NetClientReplication::CloseRead(Result<void> read,
                                             const NetValueContext& context) noexcept {
    if (!read && read.Error() != ErrorCode::OutOfMemory) {
        // 앞 레코드는 이미 상태에 섞였다. 틀린 상대가 보낸 값으로 게임 코드를 돌리지 않는다.
        failure_ = read.Error();
        return read;
    }

    ApplyGroup(Reach::All, context);
    return read;
}

Result<void> NetClientReplication::ReadLargeRecord(NetBitReader& reader,
                                                   const NetValueContext& context) noexcept {
    const auto kind = static_cast<NetRecordKind>(reader.ReadBits(NetRecordKindBits));
    const auto index = static_cast<uint32>(reader.ReadBits(indexBits_));
    if (reader.HasFailed() || index == 0 || index >= maxObjects_ ||
        (kind != NetRecordKind::Create && kind != NetRecordKind::Update)) {
        return Corrupt(reader);
    }

    if (auto read = ReadObject(reader, index, kind == NetRecordKind::Create, context); !read) {
        return read;
    }

    reader.AlignToByte();
    return reader.HasFailed() || reader.RemainingBits() != 0 ? Corrupt(reader)
                                                             : Result<void>::Success();
}

Result<void> NetClientReplication::ReadRecords(NetBitReader& reader,
                                               const NetValueContext& context) noexcept {
    // byte 끝을 채우는 0은 End와 같다.
    while (reader.RemainingBits() >= NetRecordKindBits) {
        const auto kind = static_cast<NetRecordKind>(reader.ReadBits(NetRecordKindBits));
        if (kind == NetRecordKind::End) {
            break;
        }

        const auto index = static_cast<uint32>(reader.ReadBits(indexBits_));
        if (reader.HasFailed() || index == 0 || index >= maxObjects_) {
            return Corrupt(reader);
        }

        auto read = kind == NetRecordKind::Destroy
                        ? ReadDestroy(reader, index, context)
                        : ReadObject(reader, index, kind == NetRecordKind::Create, context);
        if (!read) {
            return read;
        }
    }

    reader.AlignToByte();
    return reader.HasFailed() || reader.RemainingBits() != 0 ? Corrupt(reader)
                                                             : Result<void>::Success();
}

Result<void> NetClientReplication::ReadObject(NetBitReader& reader, uint32 index, bool create,
                                              const NetValueContext& context) noexcept {
    if (Slot* stale = FindStale(index); stale != nullptr) {
        return ReadStale(reader, index, *stale, create, context);
    }

    // 상태에 쓴 것과 없앤 것을 잊지 않도록 자리를 먼저 잡는다.
    if (auto reserved = queue_.TryEnsureCapacity(liveCount_ + 1); !reserved) {
        return reserved;
    }

    if (auto reserved = candidates_.TryEnsureCapacity(liveCount_ + 1); !reserved) {
        return reserved;
    }

    const Slot* known = FindSlot(index);
    const usize removable = 1 + (known != nullptr ? known->parts.Size() : 0);
    if (auto reserved = removals_.TryEnsureCapacity(removals_.Size() + removable + doomedCount_);
        !reserved) {
        return reserved;
    }

    Slot* updated = FindSlot(index);
    if (!create && (updated == nullptr || updated->detaching || updated->doomed)) {
        return Corrupt(reader);
    }

    auto read =
        create ? ReadCreate(reader, index, context) : ReadUpdate(reader, index, *updated, context);
    Slot* slot = FindSlot(index);
    if (slot == nullptr) {
        return read;
    }

    // 중간에 멈춘 레코드는 다시 온다. 그때까지 새 부분은 처음 상태가 모자란다.
    for (Part& part : slot->parts) {
        part.received = part.received || static_cast<bool>(read);
    }

    // 갱신이 중간에 멈췄어도 이미 상태에 쓴 필드는 옮긴다.
    Enqueue(index, *slot);
    return read;
}

void NetClientReplication::Enqueue(uint32 index, Slot& slot) noexcept {
    if (!slot.queued) {
        slot.queued = true;
        (void)queue_.TryPushBack(index);
    }
}

void NetClientReplication::RewriteUsers(const NetObjectReference& target) noexcept {
    ++progress_;
    uses_.VisitUsers(NetReferenceTarget::KeyOf(target), [&](const NetReferenceUser& user) noexcept {
        store_.MarkDirty(user.state, NetTypeSchema::FieldRange{.first = user.field, .count = 1});
        Enqueue(user.owner, *FindSlot(user.owner));
    });
}

void NetClientReplication::RewritePartUsers(NetObjectId id, const Slot& slot) noexcept {
    for (usize number = 0; number < slot.parts.Size(); ++number) {
        if (slot.parts[number].made) {
            RewriteUsers(NetObjectReference{.object = id, .part = PartNumber(slot, number)});
        }
    }
}

bool NetClientReplication::MustApplyBeforeReuse(const Slot& slot) noexcept {
    if (slot.detaching) {
        return true; // 두 객체의 상태를 한 자리에 둘 수 없다
    }

    // 놓은 객체의 번호다. 앞 frame부터 기다리는 떼어 낼 객체의 값에 이 번호가 남아 있을 수 있다. 새
    // 객체가 오면 null이 되므로 그 전에 한 번 더 쓴다. 이번 frame에 떼어 내는 객체에는 없다. 서버는
    // 끝낸 순서로만 번호를 다시 쓴다. frame마다 한 번이면 된다.
    if (!slot.kept || lookedIn_ == frame_) {
        return false;
    }

    lookedIn_ = frame_;
    for (const uint32 index : queue_) {
        const Slot& waiting = *FindSlot(index);
        if (waiting.detaching && waiting.detachedIn != frame_) {
            return true;
        }
    }

    return false;
}

bool NetClientReplication::IsOriginSound(const NetObjectOrigin& origin,
                                         Span<const uint32> schemas) const noexcept {
    if (!origin.companion) {
        return true;
    }

    // 딸린 것은 Actor와 그 자리뿐이다. 그 밖의 부분을 받으면 이쪽이 따로 돌리는 것을 덮는다.
    const auto isPlacement = [this](uint32 schema) noexcept {
        return table_->At(schema)->Type().Id() == placementType_;
    };
    return schemas.Size() == 2 &&
           (placementType_ == TypeId{} || (!isPlacement(schemas[0]) && isPlacement(schemas[1])));
}

Result<void> NetClientReplication::ReadCreate(NetBitReader& reader, uint32 index,
                                              const NetValueContext& context) noexcept {
    NetRecordGuardReader guard(reader, recordGuards_);
    const auto generation = static_cast<uint8>(reader.ReadBits(NetObjectId::GenerationBits));
    const auto stream = static_cast<uint8>(reader.ReadBits(NetRpcStreamBits));
    const bool owned = reader.ReadBool();
    const bool controlling = reader.ReadBool();
    UniquePtr<NetKeptOrigin> origin;
    if (reader.ReadBool()) {
        auto read = references_->ReadOrigin(reader);
        if (!read) {
            return Result<void>::Failure(read.Error());
        }

        origin = Move(read.Value());
    }

    const auto baseParts = static_cast<uint32>(reader.ReadBounded(NetMaxObjectParts - 1)) + 1;
    if (reader.HasFailed() || table_->Count() == 0) {
        return Corrupt(reader);
    }

    InlineArray<uint32, NetMaxObjectParts> schemas;
    for (uint32 part = 0; part < baseParts; ++part) {
        schemas.PushBack(static_cast<uint32>(reader.ReadBounded(table_->Count() - 1)));
    }

    Structure structure;
    if (reader.ReadBool()) {
        if (auto read = ReadStructure(reader, baseParts, structure); !read) {
            return read;
        }
    }

    if (reader.HasFailed() || (origin && !IsOriginSound(origin->Get(), schemas.View()))) {
        return Corrupt(reader);
    }

    auto place = TrySlot(index);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    Slot& slot = *place.Value();
    if (slot.doomed && slot.generation == generation) {
        // 범위에서 나갔다가 바로 돌아왔다. 파괴를 잃은 때처럼 있던 객체에 전체 상태를 쓴다. 앞의
        // RPC도 그 객체에서 돈다.
        slot.doomed = false;
        --doomedCount_;
        NoteStep("came back", NetObjectId(index, generation));
    } else if (slot.doomed) {
        // NetStarted가 한 번도 오지 않은 사이에 서버가 번호를 다시 썼다. 더 기다릴 때가 없다.
        // 나머지의 부모는 뒤의 패킷에 있을 수 있다.
        orphans_ = Orphans::One;
        orphan_ = index;
        ApplyGroup(Reach::All, context);
        orphans_ = Orphans::None;
        if (slot.doomed) {
            EndDoomed(index, slot);
            TellRemovals();
        }
    }

    if (MustApplyBeforeReuse(slot)) {
        ApplyGroup(Reach::All, context);
        if (slot.detaching) {
            MarkForced(index);
            ForceRelease(context); // 그래도 남으면 지금 값으로 놓는다
        }
    }

    if (slot.kept) {
        ResetSlot(index, slot);
    } else if (slot.level != 0) {
        return Corrupt(reader); // 레벨에 놓인 객체를 만들라고 하지 않는다
    } else if (!slot.parts.IsEmpty() && slot.generation != generation) {
        // 파괴를 확인한 뒤에만 자리를 다시 쓰므로 정상 흐름에서는 나지 않는다.
        Count(context, StatReplCreateReplaced);
        Remove(index, slot, NetDestroyReason::Destroyed);
    }

    const bool known = !slot.parts.IsEmpty();
    if (known) {
        // 손실로 판정된 생성과 다시 보낸 생성이 둘 다 왔다. 전체 상태의 갱신이다.
        bool same = slot.baseParts == baseParts && OriginOf(slot.origin) == OriginOf(origin);
        for (uint32 part = 0; same && part < baseParts; ++part) {
            const NetStateRef ref = slot.parts[part].ref;
            same = !ref.IsValid() || store_.Type(ref) == table_->At(schemas[part]);
        }

        if (!same) {
            return Corrupt(reader);
        }
    } else {
        auto added = slot.parts.TryReserve(baseParts);
        for (uint32 part = 0; added && part < baseParts; ++part) {
            auto ref = store_.Add(table_->At(schemas[part]), ObjectHandle{});
            if (!ref) {
                added = Result<void>::Failure(ref.Error());
                break;
            }

            (void)slot.parts.TryPushBack(Part{.ref = ref.Value()});
            if (part != 0 && slot.placement == 0 && placementType_ != TypeId{} &&
                table_->At(schemas[part])->Type().Id() == placementType_) {
                slot.placement = static_cast<uint16>(part);
            }
        }

        if (!added) {
            ResetSlot(index, slot);
            return added;
        }
    }

    if (!known) {
        slot.origin = Move(origin);
    }

    slot.createdIn = frame_;
    slot.generation = generation;
    slot.baseParts = static_cast<uint16>(baseParts);
    SetStream(index, slot, stream);
    slot.owned = owned;
    slot.controlling = controlling;
    auto read = ApplyStructure(reader, index, slot, structure);
    for (usize part = 0; read && part < slot.parts.Size(); ++part) {
        if (slot.parts[part].ref.IsValid()) {
            read = ReadFields(reader, index, slot, part, true, context);
        }
    }

    if (read && checksum_) {
        read = ReadSums(reader, index, slot, 0, context);
    }

    if (read) {
        read = CloseRecord(reader, index, slot, guard);
    }

    if (known) {
        return read;
    }

    if (!read) {
        ResetSlot(index, slot); // 아직 만들지 않았다
        return read;
    }

    ++liveCount_;
    return read;
}

Result<void> NetClientReplication::ReadStale(NetBitReader& reader, uint32 index, Slot& slot,
                                             bool create, const NetValueContext& context) noexcept {
    // 레벨에 놓인 객체를 만들라고 하지 않는다.
    if (create) {
        return Corrupt(reader);
    }

    auto read = ReadUpdate(reader, index, slot, context);
    for (const Part& part : slot.parts) {
        if (part.ref.IsValid()) {
            store_.KeepDirty(part.ref, NetFieldMask{}); // 옮길 객체가 없다
        }
    }

    if (read) {
        Count(context, StatReplStaleBlockRecords);
    }

    return read;
}

Result<void> NetClientReplication::ReadUpdate(NetBitReader& reader, uint32 index, Slot& slot,
                                              const NetValueContext& context) noexcept {
    NetRecordGuardReader guard(reader, recordGuards_);

    if (reader.ReadBool()) {
        if (reader.ReadBool()) {
            SetStream(index, slot, static_cast<uint8>(reader.ReadBits(NetRpcStreamBits)));
            slot.owned = reader.ReadBool();
            slot.controlling = reader.ReadBool();
            if (slot.controlling) {
                (void)FinishTimed(index, slot); // 곧 예측할 수 있다. 낡은 값에서 시작하지 않는다
            }
        }

        if (reader.ReadBool()) {
            Structure structure;
            if (auto read = ReadStructure(reader, slot.baseParts, structure); !read) {
                return read;
            }

            if (auto applied = ApplyStructure(reader, index, slot, structure); !applied) {
                return applied;
            }
        }
    }

    const auto partCount = static_cast<uint32>(slot.parts.Size());
    NetFieldMask parts;
    if (partCount > 1) {
        parts = ReadFieldMask(reader, partCount);
    } else {
        parts.Set(0);
    }

    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    for (uint32 part = 0; part < partCount; ++part) {
        if (!parts.Test(part)) {
            continue;
        }

        const NetStateRef ref = slot.parts[part].ref;
        if (!ref.IsValid()) {
            return Corrupt(reader); // 빠진 부분이다
        }

        if (auto read = ReadFields(reader, index, slot, part, false, context); !read) {
            return read;
        }
    }

    if (checksum_) {
        const auto from = static_cast<uint32>(reader.ReadBits(NetRecordSumBits));
        if (auto read = ReadSums(reader, index, slot, from, context); !read) {
            return read;
        }
    }

    return CloseRecord(reader, index, slot, guard);
}

Result<void> NetClientReplication::CloseRecord(NetBitReader& reader, uint32 index, const Slot& slot,
                                               NetRecordGuardReader& guard) noexcept {
    if (auto read = rpcs_->Read(reader, index, &slot, readServerTick_); !read) {
        return read;
    }

    if (!guard.Finish()) {
        Log::Error(LogNetRepl,
                   "The record of object {Index} of {Type} does not end where it should", index,
                   store_.Type(slot.parts[0].ref)->Schema().Name());
        return Corrupt(reader);
    }

    rpcs_->Accept(index);
    return Result<void>::Success();
}

void NetClientReplication::SetStream(uint32 index, Slot& slot, uint8 stream) noexcept {
    if (!slot.hasStream || slot.stream != stream) {
        rpcs_->Restart(index);
    }

    slot.stream = stream;
    slot.hasStream = true;
}

Result<void> NetClientReplication::ReadStructure(NetBitReader& reader, uint32 baseParts,
                                                 Structure& structure) const noexcept {
    if (baseParts > 1 && reader.ReadBool()) {
        structure.removed = ReadFieldMask(reader, baseParts - 1);
    }

    const auto count = static_cast<uint32>(reader.ReadBounded(NetMaxObjectParts - baseParts));
    for (uint32 entry = 0; entry < count && !reader.HasFailed(); ++entry) {
        const auto serial = static_cast<uint32>(reader.ReadBits(NetPartSerialBits));
        const auto schema = static_cast<uint32>(reader.ReadBounded(table_->Count() - 1));
        bool valid = serial != 0;
        for (const Structure::Added& earlier : structure.added) {
            valid = valid && earlier.serial != serial;
        }

        if (!valid) {
            return Corrupt(reader);
        }

        TypeId type{};
        if (reader.ReadBool()) {
            type.high = reader.ReadBits(NetMaxFieldBits);
            type.low = reader.ReadBits(NetMaxFieldBits);
            if (type == TypeId{} || type == table_->At(schema)->Type().Id()) {
                return Corrupt(reader); // 싣지 않았어야 한다
            }
        }

        structure.added.PushBack(
            Structure::Added{.serial = serial, .schema = schema, .type = type});
    }

    return reader.HasFailed() ? Corrupt(reader) : Result<void>::Success();
}

// 부분을 받은 구성과 같게 만든다. 실패하면 바뀌지 않는다.
Result<void> NetClientReplication::ApplyStructure(NetBitReader& reader, uint32 index, Slot& slot,
                                                  const Structure& structure) noexcept {
    // 딸린 것의 나머지는 이쪽이 따로 돌린다. 서버에서 자리를 뺀 것은 받는다.
    if (slot.origin && slot.origin->Get().companion && !structure.added.IsEmpty()) {
        return Corrupt(reader);
    }

    for (uint32 part = 1; part < slot.baseParts; ++part) {
        // 한번 뺀 것은 돌아오지 않는다.
        if (!slot.parts[part].ref.IsValid() && !structure.removed.Test(part - 1)) {
            return Corrupt(reader);
        }
    }

    const auto findAdded = [&](uint32 serial) noexcept {
        usize found = slot.baseParts;
        while (found < slot.parts.Size() && slot.parts[found].serial != serial) {
            ++found;
        }

        return found;
    };

    Array<Part> next(NetAllocator());
    if (auto reserved = next.TryReserve(slot.baseParts + structure.added.Size()); !reserved) {
        return reserved;
    }

    for (uint32 part = 0; part < slot.baseParts; ++part) {
        const bool removed = part != 0 && structure.removed.Test(part - 1);
        (void)next.TryPushBack(removed ? Part{} : slot.parts[part]);
    }

    auto result = Result<void>::Success();
    for (const Structure::Added& added : structure.added) {
        const usize known = findAdded(added.serial);
        if (known < slot.parts.Size()) {
            if (!(store_.Type(slot.parts[known].ref) == table_->At(added.schema)) ||
                slot.parts[known].type != added.type) {
                result = Corrupt(reader);
                break;
            }

            (void)next.TryPushBack(slot.parts[known]);
            continue;
        }

        auto ref = store_.Add(table_->At(added.schema), ObjectHandle{});
        if (!ref) {
            result = Result<void>::Failure(ref.Error());
            break;
        }

        (void)next.TryPushBack(
            Part{.ref = ref.Value(), .serial = added.serial, .type = added.type});
    }

    const auto holds = [](const Array<Part>& parts, NetStateRef ref) noexcept {
        for (const Part& part : parts) {
            if (part.ref == ref) {
                return true;
            }
        }

        return false;
    };

    if (!result) {
        for (const Part& part : next) {
            if (part.ref.IsValid() && !holds(slot.parts, part.ref)) {
                store_.Remove(part.ref);
            }
        }

        return result;
    }

    for (usize part = 0; part < slot.parts.Size(); ++part) {
        if (slot.parts[part].ref.IsValid() && !holds(next, slot.parts[part].ref)) {
            RemovePart(index, slot, slot.parts[part], PartNumber(slot, part));
        }
    }

    slot.parts = Move(next);
    return result;
}

// whole이면 보이는 필드가 모두 실린 레코드다.
Result<void> NetClientReplication::ReadFields(NetBitReader& reader, uint32 index, Slot& slot,
                                              usize part, bool whole,
                                              const NetValueContext& context) noexcept {
    const NetStateRef ref = slot.parts[part].ref;
    const NetSchema& schema = store_.Type(ref)->Schema();
    const auto count = static_cast<uint32>(schema.Fields().Size());
    if (count == 0) {
        return Result<void>::Success();
    }

    const NetFieldMask fields = ReadFieldMask(reader, count);
    // 한 객체의 레코드는 보낸 순서로만 온다. 순번이 뒤로 가면 틀린 것이다.
    if (reader.HasFailed() || readRevision_ < store_.Revision(ref)) {
        return Corrupt(reader);
    }

    // 배치는 전과 같은 값이어도 다시 맞춘다. 이쪽의 다른 코드가 옮겨 놓았을 수 있다.
    if (!fields.IsEmpty() && HasPlacement(slot) && ref == slot.parts[slot.placement].ref) {
        MarkPlace(index, slot);
    }

    if (!fields.IsEmpty() && part != 0 && part == slot.placement) {
        slot.placementTick = readServerTick_;
    }

    // 아직 만들지 않은 것은 쓸 때 표시하고(WritePart), 버린 것은 옮길 것이 없다.
    if (!fields.IsEmpty() && slot.parts[part].made && IsPartPlace(slot, part)) {
        ++progress_;
        slot.parts[part].placePending = slot.finished;
    }

    if (slot.parts[part].predicted) {
        for (usize word = 0; word < NetFieldMask::WordCount; ++word) {
            if ((fields.words[word] & schema.PredictedFields().words[word]) != 0) {
                predictedTick_ = math::Max(predictedTick_, readServerTick_);
            }
        }
    }

    const NetAudience audience = slot.controlling ? NetAudience::Controller : NetAudience::Observer;
    for (uint32 field = 0; field < count; ++field) {
        if (!fields.Test(field)) {
            continue;
        }

        // 만들기 레코드에는 단위의 mask가 없다.
        const bool isFirst = store_.FieldRevisions(ref)[field] == 0;
        // 지금 값을 그때까지 객체에 둔다. 처음 받은 것이면 저장소의 값은 객체의 값이 아니므로 비워
        // 둔다. 메모리가 없으면 바로 쓴다.
        const bool waits = IsTimed(slot, slot.parts[part], field);
        auto before = waits && !isFirst ? schema.CopyValue(field, store_.State(ref))
                                        : Result<NetComparedValue>::Success(NetComparedValue());

        auto changed =
            whole ? schema.Read(field, reader, store_.State(ref), audience, context)
                  : schema.ReadUpdate(field, reader, store_.State(ref), audience, context, isFirst);
        if (!changed) {
            return Result<void>::Failure(changed.Error());
        }

        if (changed.Value() && whole && slot.mismatched) {
            Log::Warning(LogNetRepl,
                         "Object {Index} of {Type}: {Field} was not the same as on the server, or "
                         "has changed since",
                         index, schema.Name(), schema.Fields()[field].name);
        }

        // 처음 받은 값은 상태의 처음 값과 같아도 객체의 값과 다를 수 있다.
        if ((changed.Value() || isFirst) &&
            (!waits || !before || !KeepUntilSeen(index, ref, field, Move(before.Value())))) {
            if (timed_) {
                timed_->Remove(ref, field);
            }

            store_.MarkDirty(ref, NetTypeSchema::FieldRange{.first = field, .count = 1});
        }

        store_.SetFieldRevision(ref, field, readRevision_);
    }

    return Result<void>::Success();
}

// 필드를 모두 읽은 뒤의 상태를 서버의 합과 견준다. from까지의 변경을 다 받은 때에만 같아야 한다.
Result<void> NetClientReplication::ReadSums(NetBitReader& reader, uint32 index, Slot& slot,
                                            uint32 from, const NetValueContext& context) noexcept {
    const auto epoch = static_cast<uint8>(reader.ReadBits(NetRecordEpochBits));
    const bool complete = from == 0 || (epoch == slot.completeEpoch && from <= slot.complete);
    if (complete) {
        const bool later = epoch != slot.completeEpoch || readRevision_ > slot.complete;
        slot.complete = later ? readRevision_ : slot.complete;
        slot.completeEpoch = epoch;
    }

    if (from == 0) {
        // 전체 상태를 받았다. 이제 다시 견준다.
        slot.resynced = slot.resynced || slot.mismatched;
        slot.mismatched = false;
    }

    if (!reader.ReadBool()) {
        return reader.HasFailed() ? Corrupt(reader) : Result<void>::Success();
    }

    const NetAudience audience = slot.controlling ? NetAudience::Controller : NetAudience::Observer;
    const NetValueContext sums{.references = sumReferences_.Get()};
    bool same = true;
    bool compared = true;
    for (const Part& part : slot.parts) {
        if (!part.ref.IsValid()) {
            continue;
        }

        const NetSchema& schema = store_.Type(part.ref)->Schema();
        const auto count = static_cast<uint32>(schema.Fields().Size());
        if (count == 0) {
            continue;
        }

        const NetFieldMask fields = ReadFieldMask(reader, count);
        const auto expected = static_cast<uint32>(reader.ReadBits(NetRecordSumBits));
        if (reader.HasFailed()) {
            return Corrupt(reader);
        }

        // 메모리가 없으면 이번에는 견주지 않는다.
        const auto sum =
            SumFields(schema, store_.State(part.ref), fields, audience, sums, sumScratch_);
        same = same && (!sum || sum.Value() == expected);
        compared = compared && static_cast<bool>(sum);
    }

    if (!complete || slot.mismatched || slot.stale) {
        return Result<void>::Success();
    }

    if (same) {
        slot.resynced = slot.resynced && !compared;
        slot.beyondRepair = slot.beyondRepair && !compared;
        return Result<void>::Success();
    }

    if (slot.beyondRepair) {
        return Result<void>::Success();
    }

    Count(context, StatReplChecksumMismatch);
    if (from == 0 || slot.resynced) {
        NoteBeyondRepair(index, slot);
    } else {
        NoteMismatch(index, slot);
    }

    return Result<void>::Success();
}

// 읽고 쓰는 방식이 두 쪽에서 다르다는 뜻이다. 전체를 다시 받아 고칠 수 있는 것이 아니다.
void NetClientReplication::NoteBeyondRepair(uint32 index, Slot& slot) noexcept {
    slot.beyondRepair = true;
    Log::Error(LogNetRepl,
               "The state of object {Index} of {Type} is not the same as on the server even after "
               "the whole state arrived. It is not requested again until it matches",
               index, store_.Type(slot.parts[0].ref)->Schema().Name());
}

void NetClientReplication::NoteMismatch(uint32 index, Slot& slot) noexcept {
    const NetObjectId id(index, slot.generation);
    bool listed = false;
    for (const NetObjectId other : mismatches_) {
        listed = listed || other == id;
    }

    if (!listed && mismatches_.Size() == MaxMismatches) {
        // 그사이 없어졌거나 전체 상태를 받은 것을 걷어 낸다.
        usize kept = 0;
        for (const NetObjectId other : mismatches_) {
            const Slot* waiting = FindSlot(other.Index());
            if (waiting != nullptr && waiting->generation == other.Generation() &&
                waiting->mismatched) {
                mismatches_[kept++] = other;
            }
        }

        (void)mismatches_.TryResize(kept);
    }

    // 알릴 자리가 없으면 다음 합에서 다시 알아챈다. 가져가지 않아도 끝없이 쌓이지 않는다.
    slot.mismatched = listed || (mismatches_.Size() < MaxMismatches &&
                                 static_cast<bool>(mismatches_.TryPushBack(id)));
    if (slot.mismatched) {
        Log::Error(LogNetRepl,
                   "The state of object {Index} of {Type} is not the same as on the server", index,
                   store_.Type(slot.parts[0].ref)->Schema().Name());
    } else if (!mismatchesFull_) {
        mismatchesFull_ = true;
        Log::Error(LogNetRepl, "More objects differ from the server than can be listed. They are "
                               "only counted in net.repl.checksum_mismatch");
    }
}

Result<void> NetClientReplication::ReadDestroy(NetBitReader& reader, uint32 index,
                                               const NetValueContext& context) noexcept {
    const auto end = static_cast<NetRecordEnd>(reader.ReadBits(NetRecordEndBits));
    const bool hasRpcs = reader.ReadBool();
    const auto stream = static_cast<uint8>(hasRpcs ? reader.ReadBits(NetRpcStreamBits) : 0);
    if (reader.HasFailed() || (end != NetRecordEnd::Destroyed && end != NetRecordEnd::OutOfScope &&
                               end != NetRecordEnd::Detached)) {
        return Corrupt(reader);
    }

    if (hasRpcs && end != NetRecordEnd::Destroyed) {
        return Corrupt(reader); // 남는 객체의 것은 버릴 까닭이 없고, 범위에서 나간 것은 옛일이다
    }

    Slot* slot = FindSlot(index);
    if (slot != nullptr && slot->createdIn == frame_) {
        // 이 레코드에는 generation이 없다. 서버는 파괴를 앞에 쓰므로 어느 객체의 것인지 알 수 없다.
        return Corrupt(reader);
    }

    if (auto reserved = removals_.TryEnsureCapacity(removals_.Size() + doomedCount_ + 1);
        !reserved) {
        return reserved;
    }

    // 떼어 내거나 없애기로 한 객체면, 서버가 이 번호를 다시 쓴 객체의 것일 수 있다. 회차가 같으면
    // 같은 파괴가 또 온 것이다.
    const bool settled = slot != nullptr && (slot->detaching || slot->doomed);
    if (hasRpcs) {
        const bool mine = slot != nullptr && !slot->detaching &&
                          (!slot->doomed || (slot->hasStream && slot->stream == stream));
        if (mine) {
            SetStream(index, *slot, stream);
        }

        if (auto read = rpcs_->Read(reader, index, mine ? slot : nullptr, readServerTick_); !read) {
            return read;
        }

        rpcs_->Accept(index);
    }

    if (Slot* stale = FindStale(index); stale != nullptr) {
        // 권한 쪽은 이것이 도착하면 번호를 다시 쓸 수 있다.
        ResetSlot(index, *stale);
        Count(context, StatReplStaleBlockRecords);
        return Result<void>::Success();
    }

    if (slot == nullptr) {
        // 생성이 오지 않았거나 파괴가 두 번 왔다.
        Count(context, StatReplDestroyUnknown);
        return Result<void>::Success();
    }

    if (settled) {
        // 같은 레코드가 또 왔거나, 서버가 이 번호를 다시 쓴 객체의 것인데 그 생성은 받지 못했다.
        // 어느 쪽이든 이미 정한 대로 한다.
        Count(context, StatReplDestroyIgnored);
        return Result<void>::Success();
    }

    if (end != NetRecordEnd::Detached) {
        Count(context, StatReplDestroyed);
        const NetDestroyReason reason = end == NetRecordEnd::OutOfScope
                                            ? NetDestroyReason::OutOfScope
                                            : NetDestroyReason::Destroyed;
        if (rpcs_ == nullptr || !rpcs_->HasCalls(index, *slot)) {
            Remove(index, *slot, reason);
            return Result<void>::Success();
        }

        // 받은 RPC가 돈 뒤에 없앤다. 아직 만들지 않았으면 만들고 시작한 뒤다. 그러지 않으면 한 번에
        // 읽은 양에 따라 RPC가 돌기도 하고 사라지기도 한다. 그때까지는 있는 객체다. 가리키는 필드도
        // 없앨 때 null이 된다.
        slot->doomed = true;
        slot->doomReason = reason;
        ++doomedCount_;
        Enqueue(index, *slot);
        NoteStep("doomed", NetObjectId(index, slot->generation));
        return Result<void>::Success();
    }

    // 남은 값을 다 쓰고 알린 뒤에 놓는다(ReleaseSettled). 만들지 못했거나 다 쓰지 못했으면 다음
    // 수신 단계로 미룬다. 이 레코드를 거절하면 frame의 다른 객체까지 멈춘다.
    slot->detaching = true;
    // 놓으면 더 쓰지 않는다. 기다리던 것의 마지막 값을 쓰고 놓는다.
    (void)FinishTimed(index, *slot);
    slot->detachedIn = frame_;
    Enqueue(index, *slot);
    return Result<void>::Success();
}

// 자리는 바로 비우고 host에는 다 읽은 뒤에 넘긴다.
void NetClientReplication::Remove(uint32 index, Slot& slot, NetDestroyReason reason) noexcept {
    if (slot.spawned) {
        (void)removals_.TryPushBack(Removal{.id = NetObjectId(index, slot.generation),
                                            .root = store_.Object(slot.parts[0].ref),
                                            .reason = reason,
                                            .changes = Move(slot.changes)});
    }

    Drop(index, slot);
}

void NetClientReplication::EndDoomed(uint32 index, Slot& slot) noexcept {
    // 돌릴 차례인 것이 없으면 남은 것은 오지 않을 앞의 것을 기다리던 것이다.
    rpcs_->Remove(index, !rpcs_->HasCalls(index, slot)   ? NetRpcDrop::NoObject
                         : rpcs_->IsStarved(index, slot) ? NetRpcDrop::NoMemory
                                                         : NetRpcDrop::NotStarted);
    Remove(index, slot, slot.doomReason);
}

bool NetClientReplication::EndAllDoomed(bool last) noexcept {
    const usize before = doomedCount_;
    if (before == 0) {
        return false;
    }

    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        // 메모리가 없어 돌지 못한 것은 다음에 다시 해 본다.
        if (slot.doomed &&
            (!rpcs_->HasCalls(index, slot) || (last && !rpcs_->IsStarved(index, slot)))) {
            EndDoomed(index, slot); // queue_에서도 빠진다
        } else {
            ++entry;
        }
    }

    TellRemovals();
    return doomedCount_ != before;
}

// 살아 있던 객체의 상태를 버린다. 이것을 가리키던 필드는 null이 된다.
void NetClientReplication::Drop(uint32 index, Slot& slot) noexcept {
    InlineArray<uint32, NetMaxObjectParts> made;
    for (usize part = 0; part < slot.parts.Size(); ++part) {
        if (slot.parts[part].made) {
            made.PushBack(PartNumber(slot, part));
        }
    }

    const NetObjectId id(index, slot.generation);
    ResetSlot(index, slot);
    ++progress_;
    --liveCount_;
    for (const uint32 part : made) {
        RewriteUsers(NetObjectReference{.object = id, .part = part});
    }
}

void NetClientReplication::Loosen(uint32 index, Slot& slot, bool keepTypes) noexcept {
    InlineArray<uint32, NetMaxObjectParts> made;
    for (usize part = 0; part < slot.parts.Size(); ++part) {
        if (slot.parts[part].made) {
            made.PushBack(PartNumber(slot, part));
        }
    }

    const NetObjectId id(index, slot.generation);
    if (rpcs_) {
        (void)rpcs_->Keep(index, slot, false);
    }

    UnwatchParts(slot);
    host_->Unbind(id, store_.Object(slot.parts[0].ref));
    NoteStep("unbound", id);
    if (keepTypes) {
        Dequeue(index, slot);
        Slot stale;
        stale.parts = Move(slot.parts);
        for (Part& part : stale.parts) {
            if (part.ref.IsValid()) {
                ForgetWrites(part.ref);
                store_.SetObject(part.ref, ObjectHandle{});
                store_.KeepDirty(part.ref, NetFieldMask{});
            }

            part = Part{.ref = part.ref, .serial = part.serial, .type = part.type};
        }

        stale.baseParts = slot.baseParts;
        stale.generation = slot.generation;
        stale.owned = slot.owned;
        stale.controlling = slot.controlling;
        stale.level = slot.level;
        stale.stale = true;
        slot = Move(stale);
    } else {
        ResetSlot(index, slot);
    }

    ++progress_;
    --liveCount_;
    for (const uint32 part : made) {
        RewriteUsers(NetObjectReference{.object = id, .part = part});
    }
}

// number는 이 부분의 PartNumber다.
void NetClientReplication::RemovePart(uint32 index, Slot& slot, const Part& part,
                                      uint32 number) noexcept {
    const NetObjectId id(index, slot.generation);
    if (part.made) {
        (void)removals_.TryPushBack(
            Removal{.id = id,
                    .root = store_.Object(slot.parts[0].ref),
                    .part = store_.Object(part.ref),
                    .number = static_cast<usize>(&part - slot.parts.Data())});
    }

    if (slot.changes) {
        slot.changes->AbandonState(part.ref);
    }

    ++progress_;
    DropState(part.ref);
    if (part.made) {
        RewriteUsers(NetObjectReference{.object = id, .part = number});
    }
}

void NetClientReplication::DropState(NetStateRef ref) noexcept {
    UnwatchState(ref);
    ForgetWrites(ref);
    store_.Remove(ref);
}

// 상태를 버리고 빈 자리로 돌린다.
void NetClientReplication::ResetSlot(uint32 index, Slot& slot) noexcept {
    if (rpcs_) {
        rpcs_->Remove(index, NetRpcDrop::NoObject);
    }

    for (const Part& part : slot.parts) {
        if (part.ref.IsValid()) {
            DropState(part.ref);
        }
    }

    Dequeue(index, slot);
    doomedCount_ -= slot.doomed ? 1 : 0;
    slot = Slot();
}

void NetClientReplication::Dequeue(uint32 index, Slot& slot) noexcept {
    for (usize entry = 0; slot.queued && entry < queue_.Size(); ++entry) {
        if (queue_[entry] == index) {
            (void)queue_.TryRemoveAt(entry);
            slot.queued = false;
        }
    }
}

} // namespace rocks::net
