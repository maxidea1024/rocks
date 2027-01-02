#include "NetClientReferences.h"
#include "NetCompareReferences.h"
#include "NetFieldChange.h"
#include "NetReplicationLog.h"
#include "NetSumReferences.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <NetBase/NetMemory.h>
#include <NetReplication/NetClientReplication.h>
#include <NetReplication/NetReplicationStats.h>
#include <NetReplication/NetTypeNames.h>
#include <Object/ContainerValueOps.h>
#include <Object/NetApplyContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>

// 받은 값으로 무엇이 바뀌었는지 가리고 알리는 부분이다(Docs/Design/GameNetworking 6.19·6.20절).
namespace rocks::net {

namespace {

// 이보다 많은 필드는 통계로만 센다.
constexpr usize MaxReportedFields = 64;

// 필드마다 한 번만 로그로 알린다.
bool IsFirstReport(Array<Guid>& reported, const Guid& field) noexcept {
    for (const Guid& known : reported) {
        if (known == field) {
            return false;
        }
    }

    return reported.Size() < MaxReportedFields && static_cast<bool>(reported.TryPushBack(field));
}

bool IsElementContainer(const NetTypeSchema& type, NetTypeSchema::FieldRange range) noexcept {
    return range.count == 1 && IsKeyedForm(type.Schema().FieldNode(range.first).form);
}

} // namespace

Result<NetFieldChange*> NetClientReplication::BeginChange(Slot& slot, const Part& part,
                                                          uint32 number, const Object& object,
                                                          const NetValueContext& given) noexcept {
    using Begun = Result<NetFieldChange*>;
    if (!slot.changes) {
        auto made = UniquePtr<NetFieldChanges>::TryMake(NetAllocator());
        if (!made) {
            return Begun::Failure(made.Error());
        }

        slot.changes = Move(made.Value());
    }

    Array<NetFieldChange>& entries = slot.changes->entries;
    if (auto reserved = entries.TryEnsureCapacity(entries.Size() + 1); !reserved) {
        return Begun::Failure(reserved.Error());
    }

    const NetTypeSchema& type = *store_.Type(part.ref);
    const NetTypeSchema::FieldRange range = type.SchemaFields(number);
    NetFieldChange change;
    change.state = part.ref;
    change.number = number;
    if (auto reserved = change.before.TryReserve(range.count); !reserved) {
        return Begun::Failure(reserved.Error());
    }

    if (!part.finished) {
        change.kind = NetApplyKind::Initial;
        change.unchecked = true;
        if (auto reserved = change.after.TryReserve(range.count); !reserved) {
            return Begun::Failure(reserved.Error());
        }
    }

    const NetValueContext context = ForComparing();
    for (uint32 field = range.first; field < range.first + range.count; ++field) {
        auto value = type.Schema().QuantizeForCompare(field, type.Value(object, field), context);
        if (!value && value.Error() == ErrorCode::OutOfMemory) {
            return Begun::Failure(value.Error());
        }

        // 양자화할 수 없는 값이면 견줄 수 없다는 표시로 빈 칸을 남긴다.
        (void)change.before.TryPushBack(value ? Move(value.Value()) : NetComparedValue());
    }

    if (auto kept = KeepPrevious(change, type, object, given); !kept) {
        return Begun::Failure(kept.Error());
    }

    (void)entries.TryPushBack(Move(change));
    return Begun::Success(&entries.Last());
}

Result<void> NetClientReplication::KeepPrevious(NetFieldChange& change, const NetTypeSchema& type,
                                                const Object& object,
                                                const NetValueContext& given) noexcept {
    const NetTypeSchema::FieldRange range = type.SchemaFields(change.number);
    const RuntimeFieldOps& ops = *type.Type().FieldOps(type.Type().NetFieldAt(change.number));
    const RuntimeValueOps* wanted =
        ops.onReplicated != nullptr ? ops.onReplicated->previousOps : nullptr;
    const RuntimeValueOps* copied = wanted;
    if (copied == nullptr && IsElementContainer(type, range) &&
        registry_->HasSubscribers(access_, store_.Object(change.state), ops.fieldId)) {
        copied = &type.Schema().FieldNode(range.first).container->values();
    }

    if (copied == nullptr || copied->copy == nullptr) {
        return Result<void>::Success();
    }

    auto made = change.previous.TryAssign(*copied, type.Value(object, range.first));
    if (made || IsTransient(made.Error())) {
        return made;
    }

    // 다시 해도 복사할 수 없는 값이다. 그렇다고 받은 값을 버리지 않는다.
    change.previousLost = true;
    if (given.stats != nullptr) {
        given.stats->Add(StatReplPreviousLost);
    }

    if (IsFirstReport(reportedCopies_, ops.fieldId)) {
        Log::Error(LogNetRepl,
                   "The previous {Field} of a {Type} could not be copied: {Error}. Its listeners "
                   "get an empty previous value",
                   type.Schema().Fields()[range.first].name, type.Schema().Name(),
                   ErrorCodeName(made.Error()));
    }

    return wanted != nullptr ? change.previous.TryMake(*wanted) : Result<void>::Success();
}

void NetClientReplication::Compare(NetFieldChange& change, const Object& object) noexcept {
    const NetTypeSchema& type = *store_.Type(change.state);
    const NetTypeSchema::FieldRange range = type.SchemaFields(change.number);
    const NetValueContext context = ForComparing();
    change.changed = false;
    change.after.Clear();
    for (uint32 member = 0; member < range.count; ++member) {
        const uint32 field = range.first + member;
        const NetComparedValue& before = change.before[member];
        auto now = type.Schema().QuantizeForCompare(field, type.Value(object, field), context);
        // 견줄 수 없으면 바뀐 것으로 친다. 같은 값을 한 번 더 알려도 바뀐 값을 빠뜨리지는 않는다.
        change.changed = change.changed || !now || before.IsEmpty() ||
                         !type.Schema().IsSame(before, now.Value());
        if (change.unchecked) {
            (void)change.after.TryPushBack(now ? Move(now.Value()) : NetComparedValue());
        }
    }
}

// 새 객체를 모두 끝낸 뒤에 한꺼번에 본다. 뒤에 끝난 객체의 코드가 앞 객체를 덮을 수 있다.
bool NetClientReplication::CheckFirstValues(Reach reach, const NetValueContext& context) noexcept {
    bool found = false;
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || !slot.changes) {
            continue;
        }

        const ObjectHandle root = store_.Object(slot.parts[0].ref);
        if (host_->PhaseOf(root, root) == NetObjectPhase::Ending) {
            continue; // 남은 통지를 버릴 객체다
        }

        for (NetFieldChange& change : slot.changes->entries) {
            found = CheckFirstValue(slot, change, context) || found;
        }
    }

    return found;
}

bool NetClientReplication::CheckFirstValue(Slot& slot, NetFieldChange& change,
                                           const NetValueContext& context) noexcept {
    const Part* owner = nullptr;
    for (const Part& part : slot.parts) {
        owner = part.ref == change.state ? &part : owner;
    }

    if (!change.unchecked || !owner->finished) {
        return false;
    }

    change.unchecked = false;
    if (slot.finalPlace && change.state == slot.parts[slot.placement].ref) {
        return false; // 우리가 바꾸었다(UseFinalPlace)
    }

    const Array<NetComparedValue> after = Move(change.after);
    const auto borrowed = registry_->Resolve<Object>(access_, store_.Object(change.state));
    const auto object =
        borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
    if (!change.ready || !object) {
        return false; // 아직 다 쓰지 못했거나 게임이 없앴다
    }

    const NetTypeSchema& type = *store_.Type(change.state);
    const uint32 first = type.SchemaFields(change.number).first;
    for (uint32 member = 0; member < after.Size(); ++member) {
        const uint32 field = first + member;
        if (store_.FieldRevisions(change.state)[field] == 0 || change.rejected.Test(member)) {
            continue; // 나뉜 필드의 이 멤버는 받은 적이 없거나 객체가 받지 않았다
        }

        const auto now = type.Schema().QuantizeForCompare(field, type.Value(*object.Value(), field),
                                                          ForComparing());
        // 다 쓴 뒤의 값을 남기지 못했거나 지금 값을 견줄 메모리가 없으면 덮였는지 모른다. 그냥 다시
        // 쓴다.
        const bool unknown =
            after[member].IsEmpty() || (!now && now.Error() == ErrorCode::OutOfMemory);
        if (!unknown && now && type.Schema().IsSame(after[member], now.Value())) {
            continue;
        }

        store_.MarkDirty(change.state, NetTypeSchema::FieldRange{.first = field, .count = 1});
        change.restored = true;
        if (unknown) {
            continue;
        }

        if (context.stats != nullptr) {
            context.stats->Add(StatReplInitialOverwritten);
        }

        const NetSchemaField& schemaField = type.Schema().Fields()[field];
        if (!IsReleaseBuild && IsFirstReport(reportedOverwrites_, schemaField.id)) {
            Log::Warning(LogNetRepl,
                         "A new {Type} overwrote the received {Field} while it started. The "
                         "received value is written again. Check HasAuthority() before setting it",
                         type.Schema().Name(), schemaField.name);
        }
    }

    return change.restored;
}

void NetClientReplication::CloseChanges(Slot& slot) noexcept {
    for (const Part& part : slot.parts) {
        if (part.ref.IsValid()) {
            store_.KeepDirty(part.ref, NetFieldMask{});
        }
    }

    if (!slot.changes) {
        return;
    }

    for (NetFieldChange& change : slot.changes->entries) {
        if (change.ready) {
            continue;
        }

        // 되돌리지 못한 필드에는 게임 코드가 스스로 쓴 값이 남는다. 이미 아는 값이다.
        change.ready = true;
        change.told = change.restored;
        const auto borrowed = registry_->Resolve<Object>(access_, store_.Object(change.state));
        if (const auto object =
                borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
            object) {
            Compare(change, *object.Value());
        }
    }

    slot.changes->RemoveTold();
}

void NetClientReplication::SortChanges(Slot& slot) noexcept {
    for (NetFieldChange& change : slot.changes->entries) {
        for (usize part = 0; part < slot.parts.Size(); ++part) {
            if (slot.parts[part].ref == change.state) {
                change.order = uint64{part} << 32 | change.number;
            }
        }
    }

    slot.changes->entries.Sort(
        [](const NetFieldChange& left, const NetFieldChange& right) noexcept {
            return left.order < right.order;
        });
}

void NetClientReplication::TellChanges(Reach reach) noexcept {
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (Includes(reach, slot) && slot.changes) {
            SortChanges(slot);
        }
    }

    // 새 객체의 첫 값을 모두 알린 뒤에 있던 객체의 것을 알린다.
    for (const NetApplyKind kind : {NetApplyKind::Initial, NetApplyKind::Update}) {
        for (const uint32 index : queue_) {
            Slot& slot = *FindSlot(index);
            if (Includes(reach, slot) && slot.changes) {
                TellObject(index, slot, kind);
            }
        }
    }

    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (slot.changes) {
            slot.changes->RemoveTold();
            if (slot.changes->entries.IsEmpty()) {
                slot.changes.Reset();
            }
        }
    }
}

void NetClientReplication::TellObject(uint32 index, Slot& slot, NetApplyKind kind) noexcept {
    const NetObjectId id(index, slot.generation);
    const ObjectHandle root = store_.Object(slot.parts[0].ref);
    for (NetFieldChange& change : slot.changes->entries) {
        const Part& part = slot.parts[static_cast<usize>(change.order >> 32)];
        if (change.kind != kind || !change.ready || change.told || !part.finished) {
            continue;
        }

        change.told = true;
        if ((change.changed || change.restored) &&
            !TellChange(id, root, store_.Object(change.state), *store_.Type(change.state),
                        change)) {
            // 끝나는 객체의 남은 통지는 버린다.
            for (NetFieldChange& rest : slot.changes->entries) {
                rest.told = true;
            }
        }
    }
}

bool NetClientReplication::TellChange(NetObjectId id, ObjectHandle root, ObjectHandle object,
                                      const NetTypeSchema& type, NetFieldChange& change) noexcept {
    enum class Listener : uint8 {
        Apply,
        Subscribers,
        Function,
    };
    const NetTypeSchema::FieldRange range = type.SchemaFields(change.number);
    const RuntimeFieldOps& ops = *type.Type().FieldOps(type.Type().NetFieldAt(change.number));
    const bool elements = IsElementContainer(type, range);
    // 첫 값은 시작하기 전에 들어가 있었다. 되돌린 값은 게임 코드가 옛 값으로 맞춘 것을 다시 맞춘다.
    const bool derived = change.kind != NetApplyKind::Initial || change.restored;
    bool noted = false;
    NetElementIndices indices;
    NetApplyContext notice{.kind = change.kind,
                           .object = object,
                           .field = ops.fieldId,
                           .previous = change.previousLost ? nullptr : change.previous.Get(),
                           .elements = elements ? &indices : nullptr};
    for (const Listener listener : {Listener::Apply, Listener::Subscribers, Listener::Function}) {
        const bool listens =
            listener == Listener::Apply ? derived && ops.apply != nullptr
            : listener == Listener::Subscribers
                ? derived && registry_->HasSubscribers(access_, object, ops.fieldId)
                : ops.onReplicated != nullptr;
        if (!listens) {
            continue;
        }

        // 앞의 코드가 객체를 없앴을 수 있다.
        if (host_->PhaseOf(root, root) == NetObjectPhase::Ending) {
            return false;
        }

        const NetObjectPhase phase = host_->PhaseOf(root, object);
        const auto borrowed = registry_->Resolve<Object>(access_, object);
        const auto target =
            borrowed ? borrowed.Value().Get() : Result<Object*>::Failure(borrowed.Error());
        if (phase == NetObjectPhase::Ending || !target) {
            return true;
        }

        notice.beforeBeginPlay = phase == NetObjectPhase::BeforePlay;
        if (elements) {
            // 앞의 코드가 컨테이너를 고쳤을 수 있으므로 부를 때마다 다시 견준다.
            indices = DescribeElements(type, change, *target.Value());
        }

        if (!noted) {
            noted = true;
            const usize position = type.Type().NetFieldAt(change.number);
            NoteStep("told", id, static_cast<usize>(change.order >> 32),
                     NetFieldName(type.Type().Schema().fields[position]), ": ");
        }

        if (listener == Listener::Subscribers) {
            if (auto told = registry_->NotifyReplicated(access_, object, ops.fieldId, notice);
                !told) {
                Log::Error(LogNetRepl, "The subscribers of a {Type} did not hear a change: {Error}",
                           type.Schema().Name(), ErrorCodeName(told.Error()));
            }

            continue;
        }

        const ObjectAccessScope scope(access_);
        const NetApplyScope applied(notice);
        if (listener == Listener::Apply) {
            ops.apply(*target.Value());
        } else {
            ops.onReplicated->call(*target.Value(), change.previous.Get());
        }
    }

    return true;
}

NetElementIndices NetClientReplication::DescribeElements(const NetTypeSchema& type,
                                                         const NetFieldChange& change,
                                                         const Object& object) noexcept {
    NetElementIndices whole;
    whole.wholeChanged = true;
    if (change.previousLost || change.previous.Get() == nullptr) {
        return whole;
    }

    const NetSchema& schema = type.Schema();
    const uint32 field = type.SchemaFields(change.number).first;
    const void* value = type.Value(object, field);
    auto now = schema.QuantizeForCompare(field, value, ForComparing());
    if (!now && now.Error() == ErrorCode::OutOfMemory) {
        return whole;
    }

    const NetComparedValue after = now ? Move(now.Value()) : NetComparedValue();
    return schema.DiffElements(field, change.before[0], change.previous.Get(), after, value,
                               elements_, ForComparing())
               ? elements_.View()
               : whole;
}

void NetClientReplication::TellRoles(Reach reach) noexcept {
    for (const uint32 index : queue_) {
        Slot& slot = *FindSlot(index);
        if (!Includes(reach, slot) || !slot.finished ||
            (slot.toldOwned == slot.storedOwned &&
             slot.toldControlling == slot.storedControlling)) {
            continue;
        }

        slot.toldOwned = slot.storedOwned;
        slot.toldControlling = slot.storedControlling;
        const ObjectHandle root = store_.Object(slot.parts[0].ref);
        if (host_->PhaseOf(root, root) != NetObjectPhase::Ending) {
            NoteStep("told", NetObjectId(index, slot.generation), WholeObject, "role", ": ");
            host_->OnRoleChanged(NetObjectId(index, slot.generation), root,
                                 RoleFor(slot.storedControlling), slot.storedOwned);
        }
    }
}

// 값을 쓰는 동안 돈 원소의 생성자나 소멸자가 객체를 고쳤다. 반쯤 쓴 값을 보이지 않으려고 막았다.
void NetClientReplication::ReportSuppressed(ObjectHandle object, Guid field, uint32 count,
                                            const NetValueContext& context) noexcept {
    if (context.stats != nullptr) {
        context.stats->Add(StatReplSuppressedNotifications, count);
    }

    if (!IsFirstReport(reportedSuppressions_, field)) {
        return;
    }

    const auto type = registry_->AcquireType(access_, object);
    const usize position = type ? type.Value().FieldIndex(field) : TypeLease::NoField;
    if (position == TypeLease::NoField) {
        return;
    }

    Log::Error(LogNetRepl,
               "Code that ran while a received value was written changed {Field} of a {Type}. Its "
               "subscribers were not told",
               NetFieldName(type.Value().Schema().fields[position]), NetTypeName(type.Value()));
}

} // namespace rocks::net
