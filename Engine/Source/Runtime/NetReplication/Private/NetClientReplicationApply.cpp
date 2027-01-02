#include "NetClientReferences.h"
#include "NetClientWriteGuard.h"
#include "NetCompareReferences.h"
#include "NetFieldChange.h"
#include "NetReplicationLog.h"
#include "NetRpcInbox.h"
#include "NetStateWire.h"
#include "NetSumReferences.h"
#include "NetTimedFields.h"

#include <Core/Containers/InlineArray.h>
#include <Core/Guid.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <Object/FieldNotifications.h>
#include <Object/ObjectRegistry.h>

// 받은 상태를 객체에 옮기는 부분이다(Docs/Design/GameNetworking 6.19절). host와 게임 코드는
// 여기서만 돈다. 그 코드는 이 클래스를 바꾸지 못하므로(Working) 자리와 대기열은 도는 동안
// 그대로이고, 객체는 언제든 없어질 수 있다.
namespace rocks::net {

namespace {

void CountApplied(const NetValueContext& context, const NetStat& stat) noexcept {
    if (context.stats != nullptr) {
        context.stats->Add(stat);
    }
}

StringView ReasonText(NetDestroyReason reason) noexcept {
    switch (reason) {
    case NetDestroyReason::Destroyed:
        return "(destroyed)";
    case NetDestroyReason::OutOfScope:
        return "(out of scope)";
    case NetDestroyReason::Reset:
        break;
    }

    return "(reset)";
}

StringView RoleText(bool controlling, bool owned) noexcept {
    if (controlling) {
        return owned ? "Controlling, owned" : "Controlling";
    }

    return owned ? "Observing, owned" : "Observing";
}

} // namespace

void NetClientReplication::ApplyGroup(Reach reach, const NetValueContext& context) noexcept {
    RefreshPlaced(context);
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
        if (rpcs_) {
            rpcs_->Run(false);
            FinishDoomed(false, context);
        }

        SettleQueue(context);
    }

    ReleaseSettled(context);
    if (context.stats != nullptr) {
        context.stats->Set(StatReplUnresolvedRefs, static_cast<double>(uses_.MissingCount()));
        if (writeGuard_) {
            context.stats->Add(StatReplClientWrites, writeGuard_->TakeCount());
        }
    }
}

// 없앤 것을 가리키던 필드는 그 자리에서 null이 된다. 다음 프레임까지 없어진 객체를 가리키지 않는다.
void NetClientReplication::FinishDoomed(bool last, const NetValueContext& context) noexcept {
    if (EndAllDoomed(last)) {
        WriteQueued(Reach::All, context);
        TellChanges(Reach::All);
    }
}

// 앞의 적용 뒤에 레벨이 올라오거나 내려갔을 수 있다.
void NetClientReplication::RefreshPlaced(const NetValueContext& context) noexcept {
    if (!references_) {
        return;
    }

    const uint32 missed = references_->RefreshPlaced(
        verifyPlaced_,
        [this](const NetObjectReference& reference) noexcept { RewriteUsers(reference); });
    if (missed != 0 && context.stats != nullptr) {
        context.stats->Add(StatReplMissedDirty, missed);
    }
}

void NetClientReplication::TellRemovals() noexcept {
    progress_ += removals_.IsEmpty() ? 0 : 1;
    for (const Removal& removal : removals_) {
        if (removal.part.IsNull()) {
            host_->Destroy(removal.id, removal.root, removal.reason);
            NoteStep("removed", removal.id, WholeObject, ReasonText(removal.reason));
        } else {
            host_->DestroySubobject(removal.id, removal.root, removal.part);
            NoteStep("removed", removal.id, removal.number);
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

TypeId NetClientReplication::TypeToMake(const Part& part) const noexcept {
    return part.type != TypeId{} ? part.type : store_.Type(part.ref)->Type().Id();
}

Result<void> NetClientReplication::CheckMade(const Part& part, ObjectHandle object) const noexcept {
    // 부분의 타입이 다르면 남의 자리에 쓰게 된다.
    const auto actual = registry_->AcquireType(access_, object);
    if (!actual) {
        return Result<void>::Failure(actual.Error());
    }

    // 이쪽에서는 그 타입이 schema의 타입을 물려받지 않았을 수도 있다.
    return actual.Value().IsA(store_.Type(part.ref)->Type().Id()) &&
                   actual.Value().IsA(TypeToMake(part))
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
                                                .role = RoleFor(slot.controlling),
                                                .origin = OriginOf(slot.origin)},
                                made);
    // 출처가 없으면 읽을 에셋도 없다. 기다리면 아무 말 없이 끝나지 않는다.
    const bool loading = !spawned && spawned.Error() == ErrorCode::NotReady && slot.origin;
    if (loading && !slot.waitingAsset) {
        NoteStep("waiting", id, WholeObject, "its prefab is loading");
    }

    const bool taken = !spawned && spawned.Error() == ErrorCode::AlreadyExists && slot.origin &&
                       slot.origin->Get().instance != Guid{};
    if (taken && !slot.waitingEntity) {
        NoteStep("waiting", id, WholeObject, "an earlier object still has its entity ID");
    }

    slot.waitingAsset = loading;
    slot.waitingEntity = taken;
    if (loading || taken) {
        return; // 에셋을 다 읽거나 앞의 것이 없어질 때까지 수신 단계마다 다시 한다
    }

    if (spawned) {
        for (usize part = 0; spawned && part < made.Size(); ++part) {
            if (slot.parts[part].ref.IsValid()) {
                spawned = CheckMade(slot.parts[part], made[part]);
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
        ReportNotCreated(index, slot, spawned.Error());
        typeMismatch_ = typeMismatch_ || spawned.Error() == ErrorCode::TypeMismatch;
        slot.discarded = true;
        slot.discardError = spawned.Error();
        ++progress_;
        NoteStep("gave up", id, WholeObject, type.Schema().Name());
        host_->OnGivenUp(id, type.Type().Id(), slot.owned, slot.discardError);
        return;
    }

    NoteStep("created", id, WholeObject, type.Schema().Name());
    slot.spawned = true;
    ++progress_;
    slot.storedOwned = slot.owned;
    slot.storedControlling = slot.controlling;
    for (usize part = 0; part < made.Size(); ++part) {
        if (slot.parts[part].ref.IsValid()) {
            SetMade(index, slot.parts[part].ref, made[part]);
            slot.parts[part].made = true;
            RewriteUsers(NetObjectReference{.object = id, .part = static_cast<uint32>(part)});
        }
    }

    // 생기기 전에 빠진 기본 subobject다.
    for (usize part = 1; part < made.Size(); ++part) {
        if (!slot.parts[part].ref.IsValid() && !made[part].IsNull()) {
            host_->DestroySubobject(id, made[0], made[part]);
            NoteStep("removed", id, part);
        }
    }

    CountApplied(context, StatReplCreated);
}

void NetClientReplication::ReportNotCreated(uint32 index, const Slot& slot,
                                            ErrorCode error) const noexcept {
    const StringView type = store_.Type(slot.parts[0].ref)->Schema().Name();
    if (!slot.origin) {
        Log::Error(LogNetRepl, "Could not create object {Index} of {Type}: {Error}", index, type,
                   ErrorCodeName(error));
        return;
    }

    // 쓸 수 없는 에셋은 host가 에셋마다 한 번 알렸다. 발사체마다 오류로 알리지 않는다.
    const NetObjectOrigin& origin = slot.origin->Get();
    if (error == ErrorCode::NotFound || error == ErrorCode::DependencyFailed) {
        Log::Debug(LogNetRepl,
                   "Object {Index} of {Type} is not created, because prefab {Prefab} cannot be "
                   "used (root {Root}): {Error}",
                   index, type, origin.prefab, origin.root, ErrorCodeName(error));
        return;
    }

    Log::Error(LogNetRepl,
               "Could not create object {Index} of {Type} from prefab {Prefab} (layout {Layout}, "
               "root {Root}): {Error}",
               index, type, origin.prefab, origin.layout, origin.root, ErrorCodeName(error));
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
            NoteStep("gave up", id, number);
            continue;
        }

        const TypeId type = TypeToMake(part);
        auto made = host_->SpawnSubobject(id, root, type);
        const auto checked =
            made ? CheckMade(part, made.Value()) : Result<void>::Failure(made.Error());
        if (checked) {
            SetMade(index, part.ref, made.Value());
            part.made = true;
            part.hasPlace = partPlacementType_ != TypeId{} && !IsPartPlace(slot, number) &&
                            host_->HasPlace(made.Value());
            ++progress_;
            NoteStep("created", id, number, store_.Type(part.ref)->Schema().Name());
            RewriteUsers(NetObjectReference{.object = id, .part = PartNumber(slot, number)});
            continue;
        }

        if (made) {
            host_->DestroySubobject(id, root, made.Value());
        }

        if (IsTransient(checked.Error())) {
            continue; // 다음 수신 단계에 다시 한다
        }

        // 보낸 쪽의 타입이 이쪽에 없을 수 있다. 그때는 이름을 모른다.
        Log::Error(LogNetRepl,
                   "Could not create the {Type} subobject of object {Index} (class {Class}): "
                   "{Error}",
                   store_.Type(part.ref)->Schema().Name(), index, type,
                   ErrorCodeName(checked.Error()));
        part.discarded = true;
        ++progress_;
        NoteStep("gave up", id, number);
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
    for (Part& part : slot.parts) {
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
            wrote_ = NetFieldMask{};
            NoteWritten(NetObjectId(index, slot.generation),
                        static_cast<usize>(&part - slot.parts.Data()), store_.Type(ref)->Schema(),
                        store_.DirtyFields(ref), store_.DirtyFields(ref));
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

NetFieldMask NetClientReplication::WritePart(uint32 index, Slot& slot, Part& part, Object& object,
                                             const NetValueContext& context) noexcept {
    const RuntimeReferenceOwner owner{
        .registry = registry_, .access = &access_, .object = store_.Object(part.ref)};
    NetValueContext own = context;
    own.owner = &owner;
    const Span<const NetSchemaField> fields = store_.Type(part.ref)->Schema().Fields();
    NetFieldMask dirty = store_.DirtyFields(part.ref);
    const bool known = slot.changes && slot.changes->HasAny(part.ref);
    const auto position = static_cast<usize>(&part - slot.parts.Data());
    NetFieldMask remaining;
    wrote_ = NetFieldMask{};
    for (usize field = 0; field < fields.Size();) {
        // 나뉜 필드는 이어져 있다.
        const uint32 number = fields[field].source;
        bool written = false;
        for (; field < fields.Size() && fields[field].source == number; ++field) {
            written = written || dirty.Test(field);
        }

        if (written && IsHeldBack(slot, part, number)) {
            const auto held = store_.Type(part.ref)->SchemaFields(number);
            for (uint32 at = held.first; at < held.first + held.count; ++at) {
                dirty.Clear(at);
            }

            continue;
        }

        if (written) {
            WriteSource(index, slot, part, number, known, object, own, remaining);
        }
    }

    NoteWritten(NetObjectId(index, slot.generation), position, store_.Type(part.ref)->Schema(),
                dirty, remaining);
    // 받은 것은 읽을 때 표시했다. 가리키던 객체가 생기거나 없어져 다시 쓴 것도 옮긴다.
    if (HasPlacement(slot) && part.ref == slot.parts[slot.placement].ref) {
        MarkPlace(index, slot);
    }

    if (IsPartPlace(slot, position)) {
        ++progress_;
        part.placePending = slot.finished; // 대기열에 있다. 거기서 쓰고 있다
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
            wrote_.Set(field);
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
    // 더 새 값은 그 tick을 볼 때까지 기다린다.
    const NetComparedValue* shown =
        timed_ ? timed_->Find(ref, static_cast<uint32>(field)) : nullptr;
    if (shown != nullptr && shown->IsEmpty()) {
        return Result<void>::Success(); // 처음 받은 값을 아직 보지 않는다
    }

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
        const NetClientWriteGuard::Pause ours(writeGuard_.Get());
        void* const value = type.Value(object, field);
        written = shown != nullptr
                      ? type.Schema().Dequantize(*shown, value, context)
                      : type.Schema().Dequantize(field, store_.State(ref), value, context);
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
            NoteStep("role", NetObjectId(index, slot.generation), WholeObject,
                     RoleText(slot.controlling, slot.owned), ": ");
        }
    }
}

bool NetClientReplication::FinishRoot(uint32 index, Slot& slot,
                                      const NetValueContext& context) noexcept {
    const NetTypeSchema& type = *store_.Type(slot.parts[0].ref);
    // 첫 역할은 처음부터 보이는 값이다. 끝내기 전의 변화는 게임 코드가 본 적이 없다.
    ++progress_;
    slot.starting = false;
    slot.finished = true;
    slot.toldOwned = slot.storedOwned;
    slot.toldControlling = slot.storedControlling;
    for (usize part = 0; part < slot.baseParts; ++part) {
        slot.parts[part].finished = slot.parts[part].made;
    }

    // 다른 객체의 코드가 먼저 없앴을 수도 있다. host가 가린다.
    const ObjectHandle root = store_.Object(slot.parts[0].ref);
    const auto done = host_->FinishSpawn(NetObjectId(index, slot.generation), root);
    if (!done) {
        CountApplied(context, StatReplFinishFailed);
        Log::Error(LogNetRepl, "Object {Index} of {Type} failed to start and is not shown: {Error}",
                   index, type.Schema().Name(), ErrorCodeName(done.Error()));
        NoteStep("gave up", NetObjectId(index, slot.generation));
        DiscardObject(index, slot);
        slot.discardError = done.Error();
        host_->OnGivenUp(NetObjectId(index, slot.generation), type.Type().Id(), slot.owned,
                         slot.discardError);
        return true;
    }

    NoteStep("finished", NetObjectId(index, slot.generation));
    bool failed = false;
    for (usize part = 1; part < slot.baseParts; ++part) {
        if (!slot.parts[part].made || !done.Value().lost.Test(part)) {
            continue;
        }

        CountApplied(context, StatReplFinishFailed);
        Log::Error(LogNetRepl, "The {Part} subobject of object {Index} of {Type} failed to start",
                   store_.Type(slot.parts[part].ref)->Schema().Name(), index, type.Schema().Name());
        NoteStep("gave up", NetObjectId(index, slot.generation), part);
        DiscardPart(index, slot, part);
        failed = true;
    }

    for (usize part = 0; part < slot.baseParts; ++part) {
        WatchPart(slot, slot.parts[part]);
    }

    return failed;
}

// 이번에 끝내기로 정한 것(ChooseStarts) 가운데 붙을 곳이 준비된 것을 끝낸다.
bool NetClientReplication::FinishParts(Reach reach, uint32 index, Slot& slot,
                                       const NetValueContext& context) noexcept {
    if (slot.startsAskedAt == progress_) {
        return false; // 앞에 물은 뒤로 달라진 것이 없다
    }

    slot.startsAskedAt = progress_;
    slot.startsAnswer = NetPlacementAnswer{};
    bool failed = false;
    bool started = false;
    for (usize number = slot.baseParts; number < slot.parts.Size(); ++number) {
        Part& part = slot.parts[number];
        if (!part.made || part.finished || !part.starting ||
            (!IsEnding(slot) && !IsPartReady(reach, index, slot, number))) {
            continue;
        }

        ++progress_;
        part.finished = true;
        const ObjectHandle root = store_.Object(slot.parts[0].ref);
        if (IsEnding(slot)) {
            continue; // 없어질 객체의 부분은 시작하지 않는다
        }

        const auto done = host_->FinishSubobject(NetObjectId(index, slot.generation), root,
                                                 store_.Object(part.ref));
        if (done) {
            NoteStep("finished", NetObjectId(index, slot.generation), number);
            WatchPart(slot, part);
            started = started || !IsPartPlace(slot, number);
            continue;
        }

        CountApplied(context, StatReplFinishFailed);
        Log::Error(LogNetRepl,
                   "The {Part} subobject of object {Index} of {Type} failed to start: {Error}",
                   store_.Type(part.ref)->Schema().Name(), index,
                   store_.Type(slot.parts[0].ref)->Schema().Name(), ErrorCodeName(done.Error()));
        NoteStep("gave up", NetObjectId(index, slot.generation), number);
        DiscardPart(index, slot, number);
        failed = true;
    }

    // 끝내는 동안 게임 코드가 옮겼을 수 있다. 하나마다 하면 부분의 수의 제곱만큼 옮긴다.
    if (started) {
        MarkParts(index, slot);
    }

    return failed;
}

// 끝내지 못해 host가 없앤 객체다. 다시 만들지 않고 레코드는 상태에만 쌓는다.
void NetClientReplication::DiscardObject(uint32 index, Slot& slot) noexcept {
    slot.spawned = false;
    slot.finished = false;
    slot.discarded = true;
    slot.placePending = false;
    slot.changes.Reset();
    for (usize part = 0; part < slot.parts.Size(); ++part) {
        if (slot.parts[part].made) {
            DiscardPart(index, slot, part);
        }
    }
}

void NetClientReplication::DiscardPart(uint32 index, Slot& slot, usize number) noexcept {
    Part& part = slot.parts[number];
    ++progress_;
    part.made = false;
    part.finished = false;
    part.placePending = false;
    part.discarded = true;
    if (slot.changes) {
        slot.changes->RemoveState(part.ref);
    }

    UnwatchState(part.ref);
    ForgetWrites(part.ref);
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

bool NetClientReplication::HasWork(const Slot& slot) const noexcept {
    if (IsWaiting(slot) || (slot.spawned && !slot.finished) || slot.placePending) {
        return true;
    }

    for (const Part& part : slot.parts) {
        if (part.placePending || (part.made && !part.finished)) {
            return true;
        }
    }

    return false;
}

// 끝난 객체를 대기열에서 뺀다.
void NetClientReplication::SettleQueue(const NetValueContext& context) noexcept {
    // ReasonOf는 대기열의 다른 객체를 본다. 줄이는 것은 모두 물은 뒤다.
    uint32 waitingParent = 0;
    uint32 waitingAsset = 0;
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        const WaitReason reason = ReasonOf(index, slot);
        if (reason == WaitReason::None) {
            slot.waitReason = WaitReason::None;
        } else if (IsParentWait(reason)) {
            ++waitingParent;
        } else if (reason == WaitReason::Asset) {
            ++waitingAsset;
        } else if (reason != WaitReason::Entity) {
            CountApplied(context, StatReplApplyRetry);
        }
    }

    usize kept = 0;
    for (usize entry = 0; entry < queue_.Size(); ++entry) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        // 놓을 객체는 놓으며 뺀다(ReleaseSettled).
        slot.queued = HasWork(slot) || slot.detaching || slot.doomed;
        if (slot.queued) {
            queue_[kept++] = index;
        }
    }

    // 줄이기는 실패하지 않는다.
    (void)queue_.TryResize(kept);
    if (context.stats != nullptr) {
        context.stats->Set(StatReplWaitingParent, static_cast<double>(waitingParent));
        context.stats->Set(StatReplAssetWaiting, static_cast<double>(waitingAsset));
    }
}

void NetClientReplication::ReleaseSettled(const NetValueContext& context) noexcept {
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        // 남은 RPC는 객체가 시작한 뒤에 돈다.
        if (slot.detaching && !HasWork(slot) && !(rpcs_ && rpcs_->HasCalls(index, slot))) {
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
    // 번호를 급히 비우는 때에만 남아 있다.
    const bool keepsParts = rpcs_ && rpcs_->Keep(index, slot, true);
    UnwatchParts(slot); // 이제 이쪽의 객체다
    host_->Detach(NetObjectId(index, slot.generation), store_.Object(slot.parts[0].ref),
                  keepsParts);
    NoteStep("released", NetObjectId(index, slot.generation));
    for (Part& part : slot.parts) {
        if (part.ref.IsValid()) {
            part.kept = store_.Object(part.ref);
            DropState(part.ref);
            part.ref = NetStateRef{};
        }

        part.placePending = false;
    }

    Dequeue(index, slot);
    ++progress_;
    slot.changes.Reset();
    slot.origin.Reset();
    slot.placePending = false;
    slot.kept = true;
    slot.detaching = false;
    slot.forced = false;
    --liveCount_;
}

void NetClientReplication::ReportUnfinished(uint32 index, const Slot& slot,
                                            const NetValueContext& context) noexcept {
    CountApplied(context, StatReplDetachedUnfinished);
    const NetSchema& root = store_.Type(slot.parts[0].ref)->Schema();
    if (!slot.spawned && slot.waitingAsset) {
        Log::Error(LogNetRepl,
                   "Object {Index} of {Type} should have been kept, but prefab {Prefab} was still "
                   "loading when its number was reused or the connection was reset",
                   index, root.Name(), OriginOf(slot.origin).prefab);
        return;
    }

    if (!slot.spawned) {
        Log::Error(LogNetRepl,
                   "Object {Index} of {Type} should have been kept, but it was not created in time",
                   index, root.Name());
        return;
    }

    if (!slot.finished) {
        Log::Error(
            LogNetRepl,
            "Object {Index} of {Type} should have been kept, but it was not started when the "
            "connection was reset after an error",
            index, root.Name());
        return;
    }

    uint32 unmade = 0;
    uint32 unstarted = 0;
    uint32 unwritten = 0;
    StringView type = "none";
    StringView name = "none";
    for (const Part& part : slot.parts) {
        unmade += IsUnmade(part) ? 1 : 0;
        if (!part.made) {
            continue;
        }

        unstarted += part.finished ? 0 : 1;
        const NetSchema& schema = store_.Type(part.ref)->Schema();
        const NetFieldMask& dirty = store_.DirtyFields(part.ref);
        for (usize field = 0; field < schema.Fields().Size(); ++field) {
            if (dirty.Test(field) && ++unwritten == 1) {
                type = schema.Name();
                name = schema.Fields()[field].name;
            }
        }
    }

    // 루트는 자리를 잡았고 부분만 남았다.
    if (unmade + unstarted + unwritten == 0 && !slot.unplaced && !slot.placePending) {
        Log::Warning(LogNetRepl,
                     "Object {Index} of {Type} was kept, but some of its subobjects were removed "
                     "or stay where they are, because the objects they are attached to did not "
                     "arrive in time",
                     index, root.Name());
        return;
    }

    if (unmade + unstarted + unwritten == 0) {
        Log::Warning(
            LogNetRepl,
            "Object {Index} of {Type} was kept without the object it should be attached to, "
            "which did not arrive in time",
            index, root.Name());
        return;
    }

    Log::Error(LogNetRepl,
               "Object {Index} of {Type} was kept, but {Count} of its last values were not written "
               "and {Parts} of its subobjects were not created in time. The first value is "
               "{Owner}.{Field}",
               index, root.Name(), unwritten, unmade, type, name);
}

void NetClientReplication::ReleaseUnapplied(const NetValueContext& context) noexcept {
    for (usize entry = 0; entry < queue_.Size();) {
        const uint32 index = queue_[entry];
        Slot& slot = *FindSlot(index);
        if (!slot.detaching || !slot.finished) {
            // 끝내지 않은 것은 부르는 쪽이 없앤다. 버린 것은 버릴 때 알렸다.
            if (slot.detaching && !slot.discarded) {
                ReportUnfinished(index, slot, context);
            }

            ++entry;
            continue;
        }

        const NetObjectId id(index, slot.generation);
        if (HasWork(slot)) {
            ReportUnfinished(index, slot, context);
        }

        for (usize number = 0; number < slot.parts.Size(); ++number) {
            Part& part = slot.parts[number];
            if (part.made && !part.finished) {
                part.made = false;
                host_->DestroySubobject(id, store_.Object(slot.parts[0].ref),
                                        store_.Object(part.ref));
                NoteStep("removed", id, number);
            }
        }

        Release(index, slot, context);
    }
}

void NetClientReplication::Clear(const NetValueContext& given) noexcept {
    const Working working(*this);
    RequireOutsideNotifyGroup();
    ++progress_; // 지난번 뒤에 게임 코드가 돌았다
    stepRevision_ = 0;
    const NetValueContext context = WithReferences(given);
    if (rpcs_) {
        rpcs_->SetStats(given.stats);
    }

    // 남기기로 한 객체를 먼저 놓는다. 그 값에는 아래에서 없앨 객체의 참조가 있을 수 있다.
    if (failure_ == ErrorCode::None) {
        ApplyGroup(Reach::Detaching, context);
        MarkForced(EverySlot);
        ForceRelease(context);
    } else {
        TellRemovals();
        ReleaseUnapplied(context);
    }

    // 나머지는 모두 없앤다. 참조를 다시 쓸 필요가 없다. 놓을 때 IsWaitingFor를 물으므로 uses_는 맨
    // 뒤에 비운다.
    for (const uint32 index : queue_) {
        FindSlot(index)->queued = false; // 하나씩 빼면 수의 제곱만큼 찾는다
    }

    queue_.Clear();
    if (rpcs_) {
        rpcs_->Clear(NetRpcDrop::Disconnected);
    }

    for (uint32 page = 0; page < pages_.Size(); ++page) {
        for (uint32 cell = 0; pages_[page] && cell < PageSlots; ++cell) {
            Slot& slot = pages_[page]->slots[cell];
            if (slot.parts.IsEmpty()) {
                continue;
            }

            const uint32 index = page * PageSlots + cell;
            if (slot.level != 0 && slot.spawned && !slot.kept && !slot.doomed) {
                UnwatchParts(slot);
                host_->Unbind(NetObjectId(index, slot.generation),
                              store_.Object(slot.parts[0].ref));
                NoteStep("unbound", NetObjectId(index, slot.generation));
            } else if (slot.spawned && !slot.kept) {
                const NetDestroyReason reason =
                    slot.doomed ? slot.doomReason : NetDestroyReason::Reset;
                UnwatchParts(slot);
                host_->Destroy(NetObjectId(index, slot.generation),
                               store_.Object(slot.parts[0].ref), reason);
                NoteStep("removed", NetObjectId(index, slot.generation), WholeObject,
                         ReasonText(reason));
            }

            liveCount_ -= slot.kept || slot.stale ? 0 : 1;
            ResetSlot(index, slot);
        }
    }

    uses_.Clear();
    timed_.Reset();
    levels_.Clear();
    mismatches_.Clear();
    mismatchesFull_ = false;
    if (references_) {
        references_->Reset();
    }

    indexBits_ = 0;
    lastRevision_ = 0;
    readRevision_ = 0;
    lastServerTick_ = 0;
    predictedCount_ = 0;
    predictedTick_ = 0;
    readServerTick_ = 0;
    viewTick_ = 0;
    failure_ = ErrorCode::None;
    typeMismatch_ = false;
    if (context.stats != nullptr) {
        context.stats->Set(StatReplUnresolvedRefs, 0.0);
        context.stats->Set(StatReplWaitingParent, 0.0);
        context.stats->Set(StatReplAssetWaiting, 0.0);
    }
}

usize NetClientReplication::ApplyPending(const NetValueContext& given, uint64 nowNs) noexcept {
    const Working working(*this);
    RequireOutsideNotifyGroup();
    if (failure_ != ErrorCode::None) {
        return 0;
    }

    ++progress_; // 지난번 뒤에 게임 코드가 돌았다
    stepRevision_ = 0;
    if (rpcs_) {
        rpcs_->SetStats(given.stats);
    }

    const NetValueContext context = WithReferences(given);
    // 이번 프레임에 온 것을 모두 읽었다. 패킷마다 하면 바로 뒤 패킷의 부모를 놓친다.
    orphans_ = Orphans::All;
    ApplyGroup(Reach::All, context);
    orphans_ = Orphans::None;
    waitClock_.Update(nowNs);
    NoteWaits(nowNs);
    levels_.NoteWaits(nowNs);
    if (rpcs_) {
        rpcs_->NoteStalls(nowNs);
    }

    ReleaseOverdue(context);
    return queue_.Size();
}

void NetClientReplication::RunRpcs(const NetValueContext& given) noexcept {
    const Working working(*this);
    RequireOutsideNotifyGroup();
    if (failure_ != ErrorCode::None || !rpcs_) {
        return;
    }

    ++progress_; // 지난번 뒤에 게임 코드가 돌았다
    stepRevision_ = 0;
    rpcs_->SetStats(given.stats);
    rpcs_->Run(true);
    const NetValueContext context = WithReferences(given);
    FinishDoomed(true, context);
    ReleaseSettled(context);
}

void NetClientReplication::EndRpcs(const NetValueContext& given, NetRpcDrop why) noexcept {
    if (rpcs_) {
        rpcs_->SetStats(given.stats);
        rpcs_->Stop(why);
    }
}

bool NetClientReplication::HasRpcOverflow() const noexcept {
    return rpcs_ && rpcs_->HasOverflowed();
}

usize NetClientReplication::WaitingRpcCount() const noexcept {
    return rpcs_ ? rpcs_->QueuedCount() + rpcs_->HeldCount() : 0;
}

} // namespace rocks::net
