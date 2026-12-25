#include "NetClientReferences.h"
#include "NetCompareReferences.h"
#include "NetFieldChange.h"
#include "NetReplicationLog.h"
#include "NetStateWire.h"
#include "NetSumReferences.h"

#include <Base/NumericLimits.h>
#include <Core/Containers/InlineArray.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectRegistry.h>

// 받은 상태를 객체에 옮기는 부분이다(Docs/Design/GameNetworking 6.19절). host와 게임 코드는
// 여기서만 돈다. 그 코드는 이 클래스를 바꾸지 못하므로(Working) 자리와 대기열은 도는 동안
// 그대로이고, 객체는 언제든 없어질 수 있다.
namespace rocks::net {

namespace {

// 이만큼 이어서 미룬 객체를 한 번 알린다. 수신 단계가 1초에 60번이면 몇 초다.
constexpr uint16 ReportedWaits = 256;
// 기다리는 자리를 모두 놓는다는 표시다(ForceRelease).
constexpr uint32 EverySlot = NumericLimits<uint32>::Max();

void CountApplied(const NetValueContext& context, const NetStat& stat) noexcept {
    if (context.stats != nullptr) {
        context.stats->Add(stat);
    }
}

} // namespace

void NetClientReplication::ApplyGroup(Reach reach, const NetValueContext& context) noexcept {
    TellRemovals();
    // 새 객체를 모두 만든 뒤에 값을 쓴다. 한 frame의 객체가 서로를 가리켜도 대상이 있다.
    SpawnQueued(reach, context);
    WriteQueued(reach, context);
    StoreRoles(reach);
    const bool failed = FinishQueued(reach, context);
    const bool overwritten = CheckFirstValues(reach, context);
    if (failed || overwritten) {
        WriteQueued(reach, context);
    }

    TellChanges(reach);
    TellRoles(reach);
    if (reach == Reach::All) {
        SettleQueue(context);
    }

    ReleaseSettled(context);
    if (context.stats != nullptr) {
        context.stats->Set(StatReplUnresolvedRefs, static_cast<double>(uses_.MissingCount()));
    }
}

void NetClientReplication::TellRemovals() noexcept {
    for (const Removal& removal : removals_) {
        if (removal.part.IsNull()) {
            host_->Destroy(removal.id, removal.root, removal.reason);
        } else {
            host_->DestroySubobject(removal.id, removal.root, removal.part);
        }
    }

    // 읽는 동안 미뤄 둔, 이전 값의 소멸이다.
    for (const Removal& removal : removals_) {
        Slot* slot = FindSlot(removal.id.Index());
        if (slot != nullptr && slot->changes) {
            slot->changes->RemoveTold();
        }
    }

    removals_.Clear();
}

void NetClientReplication::SpawnQueued(Reach reach, const NetValueContext& context) noexcept {
    // 만든 객체를 기다리던 것이 뒤에 더해질 수 있다.
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot)) {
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
        typeMismatch_ = typeMismatch_ || spawned.Error() == ErrorCode::TypeMismatch;
        slot.discarded = true;
        return;
    }

    slot.spawned = true;
    slot.storedOwned = slot.owned;
    slot.storedControlling = slot.controlling;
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

    CountApplied(context, StatReplCreated);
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

        if (host_->PhaseOf(root, root) == NetObjectPhase::Ending) {
            part.discarded = true; // 이쪽 코드가 객체를 없앴다. 붙일 곳이 없다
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

void NetClientReplication::WriteQueued(Reach reach, const NetValueContext& context) noexcept {
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (Includes(reach, slot) && (slot.spawned || slot.discarded)) {
            WriteObject(index, slot, context);
        }
    }
}

// dirty 필드를 객체에 쓴다. 메모리가 없거나 Registry가 바빠 쓰지 못한 필드만 dirty로 남는다. 객체가
// 받지 않는 값은 다시 써도 같으므로 버린다.
void NetClientReplication::WriteObject(uint32 index, Slot& slot,
                                       const NetValueContext& context) noexcept {
    for (const Part& part : slot.parts) {
        const NetStateRef ref = part.ref;
        // 아직 만들지 못한 부분은 만든 뒤에 쓴다.
        if (!ref.IsValid() || !store_.IsDirty(ref) || !part.received ||
            (slot.spawned && IsUnmade(part))) {
            continue;
        }

        // 쓰기용으로 빌린다. 저장하는 쪽이 읽고 있는 문자열을 놓아 버리지 않는다.
        auto borrowed = part.made ? registry_->ResolveForWrite<Object>(access_, store_.Object(ref))
                                  : Result<Borrow<Object>>::Failure(ErrorCode::StaleHandle);
        auto object =
            borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
        if (object) {
            store_.KeepDirty(ref, WritePart(index, slot, part, *object.Value(), context));
            continue;
        }

        if (IsTransient(object.Error())) {
            HoldChanges(slot, ref); // 표시가 모두 남는다
            continue;
        }

        // 만들지 못했거나 없앤 객체면 쓸 곳이 없다.
        if (part.made) {
            CountApplied(context, StatReplApplyDropped); // 게임이 먼저 없앴다
        }

        if (slot.changes) {
            slot.changes->RemoveState(ref);
        }

        store_.KeepDirty(ref, NetFieldMask{});
    }
}

void NetClientReplication::HoldChanges(Slot& slot, NetStateRef ref) noexcept {
    if (!slot.changes) {
        return;
    }

    const NetTypeSchema& type = *store_.Type(ref);
    const NetFieldMask& dirty = store_.DirtyFields(ref);
    for (NetFieldChange& change : slot.changes->entries) {
        if (change.state != ref) {
            continue;
        }

        const NetTypeSchema::FieldRange range = type.SchemaFields(change.number);
        for (uint32 field = range.first; field < range.first + range.count; ++field) {
            change.ready = change.ready && !dirty.Test(field);
        }
    }
}

NetFieldMask NetClientReplication::WritePart(uint32 index, Slot& slot, const Part& part,
                                             Object& object,
                                             const NetValueContext& context) noexcept {
    const RuntimeReferenceOwner owner{
        .registry = registry_, .access = &access_, .object = store_.Object(part.ref)};
    NetValueContext own = context;
    own.owner = &owner;
    const Span<const NetSchemaField> fields = store_.Type(part.ref)->Schema().Fields();
    const NetFieldMask dirty = store_.DirtyFields(part.ref);
    const bool known = slot.changes && slot.changes->HasAny(part.ref);
    NetFieldMask remaining;
    for (usize field = 0; field < fields.Size();) {
        // 나뉜 필드는 이어져 있다.
        const uint32 number = fields[field].source;
        bool written = false;
        for (; field < fields.Size() && fields[field].source == number; ++field) {
            written = written || dirty.Test(field);
        }

        if (written) {
            WriteSource(index, slot, part, number, known, object, own, remaining);
        }
    }

    return remaining;
}

void NetClientReplication::WriteSource(uint32 index, Slot& slot, const Part& part, uint32 number,
                                       bool known, Object& object, NetValueContext& context,
                                       NetFieldMask& remaining) noexcept {
    const NetStateRef ref = part.ref;
    const NetTypeSchema& type = *store_.Type(ref);
    const NetTypeSchema::FieldRange range = type.SchemaFields(number);
    const NetFieldMask& dirty = store_.DirtyFields(ref);
    const RuntimeFieldOps& ops = *type.Type().FieldOps(type.Type().NetFieldAt(number));
    NetFieldChange* change = known ? slot.changes->Find(ref, number) : nullptr;
    // 듣는 곳이 없으면 견주지 않는다. 새 부분은 끝내는 동안 덮이는지 보아야 하므로 언제나 견준다.
    if (change == nullptr &&
        (!part.finished || ops.apply != nullptr || ops.onReplicated != nullptr ||
         registry_->HasSubscribers(access_, store_.Object(ref), ops.fieldId))) {
        auto begun = BeginChange(slot, part, number, object, context);
        if (!begun) {
            // 알릴 수 없으면 쓰지 않는다.
            for (uint32 field = range.first; field < range.first + range.count; ++field) {
                if (dirty.Test(field)) {
                    remaining.Set(field);
                }
            }

            return;
        }

        change = begun.Value();
    }

    bool waiting = false;
    for (uint32 field = range.first; field < range.first + range.count; ++field) {
        if (!dirty.Test(field)) {
            continue;
        }

        const auto written = WriteField(index, ref, field, ops.fieldId, object, context);
        if (change != nullptr) {
            change->rejected.Clear(field - range.first);
        }

        if (written) {
            continue;
        }

        // Busy는 강한 참조를 쓰는데 그 객체를 저장하는 중이거나 Registry가 다른 일을 하는 때다.
        if (IsTransient(written.Error())) {
            remaining.Set(field);
            waiting = true;
            continue;
        }

        if (change != nullptr) {
            change->rejected.Set(field - range.first);
        }

        CountApplied(context, StatReplApplyRejected);
        if (references_->ShouldReport(NetApplyRejection::Field)) {
            Log::Error(LogNetRepl,
                       "Object {Index} of {Type} does not take the received {Field}: {Error}",
                       index, type.Schema().Name(), type.Schema().Fields()[field].name,
                       ErrorCodeName(written.Error()));
        }
    }

    if (change == nullptr) {
        return;
    }

    Compare(*change, object);
    change->ready = !waiting;
    if (waiting && change->kind == NetApplyKind::Update && !change->changed) {
        // 아직 아무것도 쓰지 못했다. 그사이 이쪽 코드가 고치면 그 값이 이전 값이므로 다시 남긴다.
        change->told = true;
        slot.changes->RemoveTold();
    }
}

Result<void> NetClientReplication::WriteField(uint32 index, NetStateRef ref, usize field,
                                              Guid fieldId, Object& object,
                                              NetValueContext& context) noexcept {
    const NetTypeSchema& type = *store_.Type(ref);
    const bool refers = type.Schema().FieldNode(field).hasObjects;
    targets_.Clear();
    context.targets = refers ? &targets_ : nullptr;
    auto written = Result<void>::Success();
    uint32 unexpected = 0;
    ObjectHandle unexpectedObject;
    Guid unexpectedField;
    {
        // Registry의 쓰기 연산이 스스로 내는 통지다. 다 쓴 뒤 순서대로 낸다(TellChange).
        const NotifySuppression quiet =
            registry_->SuppressNotifications(access_, store_.Object(ref), fieldId);
        written =
            type.Schema().Dequantize(field, store_.State(ref), type.Value(object, field), context);
        unexpected = quiet.Unexpected();
        unexpectedObject = quiet.UnexpectedObject();
        unexpectedField = quiet.UnexpectedField();
    }

    if (unexpected != 0) {
        ReportSuppressed(unexpectedObject, unexpectedField, unexpected, context);
    }

    if (!refers || !written) {
        return written;
    }

    // 적을 메모리가 없으면 다 쓰지 못한 것으로 친다. 다시 쓸 때 적고, 알리는 것도 그때다.
    return uses_.Assign(
        NetReferenceUser{.state = ref, .field = static_cast<uint32>(field), .owner = index},
        targets_.View());
}

void NetClientReplication::StoreRoles(Reach reach) noexcept {
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (Includes(reach, slot) && slot.spawned &&
            (slot.storedOwned != slot.owned || slot.storedControlling != slot.controlling)) {
            slot.storedOwned = slot.owned;
            slot.storedControlling = slot.controlling;
            host_->SetRole(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref),
                           RoleFor(slot.controlling), slot.owned);
        }
    }
}

bool NetClientReplication::FinishQueued(Reach reach, const NetValueContext& context) noexcept {
    // 무엇을 끝낼지 먼저 정한다. 앞의 것이 실패하면 그것을 가리키던 필드에 표시가 서지만, 다시 쓰는
    // 것은 모두 끝낸 뒤다.
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || !slot.spawned) {
            continue;
        }

        slot.starting = !slot.finished && !IsWaiting(slot);
        for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
            Part& part = slot.parts[number];
            part.starting = part.made && !part.finished && !store_.IsDirty(part.ref);
        }
    }

    bool failed = false;
    // 끝내지 못한 객체를 가리키던 것이 뒤에 더해질 수 있다. 그것은 이미 끝난 객체다.
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || !slot.spawned) {
            continue;
        }

        if (slot.starting) {
            failed = FinishRoot(index, slot, context) || failed;
        }

        if (slot.finished) {
            failed = FinishParts(index, slot, false, context) || failed;
        }
    }

    return failed;
}

bool NetClientReplication::FinishRoot(uint32 index, Slot& slot,
                                      const NetValueContext& context) noexcept {
    const NetTypeSchema& type = *store_.Type(slot.parts[0].ref);
    // 첫 역할은 처음부터 보이는 값이다. 끝내기 전의 변화는 게임 코드가 본 적이 없다.
    slot.starting = false;
    slot.finished = true;
    slot.toldOwned = slot.storedOwned;
    slot.toldControlling = slot.storedControlling;
    for (usize part = 0; part < slot.baseParts; ++part) {
        slot.parts[part].finished = slot.parts[part].made;
    }

    const ObjectHandle root = store_.Object(slot.parts[0].ref);
    if (host_->PhaseOf(root, root) == NetObjectPhase::Ending) {
        return false; // 다른 객체의 코드가 먼저 없앴다. 시작할 것이 없다
    }

    const auto done = host_->FinishSpawn(NetObjectId(index, slot.generation), root);
    if (!done) {
        CountApplied(context, StatReplFinishFailed);
        Log::Error(LogNetRepl, "Object {Index} of {Type} failed to start and is not shown: {Error}",
                   index, type.Schema().Name(), ErrorCodeName(done.Error()));
        DiscardObject(index, slot);
        return true;
    }

    bool failed = false;
    for (usize part = 1; part < slot.baseParts; ++part) {
        if (!slot.parts[part].made || !done.Value().lost.Test(part)) {
            continue;
        }

        CountApplied(context, StatReplFinishFailed);
        Log::Error(LogNetRepl, "The {Part} subobject of object {Index} of {Type} failed to start",
                   store_.Type(slot.parts[part].ref)->Schema().Name(), index, type.Schema().Name());
        DiscardPart(index, slot, part);
        failed = true;
    }

    return failed;
}

// forced면 다 쓰지 못한 것도 끝낸다.
bool NetClientReplication::FinishParts(uint32 index, Slot& slot, bool forced,
                                       const NetValueContext& context) noexcept {
    bool failed = false;
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        Part& part = slot.parts[number];
        if (!part.made || part.finished || (!forced && !part.starting)) {
            continue;
        }

        part.finished = true;
        const ObjectHandle root = store_.Object(slot.parts[0].ref);
        if (host_->PhaseOf(root, root) == NetObjectPhase::Ending) {
            continue; // 없어질 객체의 부분은 시작하지 않는다
        }

        const auto done = host_->FinishSubobject(NetObjectId(index, slot.generation), root,
                                                 store_.Object(part.ref));
        if (done) {
            continue;
        }

        CountApplied(context, StatReplFinishFailed);
        Log::Error(LogNetRepl,
                   "The {Part} subobject of object {Index} of {Type} failed to start: {Error}",
                   store_.Type(part.ref)->Schema().Name(), index,
                   store_.Type(slot.parts[0].ref)->Schema().Name(), ErrorCodeName(done.Error()));
        DiscardPart(index, slot, number);
        failed = true;
    }

    return failed;
}

// 끝내지 못해 host가 없앤 객체다. 다시 만들지 않고 레코드는 상태에만 쌓는다.
void NetClientReplication::DiscardObject(uint32 index, Slot& slot) noexcept {
    slot.spawned = false;
    slot.finished = false;
    slot.discarded = true;
    slot.changes.Reset();
    for (usize part = 0; part < slot.parts.Size(); ++part) {
        if (slot.parts[part].made) {
            DiscardPart(index, slot, part);
        }
    }
}

void NetClientReplication::DiscardPart(uint32 index, Slot& slot, usize number) noexcept {
    Part& part = slot.parts[number];
    part.made = false;
    part.finished = false;
    part.discarded = true;
    if (slot.changes) {
        slot.changes->RemoveState(part.ref);
    }

    uses_.RemoveState(part.ref);
    store_.SetObject(part.ref, ObjectHandle{});
    store_.KeepDirty(part.ref, NetFieldMask{});
    RewriteUsers(NetObjectReference{.object = NetObjectId(index, slot.generation),
                                    .part = PartNumber(slot, number)});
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

// 기다리는 것도 끝낼 것도 없는지다.
bool NetClientReplication::IsSettled(const Slot& slot) const noexcept {
    if (IsWaiting(slot) || (slot.spawned && !slot.finished)) {
        return false;
    }

    for (const Part& part : slot.parts) {
        if (part.made && !part.finished) {
            return false;
        }
    }

    return true;
}

// 끝난 객체를 대기열에서 뺀다.
void NetClientReplication::SettleQueue(const NetValueContext& context) noexcept {
    usize kept = 0;
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        const bool settled = IsSettled(slot);
        if (settled) {
            slot.waits = 0;
        } else {
            CountApplied(context, StatReplApplyRetry);
        }

        // 놓을 객체는 놓으며 뺀다(ReleaseSettled).
        slot.queued = !settled || slot.detaching;
        if (slot.queued) {
            queue_[kept++] = index;
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)queue_.TryResize(kept);
}

void NetClientReplication::ReleaseSettled(const NetValueContext& context) noexcept {
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (slot.detaching && IsSettled(slot)) {
            Release(index, slot, context); // queue_에서도 빠진다
        } else {
            ++entry;
        }
    }
}

// 객체를 host에 놓고 상태를 버린다. 이것을 가리키는 필드는 그대로 두고, 이 번호의 참조도 번호가
// 다시 쓰일 때까지 풀어 준다. 놓는 순서나 패킷의 손실에 따라 남는 참조가 달라지지 않는다.
void NetClientReplication::Release(uint32 index, Slot& slot,
                                   const NetValueContext& context) noexcept {
    if (!slot.spawned) {
        Drop(index, slot);
        return;
    }

    CountApplied(context, StatReplDetached);
    host_->Detach(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref));
    for (Part& part : slot.parts) {
        if (part.ref.IsValid()) {
            part.kept = store_.Object(part.ref);
            DropState(part.ref);
            part.ref = NetStateRef{};
        }
    }

    Dequeue(index, slot);
    slot.changes.Reset();
    slot.kept = true;
    slot.detaching = false;
    slot.forced = false;
    --liveCount_;
}

void NetClientReplication::ReportUnfinished(uint32 index, const Slot& slot,
                                            const NetValueContext& context) noexcept {
    CountApplied(context, StatReplDetachedUnfinished);
    const NetSchema& root = store_.Type(slot.parts[0].ref)->Schema();
    if (!slot.spawned) {
        Log::Error(LogNetRepl,
                   "Object {Index} of {Type} should have been kept, but it was not created in time",
                   index, root.Name());
        return;
    }

    uint32 unmade = 0;
    uint32 unwritten = 0;
    StringView type = "none";
    StringView name = "none";
    for (const Part& part : slot.parts) {
        unmade += IsUnmade(part) ? 1 : 0;
        if (!part.made) {
            continue;
        }

        const NetSchema& schema = store_.Type(part.ref)->Schema();
        const NetFieldMask& dirty = store_.DirtyFields(part.ref);
        for (usize field = 0; field < schema.Fields().Size(); ++field) {
            if (dirty.Test(field) && ++unwritten == 1) {
                type = schema.Name();
                name = schema.Fields()[field].name;
            }
        }
    }

    Log::Error(LogNetRepl,
               "Object {Index} of {Type} was kept, but {Count} of its last values were not written "
               "and {Parts} of its subobjects were not created in time. The first value is "
               "{Owner}.{Field}",
               index, root.Name(), unwritten, unmade, type, name);
}

void NetClientReplication::ForceRelease(uint32 forced, const NetValueContext& context) noexcept {
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        slot.forced = slot.detaching && (forced == EverySlot || forced == index);
    }

    // 걸음마다 모든 객체를 지난다. 한 객체의 통지가 돌 때 다른 객체도 끝나 있어야 한다.
    bool failed = false;
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (slot.forced && !slot.spawned) {
            ReportUnfinished(index, slot, context);
            Drop(index, slot);
        } else {
            ++entry;
        }
    }

    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (slot.forced && !slot.finished) {
            failed = FinishRoot(index, slot, context) || failed;
        }

        if (slot.forced && !slot.spawned) {
            Drop(index, slot); // 끝내지 못했다
            continue;
        }

        if (slot.forced) {
            failed = FinishParts(index, slot, true, context) || failed;
        }

        ++entry;
    }

    const bool overwritten = CheckFirstValues(Reach::Forced, context);
    if (failed || overwritten) {
        WriteQueued(Reach::Forced, context);
    }

    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (!slot.forced) {
            continue;
        }

        if (!IsSettled(slot)) {
            ReportUnfinished(index, slot, context);
        }

        CloseChanges(slot);
    }

    TellChanges(Reach::Forced);
    TellRoles(Reach::Forced);
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (slot.forced) {
            Release(index, slot, context);
        } else {
            ++entry;
        }
    }
}

void NetClientReplication::ReleaseUnapplied(const NetValueContext& context) noexcept {
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (!slot.detaching || !slot.finished) {
            ++entry; // 끝내지 않은 것은 부르는 쪽이 없앤다
            continue;
        }

        const NetObjectId id(index, slot.generation);
        if (!IsSettled(slot)) {
            ReportUnfinished(index, slot, context);
        }

        for (Part& part : slot.parts) {
            if (part.made && !part.finished) {
                part.made = false;
                host_->DestroySubobject(id, store_.Object(slot.parts[0].ref),
                                        store_.Object(part.ref));
            }
        }

        Release(index, slot, context);
    }
}

void NetClientReplication::Clear(const NetValueContext& given) noexcept {
    const Working working(*this);
    RequireOutsideNotifyGroup();
    const NetValueContext context = WithReferences(given);
    // 남기기로 한 객체를 먼저 놓는다. 그 값에는 아래에서 없앨 객체의 참조가 있을 수 있다.
    if (failure_ == ErrorCode::None) {
        ApplyGroup(Reach::Detaching, context);
        ForceRelease(EverySlot, context);
    } else {
        TellRemovals();
        ReleaseUnapplied(context);
    }

    uses_.Clear(); // 나머지는 모두 없앤다. 참조를 다시 쓸 필요가 없다
    for (uint32 page = 0; page < pages_.Size(); ++page) {
        for (uint32 cell = 0; pages_[page] && cell < PageSlots; ++cell) {
            Slot& slot = pages_[page]->slots[cell];
            if (slot.parts.IsEmpty()) {
                continue;
            }

            const uint32 index = page * PageSlots + cell;
            if (slot.spawned && !slot.kept) {
                host_->Destroy(NetObjectId(index, slot.generation),
                               store_.Object(slot.parts[0].ref), NetDestroyReason::Reset);
            }

            liveCount_ -= slot.kept ? 0 : 1;
            ResetSlot(index, slot);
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
    failure_ = ErrorCode::None;
    typeMismatch_ = false;
    if (context.stats != nullptr) {
        context.stats->Set(StatReplUnresolvedRefs, 0.0);
    }
}

usize NetClientReplication::ApplyPending(const NetValueContext& given) noexcept {
    const Working working(*this);
    RequireOutsideNotifyGroup();
    if (failure_ != ErrorCode::None) {
        return 0;
    }

    ApplyGroup(Reach::All, WithReferences(given));
    NoteWaits();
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

} // namespace rocks::net
