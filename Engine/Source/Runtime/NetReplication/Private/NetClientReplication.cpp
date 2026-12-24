#include "NetReplicationLog.h"
#include "NetStateWire.h"

#include <Core/Containers/InlineArray.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/ObjectRegistry.h>

namespace rocks::net {

namespace {

constexpr uint8 WorldEpochMask = 0x0F;

void Count(const NetValueContext& context, const NetStat& stat) noexcept {
    if (context.stats != nullptr) {
        context.stats->Add(stat);
    }
}

Result<void> Corrupt(NetBitReader& reader) noexcept {
    reader.MarkFailed();
    return Result<void>::Failure(ErrorCode::CorruptData);
}

} // namespace

NetClientReplication::Slot::Slot() noexcept : parts(NetAllocator()) {
}

NetClientReplication::NetClientReplication(ObjectRegistry& registry,
                                           const ObjectAccessContext& access, NetObjectHost& host,
                                           const NetSchemaTable& table,
                                           const NetClientReplicationDesc& desc) noexcept
    : registry_(&registry), access_(access), host_(&host), table_(&table), pages_(NetAllocator()),
      queue_(NetAllocator()), maxObjects_(desc.maxObjects), recordGuards_(desc.recordGuards) {
}

NetClientReplication::~NetClientReplication() = default;

const NetClientReplication::Slot* NetClientReplication::FindSlot(uint32 index) const noexcept {
    const uint32 page = index / PageSlots;
    if (page >= pages_.Size() || !pages_[page]) {
        return nullptr;
    }

    const Slot& slot = pages_[page]->slots[index % PageSlots];
    return slot.parts.IsEmpty() ? nullptr : &slot;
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

ObjectHandle NetClientReplication::Find(NetObjectId id) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && slot->spawned
               ? store_.Object(slot->parts[0])
               : ObjectHandle{};
}

NetStateRef NetClientReplication::StateOf(NetObjectId id, usize part) const noexcept {
    const Slot* slot = FindSlot(id.Index());
    return slot != nullptr && slot->generation == id.Generation() && part < slot->parts.Size()
               ? slot->parts[part]
               : NetStateRef{};
}

Result<void> NetClientReplication::ReadState(NetBitReader& reader,
                                             const NetValueContext& context) noexcept {
    const NetStateHeader header = ReadStateHeader(reader);
    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    if (header.worldEpoch != (worldEpoch_ & WorldEpochMask)) {
        Count(context, StatReplEpochSkipped);
        return Result<void>::Success();
    }

    // 패킷은 번호 순으로만 온다. 순번이 뒤로 가면 틀린 것이다. 번호의 폭은 세션 내내 같다.
    if (header.revision < lastRevision_ || (indexBits_ != 0 && header.indexBits != indexBits_)) {
        return Corrupt(reader);
    }

    indexBits_ = header.indexBits;
    lastRevision_ = header.revision;
    lastServerTick_ = header.serverTick;
    auto read = ReadRecords(reader, header.indexBits, context);
    (void)ApplyPending(context);
    return read;
}

Result<void> NetClientReplication::ReadRecords(NetBitReader& reader, uint32 indexBits,
                                               const NetValueContext& context) noexcept {
    // byte 끝을 채우는 0은 End와 같다.
    while (reader.RemainingBits() >= NetRecordKindBits) {
        const auto kind = static_cast<NetRecordKind>(reader.ReadBits(NetRecordKindBits));
        if (kind == NetRecordKind::End) {
            break;
        }

        const auto index = static_cast<uint32>(reader.ReadBits(indexBits));
        if (reader.HasFailed() || index == 0 || index >= maxObjects_) {
            return Corrupt(reader);
        }

        if (kind == NetRecordKind::Destroy) {
            const NetDestroyReason reason =
                reader.ReadBool() ? NetDestroyReason::OutOfScope : NetDestroyReason::Destroyed;
            if (reader.HasFailed()) {
                return Corrupt(reader);
            }

            ReadDestroy(index, reason, context);
            continue;
        }

        if (kind != NetRecordKind::Create && kind != NetRecordKind::Update) {
            return Corrupt(reader);
        }

        // 상태에 쓴 것을 잊지 않도록 자리를 먼저 잡는다.
        if (auto reserved = queue_.TryEnsureCapacity(queue_.Size() + 1); !reserved) {
            return reserved;
        }

        auto read = kind == NetRecordKind::Create ? ReadCreate(reader, index, context)
                                                  : ReadUpdate(reader, index, context);
        // 갱신이 중간에 멈췄어도 이미 상태에 쓴 필드는 옮긴다.
        if (Slot* slot = FindSlot(index); slot != nullptr && !slot->queued) {
            slot->queued = true;
            (void)queue_.TryPushBack(index);
        }

        if (!read) {
            return read;
        }
    }

    reader.AlignToByte();
    return reader.HasFailed() || reader.RemainingBits() != 0 ? Corrupt(reader)
                                                             : Result<void>::Success();
}

Result<void> NetClientReplication::ReadCreate(NetBitReader& reader, uint32 index,
                                              const NetValueContext& context) noexcept {
    NetRecordGuardReader guard(reader, recordGuards_);
    const auto generation = static_cast<uint8>(reader.ReadBits(NetObjectId::GenerationBits));
    const bool owned = reader.ReadBool();
    const auto partCount = static_cast<uint32>(reader.ReadBounded(NetMaxObjectParts - 1)) + 1;
    if (reader.HasFailed() || table_->Count() == 0) {
        return Corrupt(reader);
    }

    InlineArray<uint32, NetMaxObjectParts> schemas;
    for (uint32 part = 0; part < partCount; ++part) {
        schemas.PushBack(static_cast<uint32>(reader.ReadBounded(table_->Count() - 1)));
    }

    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    auto place = TrySlot(index);
    if (!place) {
        return Result<void>::Failure(place.Error());
    }

    Slot& slot = *place.Value();
    if (!slot.parts.IsEmpty() && slot.generation != generation) {
        // 파괴를 확인한 뒤에만 자리를 다시 쓰므로 정상 흐름에서는 나지 않는다.
        Count(context, StatReplCreateReplaced);
        Remove(index, slot, NetDestroyReason::Destroyed);
    }

    const bool known = !slot.parts.IsEmpty();
    if (known) {
        // 손실로 판정된 생성과 다시 보낸 생성이 둘 다 왔다. 전체 상태의 갱신이다.
        bool same = slot.parts.Size() == partCount;
        for (uint32 part = 0; same && part < partCount; ++part) {
            same = store_.Type(slot.parts[part]) == table_->At(schemas[part]);
        }

        if (!same) {
            return Corrupt(reader);
        }
    } else {
        auto added = slot.parts.TryReserve(partCount);
        for (uint32 part = 0; added && part < partCount; ++part) {
            auto ref = store_.Add(table_->At(schemas[part]), ObjectHandle{});
            if (!ref) {
                added = Result<void>::Failure(ref.Error());
                break;
            }

            (void)slot.parts.TryPushBack(ref.Value());
        }

        if (!added) {
            RemoveParts(slot);
            return added;
        }
    }

    slot.generation = generation;
    slot.owned = owned;
    auto read = Result<void>::Success();
    for (usize part = 0; read && part < slot.parts.Size(); ++part) {
        read = ReadFields(reader, slot.parts[part], context);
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
        RemoveParts(slot); // 아직 만들지 않았다
        return read;
    }

    ++liveCount_;
    return read;
}

Result<void> NetClientReplication::ReadUpdate(NetBitReader& reader, uint32 index,
                                              const NetValueContext& context) noexcept {
    NetRecordGuardReader guard(reader, recordGuards_);
    Slot* slot = FindSlot(index);
    if (slot == nullptr) {
        return Corrupt(reader);
    }

    const auto partCount = static_cast<uint32>(slot->parts.Size());
    NetFieldMask parts;
    if (partCount > 1) {
        parts = ReadFieldMask(reader, partCount);
    } else {
        parts.Set(0);
    }

    for (uint32 part = 0; part < partCount; ++part) {
        if (!parts.Test(part)) {
            continue;
        }

        if (auto read = ReadFields(reader, slot->parts[part], context); !read) {
            return read;
        }
    }

    if (!guard.Finish()) {
        Log::Error(LogNetRepl,
                   "The record of object {Index} of {Type} does not end where it should", index,
                   store_.Type(slot->parts[0])->Schema().Name());
        return Corrupt(reader);
    }

    return Result<void>::Success();
}

Result<void> NetClientReplication::ReadFields(NetBitReader& reader, NetStateRef ref,
                                              const NetValueContext& context) noexcept {
    const NetSchema& schema = store_.Type(ref)->Schema();
    const auto count = static_cast<uint32>(schema.Fields().Size());
    if (count == 0) {
        return Result<void>::Success();
    }

    const NetFieldMask fields = ReadFieldMask(reader, count);
    if (reader.HasFailed()) {
        return Corrupt(reader);
    }

    for (uint32 field = 0; field < count; ++field) {
        if (!fields.Test(field)) {
            continue;
        }

        auto changed =
            schema.Read(field, reader, store_.State(ref), NetAudience::Observer, context);
        if (!changed) {
            return Result<void>::Failure(changed.Error());
        }

        // 처음 받은 값은 상태의 처음 값과 같아도 객체의 값과 다를 수 있다.
        if (changed.Value() || store_.FieldRevisions(ref)[field] == 0) {
            store_.MarkDirty(ref, NetTypeSchema::FieldRange{.first = field, .count = 1});
        }

        store_.SetFieldRevision(ref, field, lastRevision_);
    }

    return Result<void>::Success();
}

void NetClientReplication::ReadDestroy(uint32 index, NetDestroyReason reason,
                                       const NetValueContext& context) noexcept {
    Slot* slot = FindSlot(index);
    if (slot == nullptr) {
        // 생성이 오지 않았거나 파괴가 두 번 왔다.
        Count(context, StatReplDestroyUnknown);
        return;
    }

    Count(context, StatReplDestroyed);
    Remove(index, *slot, reason);
}

void NetClientReplication::Remove(uint32 index, Slot& slot, NetDestroyReason reason) noexcept {
    if (slot.spawned) {
        host_->Destroy(NetObjectId(index, slot.generation), store_.Object(slot.parts[0]), reason);
    }

    RemoveParts(slot);
    slot.owned = false;
    slot.queued = false;
    slot.spawned = false;
    slot.finished = false;
    slot.discarded = false;
    --liveCount_;
}

void NetClientReplication::RemoveParts(Slot& slot) noexcept {
    for (const NetStateRef ref : slot.parts) {
        store_.Remove(ref);
    }

    slot.parts.Empty();
}

void NetClientReplication::Clear() noexcept {
    for (uint32 page = 0; page < pages_.Size(); ++page) {
        for (uint32 cell = 0; pages_[page] && cell < PageSlots; ++cell) {
            Slot& slot = pages_[page]->slots[cell];
            if (!slot.parts.IsEmpty()) {
                Remove(page * PageSlots + cell, slot, NetDestroyReason::Reset);
            }
        }
    }

    queue_.Clear();
    indexBits_ = 0;
    lastRevision_ = 0;
    lastServerTick_ = 0;
}

bool NetClientReplication::IsDirty(const Slot& slot) const noexcept {
    for (const NetStateRef ref : slot.parts) {
        if (store_.IsDirty(ref)) {
            return true;
        }
    }

    return false;
}

// 새 객체를 모두 만든 뒤에 값을 쓴다. 한 frame의 객체가 서로를 가리켜도 대상이 있다.
usize NetClientReplication::ApplyPending(const NetValueContext& context) noexcept {
    for (const uint32 index : queue_) {
        Slot* slot = FindSlot(index);
        if (slot != nullptr && slot->queued && !slot->spawned && !slot->discarded) {
            SpawnObject(index, *slot, context);
        }
    }

    for (const uint32 index : queue_) {
        Slot* slot = FindSlot(index);
        if (slot != nullptr && slot->queued && (slot->spawned || slot->discarded)) {
            ApplyObject(index, *slot, context);
        }
    }

    usize kept = 0;
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot* slot = FindSlot(index);
        if (slot == nullptr || !slot->queued) {
            continue; // 같은 frame에서 없어졌거나 앞에서 끝냈다
        }

        if (IsDirty(*slot) || (!slot->spawned && !slot->discarded)) {
            Count(context, StatReplApplyRetry);
            queue_[kept++] = index;
            continue;
        }

        slot->queued = false;
        if (slot->spawned && !slot->finished) {
            slot->finished = true;
            host_->FinishSpawn(NetObjectId(index, slot->generation), store_.Object(slot->parts[0]));
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)queue_.TryResize(kept);
    return kept;
}

void NetClientReplication::SpawnObject(uint32 index, Slot& slot,
                                       const NetValueContext& context) noexcept {
    const NetObjectId id(index, slot.generation);
    const NetTypeSchema& type = *store_.Type(slot.parts[0]);
    InlineArray<ObjectHandle, NetMaxObjectParts> parts;
    for (usize part = 0; part < slot.parts.Size(); ++part) {
        parts.PushBack(ObjectHandle{});
    }

    const Span<ObjectHandle> made(parts.Data(), parts.Size());
    auto spawned = host_->Spawn(
        NetSpawnRequest{.id = id, .type = type.Type().Id(), .owned = slot.owned}, made);
    if (spawned) {
        // 부분의 타입이 다르면 남의 자리에 쓰게 된다.
        for (usize part = 0; spawned && part < made.Size(); ++part) {
            auto actual = registry_->AcquireType(access_, made[part]);
            if (!actual || !actual.Value().IsA(store_.Type(slot.parts[part])->Type().Id())) {
                spawned = Result<void>::Failure(actual ? ErrorCode::TypeMismatch : actual.Error());
            }
        }

        if (!spawned) {
            host_->Destroy(id, made[0], NetDestroyReason::Reset);
        }
    }

    if (!spawned && spawned.Error() == ErrorCode::OutOfMemory) {
        return; // 다음 수신 단계에 다시 한다
    }

    if (!spawned) {
        Log::Error(LogNetRepl, "Could not create object {Index} of {Type}: {Error}", index,
                   type.Schema().Name(), ErrorCodeName(spawned.Error()));
        slot.discarded = true;
        return;
    }

    for (usize part = 0; part < made.Size(); ++part) {
        store_.SetObject(slot.parts[part], made[part]);
    }

    slot.spawned = true;
    Count(context, StatReplCreated);
}

// dirty 필드를 객체에 쓴다. 메모리가 없어 쓰지 못한 필드만 dirty로 남는다. 객체가 받지 않는 값은
// 다시 써도 같으므로 버린다.
void NetClientReplication::ApplyObject(uint32 index, Slot& slot,
                                       const NetValueContext& context) noexcept {
    for (const NetStateRef ref : slot.parts) {
        if (!store_.IsDirty(ref)) {
            continue;
        }

        NetFieldMask remaining;
        auto borrowed = slot.spawned ? registry_->Resolve<Object>(access_, store_.Object(ref))
                                     : Result<Borrow<Object>>::Failure(ErrorCode::StaleHandle);
        auto object =
            borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
        // 만들지 못했거나 게임이 먼저 없앤 객체면 쓸 곳이 없다.
        if (object) {
            const NetTypeSchema& type = *store_.Type(ref);
            const NetFieldMask dirty = store_.DirtyFields(ref);
            for (usize field = 0; field < type.Schema().Fields().Size(); ++field) {
                if (!dirty.Test(field)) {
                    continue;
                }

                const auto written = type.Schema().Dequantize(
                    field, store_.State(ref), type.Value(*object.Value(), field), context);
                if (written) {
                    continue;
                }

                if (written.Error() == ErrorCode::OutOfMemory) {
                    remaining.Set(field);
                    continue;
                }

                Count(context, StatReplApplyRejected);
                Log::Error(LogNetRepl,
                           "Object {Index} of {Type} does not take the received {Field}: {Error}",
                           index, type.Schema().Name(), type.Schema().Fields()[field].name,
                           ErrorCodeName(written.Error()));
            }
        }

        store_.KeepDirty(ref, remaining);
    }
}

} // namespace rocks::net
