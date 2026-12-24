#include "NetClientReferences.h"
#include "NetReplicationLog.h"
#include "NetStateWire.h"
#include "NetSumReferences.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/InlineArray.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationMessages.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/ObjectRegistry.h>
#include <Platform/Fatal.h>

namespace rocks::net {

namespace {

constexpr uint8 WorldEpochMask = 0x0F;
// TakeMismatch를 기다리는 객체의 상한이다.
constexpr usize MaxMismatches = 1024;
// 이만큼 이어서 미룬 객체를 한 번 알린다. 수신 단계가 1초에 60번이면 몇 초다.
constexpr uint16 ReportedWaits = 256;
// 기다리는 자리를 모두 억지로 놓는다는 표시다. 하나만 놓을 때는 그 자리의 번호를, 놓지 않을 때는
// 객체가 아닌 자리 0을 넘긴다.
constexpr uint32 EverySlot = NumericLimits<uint32>::Max();

void Count(const NetValueContext& context, const NetStat& stat) noexcept {
    if (context.stats != nullptr) {
        context.stats->Add(stat);
    }
}

Result<void> Corrupt(NetBitReader& reader) noexcept {
    reader.MarkFailed();
    return Result<void>::Failure(ErrorCode::CorruptData);
}

NetRole RoleFor(bool controlling) noexcept {
    return controlling ? NetRole::Controlling : NetRole::Observing;
}

} // namespace

struct NetClientReplication::Structure {
    struct Added {
        uint32 serial = 0;
        uint32 schema = 0;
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
    : registry_(&registry), access_(access), host_(&host), table_(&table), targets_(NetAllocator()),
      pages_(NetAllocator()), queue_(NetAllocator()), mismatches_(NetAllocator()),
      sumScratch_(NetAllocator()), maxObjects_(desc.maxObjects), maxNewNames_(desc.maxNewNames),
      worldEpoch_(desc.worldEpoch), recordGuards_(desc.recordGuards), checksum_(desc.checksum) {
}

NetClientReplication::~NetClientReplication() {
    const Working working(*this);
}

NetClientReplication::Working::Working(NetClientReplication& owner) noexcept : owner_(owner) {
    if (owner.working_) {
        platform::Fatal("NetClientReplication was changed from a function that it called");
    }

    owner.working_ = true;
}

const NetClientReplication::Slot* NetClientReplication::SlotAt(uint32 index) const noexcept {
    const uint32 page = index / PageSlots;
    return page < pages_.Size() && pages_[page] ? &pages_[page]->slots[index % PageSlots] : nullptr;
}

const NetClientReplication::Slot* NetClientReplication::FindSlot(uint32 index) const noexcept {
    const Slot* slot = SlotAt(index);
    return slot == nullptr || slot->parts.IsEmpty() || slot->kept ? nullptr : slot;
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

uint32 NetClientReplication::PartNumber(const Slot& slot, usize part) noexcept {
    return part < slot.baseParts ? static_cast<uint32>(part)
                                 : NetObjectReference::AddedPart + slot.parts[part].serial;
}

NetStateRef NetClientReplication::StateOf(NetObjectId id, usize part) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && part < slot->parts.Size()
               ? slot->parts[part].ref
               : NetStateRef{};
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
        if (slot != nullptr && slot->generation == id.Generation() && slot->mismatched) {
            return id; // 그사이 없어졌거나 전체 상태를 받은 것은 건너뛴다
        }
    }

    return NetObjectId{};
}

Result<bool> NetClientReplication::OpenState(NetBitReader& reader, uint32 oldest,
                                             const NetValueContext& context) noexcept {
    if (auto ready = TryPrepare(); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    const NetStateHeader header = ReadStateHeader(reader);
    if (reader.HasFailed()) {
        return Result<bool>::Failure(ErrorCode::CorruptData);
    }

    if (header.worldEpoch != (worldEpoch_ & WorldEpochMask)) {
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
    if (header.revision >= lastRevision_) {
        lastRevision_ = header.revision;
        lastServerTick_ = header.serverTick;
    }

    return Result<bool>::Success(true);
}

Result<void> NetClientReplication::TryPrepare() noexcept {
    if (!references_) {
        auto made = UniquePtr<NetClientReferences>::TryMake(NetAllocator(), *this, *registry_,
                                                            access_, maxObjects_, maxNewNames_);
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        references_ = Move(made.Value());
    }

    if (!sumReferences_) {
        auto made = UniquePtr<NetSumReferences>::TryMake(NetAllocator(), registry_->Names());
        if (!made) {
            return Result<void>::Failure(made.Error());
        }

        sumReferences_ = Move(made.Value());
    }

    return Result<void>::Success();
}

Result<void> NetClientReplication::ReadState(NetBitReader& reader,
                                             const NetValueContext& given) noexcept {
    const Working working(*this);
    // 패킷은 번호 순으로만 온다.
    auto opened = OpenState(reader, lastRevision_, given);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Result<void>::Success();
    }

    // 레코드를 읽는 동안에도 객체에 쓴다(ReadCreate). 통지는 frame을 다 쓴 뒤에 간다.
    const auto notifications = registry_->BeginNotifyGroup(access_);
    auto read = ReadRecords(reader, WithReferences(given));
    (void)ApplyQueued(given);
    return read;
}

Result<void> NetClientReplication::ReadMessage(Span<const uint8> message,
                                               const NetValueContext& given) noexcept {
    const Working working(*this);
    NetBitReader reader(message);
    if (reader.ReadBits(NetBitsPerByte) != NetLargeRecordMessageKind) {
        return Corrupt(reader);
    }

    // 메시지는 그 뒤에 보낸 패킷보다 늦게 다 올 수 있다.
    auto opened = OpenState(reader, 0, given);
    if (!opened) {
        return Result<void>::Failure(opened.Error());
    }

    if (!opened.Value()) {
        return Result<void>::Success();
    }

    const auto kind = static_cast<NetRecordKind>(reader.ReadBits(NetRecordKindBits));
    const auto index = static_cast<uint32>(reader.ReadBits(indexBits_));
    if (reader.HasFailed() || index == 0 || index >= maxObjects_ ||
        (kind != NetRecordKind::Create && kind != NetRecordKind::Update)) {
        return Corrupt(reader);
    }

    // 레코드를 읽는 동안에도 객체에 쓴다(ReadCreate). 통지는 메시지를 다 쓴 뒤에 간다.
    const auto notifications = registry_->BeginNotifyGroup(access_);
    auto read = ReadObject(reader, index, kind == NetRecordKind::Create, WithReferences(given));
    if (read) {
        reader.AlignToByte();
        read = reader.HasFailed() || reader.RemainingBits() != 0 ? Corrupt(reader)
                                                                 : Result<void>::Success();
    }

    (void)ApplyQueued(given);
    return read;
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
    // 상태에 쓴 것을 잊지 않도록 자리를 먼저 잡는다.
    if (auto reserved = queue_.TryEnsureCapacity(liveCount_ + 1); !reserved) {
        return reserved;
    }

    auto read = create ? ReadCreate(reader, index, context) : ReadUpdate(reader, index, context);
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
    uses_.VisitUsers(NetReferenceTarget::KeyOf(target), [&](const NetReferenceUser& user) noexcept {
        store_.MarkDirty(user.state, NetTypeSchema::FieldRange{.first = user.field, .count = 1});
        Enqueue(user.owner, *FindSlot(user.owner));
    });
}

Result<void> NetClientReplication::ReadCreate(NetBitReader& reader, uint32 index,
                                              const NetValueContext& context) noexcept {
    NetRecordGuardReader guard(reader, recordGuards_);
    const auto generation = static_cast<uint8>(reader.ReadBits(NetObjectId::GenerationBits));
    const bool owned = reader.ReadBool();
    const bool controlling = reader.ReadBool();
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

    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    auto place = TrySlot(index);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    Slot& slot = *place.Value();
    const bool ended = slot.kept || slot.detaching;
    if (ended || (!slot.parts.IsEmpty() && slot.generation != generation)) {
        if (ended) {
            // 서버가 그 번호를 다시 쓴다. 옛 번호를 가리키는 값도 지금 써야 한다.
            FinishDetaching(index, context);
            ResetSlot(index, slot);
        } else {
            // 파괴를 확인한 뒤에만 자리를 다시 쓰므로 정상 흐름에서는 나지 않는다.
            Count(context, StatReplCreateReplaced);
            Remove(index, slot, NetDestroyReason::Destroyed);
        }
    }

    const bool known = !slot.parts.IsEmpty();
    if (known) {
        // 손실로 판정된 생성과 다시 보낸 생성이 둘 다 왔다. 전체 상태의 갱신이다.
        bool same = slot.baseParts == baseParts;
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
        }

        if (!added) {
            ResetSlot(index, slot);
            return added;
        }
    }

    slot.generation = generation;
    slot.baseParts = static_cast<uint16>(baseParts);
    slot.owned = owned;
    slot.controlling = controlling;
    auto read = ApplyStructure(reader, index, slot, structure);
    for (usize part = 0; read && part < slot.parts.Size(); ++part) {
        if (slot.parts[part].ref.IsValid()) {
            read = ReadFields(reader, index, slot, slot.parts[part].ref, true, context);
        }
    }

    if (read && checksum_) {
        read = ReadSums(reader, index, slot, 0, context);
    }

    if (read && !guard.Finish()) {
        Log::Error(LogNetRepl, "The record of a new {Type} does not end where it should",
                   table_->At(schemas[0])->Schema().Name());
        read = Corrupt(reader);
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

Result<void> NetClientReplication::ReadUpdate(NetBitReader& reader, uint32 index,
                                              const NetValueContext& context) noexcept {
    NetRecordGuardReader guard(reader, recordGuards_);
    Slot* slot = FindSlot(index);
    if (slot == nullptr || slot->detaching) {
        return Corrupt(reader);
    }

    if (reader.ReadBool()) {
        if (reader.ReadBool()) {
            slot->owned = reader.ReadBool();
            slot->controlling = reader.ReadBool();
        }

        if (reader.ReadBool()) {
            Structure structure;
            if (auto read = ReadStructure(reader, slot->baseParts, structure); !read) {
                return read;
            }

            if (auto applied = ApplyStructure(reader, index, *slot, structure); !applied) {
                return applied;
            }
        }
    }

    const auto partCount = static_cast<uint32>(slot->parts.Size());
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

        const NetStateRef ref = slot->parts[part].ref;
        if (!ref.IsValid()) {
            return Corrupt(reader); // 빠진 부분이다
        }

        if (auto read = ReadFields(reader, index, *slot, ref, false, context); !read) {
            return read;
        }
    }

    if (checksum_) {
        const auto from = static_cast<uint32>(reader.ReadBits(NetRecordSumBits));
        if (auto read = ReadSums(reader, index, *slot, from, context); !read) {
            return read;
        }
    }

    if (!guard.Finish()) {
        Log::Error(LogNetRepl,
                   "The record of object {Index} of {Type} does not end where it should", index,
                   store_.Type(slot->parts[0].ref)->Schema().Name());
        return Corrupt(reader);
    }

    return Result<void>::Success();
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

        structure.added.PushBack(Structure::Added{.serial = serial, .schema = schema});
    }

    return reader.HasFailed() ? Corrupt(reader) : Result<void>::Success();
}

// 부분을 받은 구성과 같게 만든다. 실패하면 바뀌지 않는다.
Result<void> NetClientReplication::ApplyStructure(NetBitReader& reader, uint32 index, Slot& slot,
                                                  const Structure& structure) noexcept {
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
            if (!(store_.Type(slot.parts[known].ref) == table_->At(added.schema))) {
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

        (void)next.TryPushBack(Part{.ref = ref.Value(), .serial = added.serial});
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
                                              NetStateRef ref, bool whole,
                                              const NetValueContext& context) noexcept {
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

    const NetAudience audience = slot.controlling ? NetAudience::Controller : NetAudience::Observer;
    for (uint32 field = 0; field < count; ++field) {
        if (!fields.Test(field)) {
            continue;
        }

        auto changed = schema.Read(field, reader, store_.State(ref), audience, context);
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
        if (changed.Value() || store_.FieldRevisions(ref)[field] == 0) {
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

    // 전체 상태를 받았다. 이제 다시 견준다.
    slot.mismatched = slot.mismatched && from != 0;
    if (!reader.ReadBool()) {
        return reader.HasFailed() ? Corrupt(reader) : Result<void>::Success();
    }

    const NetAudience audience = slot.controlling ? NetAudience::Controller : NetAudience::Observer;
    const NetValueContext sums{.references = sumReferences_.Get()};
    bool same = true;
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
    }

    if (same || !complete || slot.mismatched) {
        return Result<void>::Success();
    }

    Count(context, StatReplChecksumMismatch);
    NoteMismatch(index, slot);
    return Result<void>::Success();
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
    if (reader.HasFailed() || (end != NetRecordEnd::Destroyed && end != NetRecordEnd::OutOfScope &&
                               end != NetRecordEnd::Detached)) {
        return Corrupt(reader);
    }

    Slot* slot = FindSlot(index);
    if (slot == nullptr) {
        // 생성이 오지 않았거나 파괴가 두 번 왔다.
        Count(context, StatReplDestroyUnknown);
        return Result<void>::Success();
    }

    if (slot->detaching) {
        // 같은 레코드가 또 왔거나, 서버가 이 번호를 다시 쓴 객체의 것인데 그 생성은 받지 못했다.
        // 어느 쪽이든 남기기로 한 객체를 건드리지 않는다.
        Count(context, StatReplDestroyIgnored);
        return Result<void>::Success();
    }

    if (end != NetRecordEnd::Detached) {
        Count(context, StatReplDestroyed);
        Remove(index, *slot,
               end == NetRecordEnd::OutOfScope ? NetDestroyReason::OutOfScope
                                               : NetDestroyReason::Destroyed);
        return Result<void>::Success();
    }

    // 남은 값을 다 쓴 뒤에 놓는다(ApplyQueued). 만들지 못했거나 다 쓰지 못했으면 다음 수신 단계로
    // 미룬다. 이 레코드를 거절하면 frame의 다른 객체까지 멈춘다.
    slot->detaching = true;
    Enqueue(index, *slot);
    return Result<void>::Success();
}

// 객체를 host에 놓고 상태를 버린다. 이것을 가리키는 필드는 그대로 두고, 이 번호의 참조도 번호가
// 다시 쓰일 때까지 풀어 준다. 놓는 순서나 패킷의 손실에 따라 남는 참조가 달라지지 않는다.
void NetClientReplication::Release(uint32 index, Slot& slot,
                                   const NetValueContext& context) noexcept {
    if (!slot.spawned) {
        Drop(index, slot);
        return;
    }

    Count(context, StatReplDetached);
    FinishObject(index, slot);
    host_->Detach(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref));
    for (Part& part : slot.parts) {
        if (part.ref.IsValid()) {
            part.kept = store_.Object(part.ref);
            DropState(part.ref);
            part.ref = NetStateRef{};
        }
    }

    Dequeue(index, slot);
    slot.kept = true;
    slot.detaching = false;
    --liveCount_;
}

// 다 쓴 것과 forced인 것을 놓는다.
void NetClientReplication::ReleaseDetaching(uint32 forced,
                                            const NetValueContext& context) noexcept {
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        const bool waiting = slot.detaching && IsWaiting(slot);
        if (!slot.detaching || (waiting && forced != EverySlot && forced != index)) {
            ++entry;
            continue;
        }

        if (waiting) {
            Count(context, StatReplDetachedUnfinished);
            Log::Error(LogNetRepl,
                       "Object {Index} of {Type} should have been kept, but {Problem} in time",
                       index, store_.Type(slot.parts[0].ref)->Schema().Name(),
                       slot.spawned ? "its last values were not written" : "it was not created");
        }

        Release(index, slot, context); // queue_에서도 빠진다
    }
}

// 더 기다릴 수 없게 되었다. 그사이 막던 것이 풀렸을 수 있으므로 한 번 더 해 보고 놓는다. 함께
// 기다리던 것도 서로를 가리킬 수 있어 같이 한다. 레코드를 읽는 도중이면 다른 객체는 만들기만 한다.
void NetClientReplication::FinishDetaching(uint32 forced, const NetValueContext& context) noexcept {
    SpawnQueued(forced == EverySlot, context);
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (slot.detaching && (slot.spawned || slot.discarded)) {
            ApplyObject(index, slot, context);
        }
    }

    ReleaseDetaching(forced, context);
}

void NetClientReplication::Remove(uint32 index, Slot& slot, NetDestroyReason reason) noexcept {
    if (slot.spawned) {
        host_->Destroy(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref),
                       reason);
    }

    Drop(index, slot);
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
    --liveCount_;
    for (const uint32 part : made) {
        RewriteUsers(NetObjectReference{.object = id, .part = part});
    }
}

// number는 이 부분의 PartNumber다.
void NetClientReplication::RemovePart(uint32 index, const Slot& slot, const Part& part,
                                      uint32 number) noexcept {
    const NetObjectId id(index, slot.generation);
    if (part.made) {
        host_->DestroySubobject(id, store_.Object(slot.parts[0].ref), store_.Object(part.ref));
    }

    DropState(part.ref);
    if (part.made) {
        RewriteUsers(NetObjectReference{.object = id, .part = number});
    }
}

void NetClientReplication::DropState(NetStateRef ref) noexcept {
    uses_.RemoveState(ref);
    store_.Remove(ref);
}

// 상태를 버리고 빈 자리로 돌린다.
void NetClientReplication::ResetSlot(uint32 index, Slot& slot) noexcept {
    for (const Part& part : slot.parts) {
        if (part.ref.IsValid()) {
            DropState(part.ref);
        }
    }

    Dequeue(index, slot);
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

void NetClientReplication::Clear(const NetValueContext& given) noexcept {
    const Working working(*this);
    const NetValueContext context = WithReferences(given);
    // 놓는 객체의 통지를 받은 코드가 반쯤 없앤 상태를 보지 않는다.
    const auto notifications = registry_->BeginNotifyGroup(access_);
    // 남기기로 한 객체를 먼저 놓는다. 그 값에는 아래에서 없앨 객체의 참조가 있을 수 있다.
    FinishDetaching(EverySlot, context);
    uses_.Clear(); // 나머지는 모두 없앤다. 참조를 다시 쓸 필요가 없다
    for (uint32 page = 0; page < pages_.Size(); ++page) {
        for (uint32 cell = 0; pages_[page] && cell < PageSlots; ++cell) {
            Slot& slot = pages_[page]->slots[cell];
            if (slot.kept) {
                ResetSlot(page * PageSlots + cell, slot);
            } else if (!slot.parts.IsEmpty()) {
                Remove(page * PageSlots + cell, slot, NetDestroyReason::Reset);
            }
        }
    }

    mismatches_.Clear();
    mismatchesFull_ = false;
    if (references_) {
        references_->Reset();
    }

    indexBits_ = 0;
    lastRevision_ = 0;
    readRevision_ = 0;
    lastServerTick_ = 0;
}

// 만들지 못했거나 쓰지 못한 것이 남았는지다.
bool NetClientReplication::IsWaiting(const Slot& slot) const noexcept {
    if (!slot.spawned && !slot.discarded) {
        return true;
    }

    for (const Part& part : slot.parts) {
        if (part.ref.IsValid() && part.received &&
            (store_.IsDirty(part.ref) || (slot.spawned && IsUnmade(part)))) {
            return true;
        }
    }

    return false;
}

usize NetClientReplication::ApplyPending(const NetValueContext& given) noexcept {
    const Working working(*this);
    const usize left = ApplyQueued(given);
    NoteWaits();
    return left;
}

void NetClientReplication::SpawnQueued(bool detachingOnly,
                                       const NetValueContext& context) noexcept {
    // 만든 객체를 기다리던 것이 뒤에 더해질 수 있다.
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (detachingOnly && !slot.detaching) {
            continue;
        }

        if (!slot.spawned && !slot.discarded) {
            SpawnObject(index, slot, context);
        }

        if (slot.spawned) {
            SpawnParts(index, slot);
        }
    }
}

// 새 객체를 모두 만든 뒤에 값을 쓴다. 한 frame의 객체가 서로를 가리켜도 대상이 있다.
usize NetClientReplication::ApplyQueued(const NetValueContext& given) noexcept {
    const NetValueContext context = WithReferences(given);
    // 강한 참조 쓰기의 통지는 다 쓴 뒤에 간다. 받은 코드가 반쯤 쓴 객체를 보지 않는다.
    const auto notifications = registry_->BeginNotifyGroup(access_);
    SpawnQueued(false, context);
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (slot.spawned || slot.discarded) {
            ApplyObject(index, slot, context);
        }
    }

    usize kept = 0;
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (IsWaiting(slot)) {
            Count(context, StatReplApplyRetry);
            queue_[kept++] = index;
            continue;
        }

        slot.waits = 0;
        // 놓을 객체는 아래에서 놓으며 뺀다.
        slot.queued = slot.detaching;
        if (slot.detaching) {
            queue_[kept++] = index;
        } else if (slot.spawned) {
            FinishObject(index, slot);
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)queue_.TryResize(kept);
    ReleaseDetaching(0, context);
    if (context.stats != nullptr) {
        context.stats->Set(StatReplUnresolvedRefs, static_cast<double>(uses_.MissingCount()));
    }

    return queue_.Size();
}

// 끝없이 미루는 객체는 화면에 없거나 옛 값인데 아무 오류도 없다. 한 번은 알린다. 한꺼번에 밀린
// 객체가 많으면 하나만 이름을 적는다.
void NetClientReplication::NoteWaits() noexcept {
    uint32 found = 0;
    uint32 example = 0;
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (slot.waits != ReportedWaits && ++slot.waits == ReportedWaits && ++found == 1) {
            example = index;
        }
    }

    if (found == 0) {
        return;
    }

    const Slot& slot = *FindSlot(example);
    Log::Warning(LogNetRepl,
                 "{Count} objects still cannot be created or written after {Attempts} attempts. "
                 "Memory may be short, or something keeps them pinned. One is object {Index} of "
                 "{Type}, which is {State}",
                 found, uint32{ReportedWaits}, example,
                 store_.Type(slot.parts[0].ref)->Schema().Name(),
                 slot.spawned ? "created" : "not created");
}

Result<void> NetClientReplication::CheckMade(NetStateRef ref, ObjectHandle object) const noexcept {
    // 부분의 타입이 다르면 남의 자리에 쓰게 된다.
    const auto actual = registry_->AcquireType(access_, object);
    if (!actual) {
        return Result<void>::Failure(actual.Error());
    }

    return actual.Value().IsA(store_.Type(ref)->Type().Id())
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::TypeMismatch);
}

void NetClientReplication::SpawnObject(uint32 index, Slot& slot,
                                       const NetValueContext& context) noexcept {
    const NetObjectId id(index, slot.generation);
    const NetTypeSchema& type = *store_.Type(slot.parts[0].ref);
    InlineArray<ObjectHandle, NetMaxObjectParts> parts;
    for (usize part = 0; part < slot.baseParts; ++part) {
        parts.PushBack(ObjectHandle{});
    }

    const Span<ObjectHandle> made(parts.Data(), parts.Size());
    auto spawned = host_->Spawn(NetSpawnRequest{.id = id,
                                                .type = type.Type().Id(),
                                                .owned = slot.owned,
                                                .role = RoleFor(slot.controlling)},
                                made);
    if (spawned) {
        for (usize part = 0; spawned && part < made.Size(); ++part) {
            const NetStateRef ref = slot.parts[part].ref;
            if (ref.IsValid()) {
                spawned = CheckMade(ref, made[part]);
            }
        }

        if (!spawned) {
            host_->Destroy(id, made[0], NetDestroyReason::Reset);
        }
    }

    if (!spawned && IsTransient(spawned.Error())) {
        return; // 다음 수신 단계에 다시 한다
    }

    if (!spawned) {
        Log::Error(LogNetRepl, "Could not create object {Index} of {Type}: {Error}", index,
                   type.Schema().Name(), ErrorCodeName(spawned.Error()));
        slot.discarded = true;
        return;
    }

    slot.spawned = true;
    slot.toldOwned = slot.owned;
    slot.toldControlling = slot.controlling;
    for (usize part = 0; part < made.Size(); ++part) {
        if (slot.parts[part].ref.IsValid()) {
            store_.SetObject(slot.parts[part].ref, made[part]);
            slot.parts[part].made = true;
            RewriteUsers(NetObjectReference{.object = id, .part = static_cast<uint32>(part)});
        }
    }

    // 생기기 전에 빠진 기본 subobject다.
    for (usize part = 1; part < made.Size(); ++part) {
        if (!slot.parts[part].ref.IsValid() && !made[part].IsNull()) {
            host_->DestroySubobject(id, made[0], made[part]);
        }
    }

    Count(context, StatReplCreated);
}

// 실행 중에 더한 subobject를 만든다.
void NetClientReplication::SpawnParts(uint32 index, Slot& slot) noexcept {
    const NetObjectId id(index, slot.generation);
    const ObjectHandle root = store_.Object(slot.parts[0].ref);
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        Part& part = slot.parts[number];
        if (!IsUnmade(part)) {
            continue;
        }

        const NetTypeSchema& type = *store_.Type(part.ref);
        auto made = host_->SpawnSubobject(id, root, type.Type().Id());
        const auto checked =
            made ? CheckMade(part.ref, made.Value()) : Result<void>::Failure(made.Error());
        if (checked) {
            store_.SetObject(part.ref, made.Value());
            part.made = true;
            RewriteUsers(NetObjectReference{.object = id, .part = PartNumber(slot, number)});
            continue;
        }

        if (made) {
            host_->DestroySubobject(id, root, made.Value());
        }

        if (IsTransient(checked.Error())) {
            continue; // 다음 수신 단계에 다시 한다
        }

        Log::Error(LogNetRepl, "Could not create the {Type} subobject of object {Index}: {Error}",
                   type.Schema().Name(), index, ErrorCodeName(checked.Error()));
        part.discarded = true;
    }
}

// 값을 다 쓴 객체의 통지다.
void NetClientReplication::FinishObject(uint32 index, Slot& slot) noexcept {
    const NetObjectId id(index, slot.generation);
    const ObjectHandle root = store_.Object(slot.parts[0].ref);
    if (!slot.finished) {
        slot.finished = true;
        host_->FinishSpawn(id, root);
    }

    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        Part& part = slot.parts[number];
        if (part.made && !part.finished) {
            part.finished = true;
            host_->FinishSubobject(id, root, store_.Object(part.ref));
        }
    }

    if (slot.toldOwned != slot.owned || slot.toldControlling != slot.controlling) {
        slot.toldOwned = slot.owned;
        slot.toldControlling = slot.controlling;
        host_->OnRoleChanged(id, root, RoleFor(slot.controlling), slot.owned);
    }
}

Result<void> NetClientReplication::WriteField(uint32 index, NetStateRef ref, usize field,
                                              Object& object, NetValueContext& context) noexcept {
    const NetTypeSchema& type = *store_.Type(ref);
    const bool refers = type.Schema().FieldNode(field).hasObjects;
    targets_.Clear();
    context.targets = refers ? &targets_ : nullptr;
    auto written =
        type.Schema().Dequantize(field, store_.State(ref), type.Value(object, field), context);
    if (!refers || !written) {
        return written;
    }

    return uses_.Assign(
        NetReferenceUser{.state = ref, .field = static_cast<uint32>(field), .owner = index},
        targets_.View());
}

// dirty 필드를 객체에 쓴다. 메모리가 없거나 Registry가 바빠 쓰지 못한 필드만 dirty로 남는다. 객체가
// 받지 않는 값은 다시 써도 같으므로 버린다.
void NetClientReplication::ApplyObject(uint32 index, Slot& slot,
                                       const NetValueContext& context) noexcept {
    for (const Part& part : slot.parts) {
        const NetStateRef ref = part.ref;
        // 아직 만들지 못한 부분은 만든 뒤에 쓴다.
        if (!ref.IsValid() || !store_.IsDirty(ref) || !part.received ||
            (slot.spawned && IsUnmade(part))) {
            continue;
        }

        NetFieldMask remaining;
        // 쓰기용으로 빌린다. 저장하는 쪽이 읽고 있는 문자열을 놓아 버리지 않는다.
        auto borrowed = part.made ? registry_->ResolveForWrite<Object>(access_, store_.Object(ref))
                                  : Result<Borrow<Object>>::Failure(ErrorCode::StaleHandle);
        auto object =
            borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
        if (!object && IsTransient(object.Error())) {
            continue; // 표시가 모두 남는다
        }

        if (!object && part.made) {
            Count(context, StatReplApplyDropped); // 게임이 먼저 없앴다
        }

        // 만들지 못했거나 없앤 객체면 쓸 곳이 없다.
        if (object) {
            const NetTypeSchema& type = *store_.Type(ref);
            const NetFieldMask dirty = store_.DirtyFields(ref);
            const RuntimeReferenceOwner owner{
                .registry = registry_, .access = &access_, .object = store_.Object(ref)};
            NetValueContext own = context;
            own.owner = &owner;
            for (usize field = 0; field < type.Schema().Fields().Size(); ++field) {
                if (!dirty.Test(field)) {
                    continue;
                }

                const auto written = WriteField(index, ref, field, *object.Value(), own);
                if (written) {
                    continue;
                }

                // Busy는 강한 참조를 쓰는데 그 객체를 저장하는 중이거나 Registry가 다른 일을 하는
                // 때다.
                if (IsTransient(written.Error())) {
                    remaining.Set(field);
                    continue;
                }

                Count(context, StatReplApplyRejected);
                if (references_->ShouldReport(NetApplyRejection::Field)) {
                    Log::Error(
                        LogNetRepl,
                        "Object {Index} of {Type} does not take the received {Field}: {Error}",
                        index, type.Schema().Name(), type.Schema().Fields()[field].name,
                        ErrorCodeName(written.Error()));
                }
            }
        }

        store_.KeepDirty(ref, remaining);
    }
}

} // namespace rocks::net
