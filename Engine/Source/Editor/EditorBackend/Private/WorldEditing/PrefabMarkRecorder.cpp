#include "PrefabMarkRecorder.h"
#include "PrefabMarkStore.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

const FieldSchema* FindMarkField(const TypeLease& lease, const Guid& id) noexcept {
    for (const FieldSchema& field : lease.Schema().fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

// field를 fields에 한 번만 더한다. 편집 하나의 필드는 몇 개라 그대로 훑는다.
Result<void> AddField(Array<Guid>& fields, const Guid& field) noexcept {
    for (const Guid& known : fields) {
        if (known == field) {
            return Result<void>::Success();
        }
    }

    return fields.TryPushBack(field);
}

// 참조 대상에 처음 본 순서로 번호를 준다.
Result<uint32> NumberTarget(ObjectHandle target, bool weak, void* user) noexcept {
    (void)weak;
    auto& targets = *static_cast<HashMap<ObjectHandle, uint32>*>(user);
    const uint32 next = static_cast<uint32>(targets.Count()) + 1;
    auto entry = targets.FindOrAdd(ObjectHandle(target), uint32(next));
    return entry ? Result<uint32>::Success(*entry.Value().value)
                 : Result<uint32>::Failure(entry.Error());
}

bool SameBytes(Span<const uint8> left, Span<const uint8> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        if (left[index] != right[index]) {
            return false;
        }
    }

    return true;
}

// 표지를 둘 수 없는 자리(Transient, 이벤트, 소유 목록 등)라는 오류인지다.
bool IsUnmarkable(ErrorCode error) noexcept {
    return error == ErrorCode::InvalidArgument || error == ErrorCode::NotFound;
}

// Map과 Set의 값 둘에서 한쪽에만 있거나 값이 다른 key를 marks에 더한다. key의 byte는 명시 key의
// 정규형과 같다. 오류: 손상된 값 CorruptData, 할당 실패.
Result<void> MarkKeys(Allocator& allocator, PrefabNodeRef node, const TypeLease& lease,
                      const FieldSchema& field, const RecordUnit& before, const RecordUnit& after,
                      PrefabExplicitOverrides& marks) noexcept {
    KeyedEntries left(allocator);
    KeyedEntries right(allocator);
    if (auto read = ReadKeyedEntries(before.wireType, before.payload, left); !read) {
        return read;
    }

    if (auto read = ReadKeyedEntries(after.wireType, after.payload, right); !read) {
        return read;
    }

    auto order = [](const KeyedEntry& a, const KeyedEntry& b) noexcept {
        const usize count = a.key.Size() < b.key.Size() ? a.key.Size() : b.key.Size();
        for (usize index = 0; index < count; ++index) {
            if (a.key[index] != b.key[index]) {
                return a.key[index] < b.key[index];
            }
        }

        return a.key.Size() < b.key.Size();
    };
    left.entries.Sort(order);
    right.entries.Sort(order);
    const ValueKind kind = field.value.kind == ValueKind::Set ? field.element.kind : field.key.kind;
    Array<PathKey> changed(allocator);
    usize at = 0;
    usize next = 0;
    while (at < left.entries.Size() || next < right.entries.Size()) {
        const bool takesLeft =
            next == right.entries.Size() ||
            (at < left.entries.Size() && !order(right.entries[next], left.entries[at]));
        const bool takesRight =
            at == left.entries.Size() ||
            (next < right.entries.Size() && !order(left.entries[at], right.entries[next]));
        const KeyedEntry& entry = takesLeft ? left.entries[at] : right.entries[next];
        const bool same =
            takesLeft && takesRight && SameBytes(left.entries[at].value, right.entries[next].value);
        if (!same) {
            if (auto added = changed.TryPushBack(PathKey{kind, entry.key}); !added) {
                return added;
            }
        }

        at += takesLeft ? 1 : 0;
        next += takesRight ? 1 : 0;
    }

    return marks.AddKeys(node, lease, field.id, changed.View());
}

} // namespace

PrefabMarkRecorder::PrefabMarkRecorder(Allocator& allocator, PrefabWorld& prefabs,
                                       PrefabMarkStore& store, TransactionHistory& history) noexcept
    : allocator_(allocator), prefabs_(prefabs), store_(store), history_(history), edits_(allocator),
      touched_(allocator) {
}

Result<void> PrefabMarkRecorder::Start(EditObservers& observers) noexcept {
    if (auto added = observers.Add(*this); !added) {
        return added;
    }

    if (auto added = history_.AddClosingListener(*this); !added) {
        observers.Remove(*this);
        return added;
    }

    if (auto added = history_.AddListener(*this); !added) {
        history_.RemoveClosingListener(*this);
        observers.Remove(*this);
        return added;
    }

    return Result<void>::Success();
}

Result<bool> PrefabMarkRecorder::Locate(ObjectHandle object, Edited& out) const noexcept {
    World& world = prefabs_.GetWorld();
    // 하위 객체는 장부에 없으므로 Outer를 따라 Actor나 Component까지 올라간다.
    ObjectHandle actor{};
    for (ObjectHandle at = object; !at.IsNull() && actor.IsNull();) {
        actor = world.GetOwningActor(at);
        auto outer = world.Objects().GetOuter(world.Access(), at);
        at = outer ? outer.Value() : ObjectHandle{};
    }

    if (actor.IsNull()) {
        return Result<bool>::Success(false);
    }

    const PrefabInstanceRecord* record = prefabs_.FindInstance(prefabs_.InstanceOf(actor));
    if (record == nullptr) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < record->nodes.Size(); ++index) {
        if (record->nodes[index] != object) {
            continue;
        }

        if (auto made = record->archetype->NodeAddress(static_cast<uint32>(index), out.address);
            !made) {
            return Result<bool>::Failure(made.Error());
        }

        out.object = object;
        out.instance = record->key;
        return Result<bool>::Success(true);
    }

    return Result<bool>::Success(false);
}

Result<Array<uint8>> PrefabMarkRecorder::Encode(Edited& edited) const noexcept {
    using Out = Array<uint8>;
    World& world = prefabs_.GetWorld();
    auto lease = world.Objects().AcquireType(world.Access(), edited.object);
    if (!lease) {
        return Result<Out>::Failure(lease.Error());
    }

    Array<Guid> skipped(allocator_);
    for (const FieldSchema& field : lease.Value().Schema().fields) {
        bool wanted = false;
        for (const Guid& id : edited.fields) {
            wanted = wanted || id == field.id;
        }

        if (wanted) {
            continue;
        }

        if (auto added = skipped.TryPushBack(field.id); !added) {
            return Result<Out>::Failure(added.Error());
        }
    }

    ObjectRecordReferences references;
    references.number = &NumberTarget;
    references.user = &edited.targets;
    ObjectRecordOptions options;
    options.skipFields = skipped.View();
    return EncodeObjectRecord(allocator_, world.Objects(), world.Access(), edited.object,
                              references, options);
}

Result<void> PrefabMarkRecorder::Forget(ObjectHandle object, PropertyPath path) noexcept {
    World& world = prefabs_.GetWorld();
    Edited edited(allocator_);
    auto located = Locate(object, edited);
    if (!located || !located.Value()) {
        return Result<void>::Failure(located ? ErrorCode::NotFound : located.Error());
    }

    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const PrefabInstanceRecord& instance =
        *prefabs_.FindInstance(prefabs_.FindInstanceByGuid(edited.instance));
    auto marks = store_.Acquire(instance);
    if (!marks) {
        return Result<void>::Failure(marks.Error());
    }

    if (auto touched = Touch(edited, instance.level, *marks.Value()); !touched) {
        return touched;
    }

    return marks.Value()->Unmark(edited.address, lease.Value(), path.steps);
}

Result<void> PrefabMarkRecorder::Capture(const EditBatch& batch, uint32 objectIndex, Edited& out,
                                         bool& tracked) noexcept {
    auto located = Locate(batch.objects[objectIndex], out);
    if (!located || !located.Value()) {
        tracked = false;
        return located ? Result<void>::Success() : Result<void>::Failure(located.Error());
    }

    tracked = true;
    out.serial = batch.serial;
    out.objectIndex = objectIndex;
    for (const EditItem& item : batch.items) {
        if (auto added = AddField(out.fields, item.path.steps[0].fieldId); !added) {
            return added;
        }
    }

    for (const EditCompanion& companion : batch.companions) {
        if (companion.objectIndex != objectIndex) {
            continue;
        }

        if (auto added = AddField(out.fields, companion.field); !added) {
            return added;
        }
    }

    auto record = Encode(out);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    out.record = Move(record.Value());
    return Result<void>::Success();
}

void PrefabMarkRecorder::OnBeforeEdit(const EditBatch& batch) noexcept {
    if ((batch.origin != EditOrigin::User && batch.origin != EditOrigin::Tool) ||
        HasEditKind(batch.kind, EditChangeKind::ResetToDefault)) {
        return;
    }

    for (usize index = 0; index < batch.objects.Size(); ++index) {
        Edited edited(allocator_);
        bool tracked = false;
        Result<void> captured = Capture(batch, static_cast<uint32>(index), edited, tracked);
        if (captured && tracked) {
            captured = edits_.TryPushBack(Move(edited));
        }

        if (!captured) {
            Log::Error(LogEditorBackend,
                       "An edit of a prefab instance cannot be marked as an override ({Error}); "
                       "it is saved only while the value differs from the prefab",
                       ErrorCodeName(captured.Error()));
        }
    }
}

void PrefabMarkRecorder::OnAfterEdit(const EditBatch& batch) noexcept {
    // 끄는 도중이다. 확정할 때 시작 값과 견준다.
    if (batch.kind == EditChangeKind::Interactive || edits_.IsEmpty()) {
        return;
    }

    for (usize index = 0; index < edits_.Size(); ++index) {
        Edited& edited = edits_[index];
        if (edited.serial != batch.serial || edited.objectIndex >= batch.results.Size()) {
            continue;
        }

        // 끌기의 마지막 쓰기가 실패해도 앞 갱신의 값은 남으므로 쓰기 결과가 아니라 값을 본다.
        if (auto marked = Mark(batch, edited); !marked) {
            Log::Error(LogEditorBackend,
                       "An edit of a prefab instance was not marked as an override ({Error}); it "
                       "is saved only while the value differs from the prefab",
                       ErrorCodeName(marked.Error()));
        }
    }

    Drop(batch.serial);
    // 닫는 도중 다른 구독자가 고친 것이다. 닫기 통지는 다시 오지 않는다.
    if (closing_ != 0 && history_.IsOpen() && history_.OpenId() == closing_) {
        Record();
    }
}

void PrefabMarkRecorder::OnEditCancelled(const EditBatch& batch) noexcept {
    Drop(batch.serial);
}

Result<void> PrefabMarkRecorder::Mark(const EditBatch& batch, Edited& edited) noexcept {
    World& world = prefabs_.GetWorld();
    const PrefabInstanceRecord* instance =
        prefabs_.FindInstance(prefabs_.FindInstanceByGuid(edited.instance));
    auto lease = world.Objects().AcquireType(world.Access(), edited.object);
    if (instance == nullptr || !lease) {
        // 편집 hook이 그 객체를 없앴다.
        return Result<void>::Success();
    }

    auto record = Encode(edited);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    OverrideSet units(allocator_);
    for (const EditItem& item : batch.items) {
        auto added = AddOverrideUnits(lease.Value(), item.path.steps, units);
        if (!added && !IsUnmarkable(added.Error())) {
            return added;
        }
    }

    for (const EditCompanion& companion : batch.companions) {
        if (companion.objectIndex != edited.objectIndex) {
            continue;
        }

        const PathStep step{companion.field};
        auto added = AddOverrideUnits(lease.Value(), Span<const PathStep>(&step, 1), units);
        if (!added && !IsUnmarkable(added.Error())) {
            return added;
        }
    }

    auto marks = store_.Acquire(*instance);
    if (!marks) {
        return Result<void>::Failure(marks.Error());
    }

    RecordUnitIndex before(allocator_);
    RecordUnitIndex after(allocator_);
    if (auto opened = before.Open(edited.record.View()); !opened) {
        return opened;
    }

    if (auto opened = after.Open(record.Value().View()); !opened) {
        return opened;
    }

    for (usize index = 0; index < units.Count(); ++index) {
        const Span<const Guid> unit = units.At(index);
        const FieldSchema* field = FindMarkField(lease.Value(), unit[0]);
        RecordUnit left;
        RecordUnit right;
        bool hasLeft = false;
        bool hasRight = false;
        // 값이 없는 Optional struct의 멤버는 기록에 없는 것과 같다.
        auto read = before.Find(unit, left, hasLeft);
        if (!read && read.Error() != ErrorCode::TypeMismatch) {
            return read;
        }

        read = after.Find(unit, right, hasRight);
        if (!read && read.Error() != ErrorCode::TypeMismatch) {
            return read;
        }

        if (field == nullptr || (!hasLeft && !hasRight)) {
            continue;
        }

        if (hasLeft && hasRight) {
            auto same = SameWireValue(allocator_, left.wireType, left.payload, right.wireType,
                                      right.payload);
            if (!same) {
                return Result<void>::Failure(same.Error());
            }

            if (same.Value()) {
                continue;
            }
        }

        if (auto touched = Touch(edited, instance->level, *marks.Value()); !touched) {
            return touched;
        }

        if (unit.Size() == 1 && IsPrefabKeyField(*field)) {
            if (hasLeft && hasRight) {
                auto keys = MarkKeys(allocator_, edited.address, lease.Value(), *field, left, right,
                                     *marks.Value());
                if (!keys && !IsUnmarkable(keys.Error())) {
                    return keys;
                }
            }

            continue;
        }

        PathStep steps[MaxPropertyPathSteps];
        for (usize step = 0; step < unit.Size(); ++step) {
            steps[step].fieldId = unit[step];
        }

        auto added = marks.Value()->Add(edited.address, lease.Value(),
                                        Span<const PathStep>(steps, unit.Size()));
        if (!added && !IsUnmarkable(added.Error())) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabMarkRecorder::Touch(const Edited& edited, ObjectHandle level,
                                       const PrefabExplicitOverrides& marks) noexcept {
    if (!history_.IsOpen()) {
        return Result<void>::Success();
    }

    for (const Touched& known : touched_) {
        if (known.object == edited.object) {
            return Result<void>::Success();
        }
    }

    Touched touched(allocator_);
    touched.instance = edited.instance;
    touched.level = level;
    touched.object = edited.object;
    touched.address.node = edited.address.node;
    if (auto copied = touched.address.instancePath.TryAppend(edited.address.instancePath.View());
        !copied) {
        return copied;
    }

    if (auto copied = marks.CopyNode(edited.address, touched.before); !copied) {
        return copied;
    }

    return touched_.TryPushBack(Move(touched));
}

void PrefabMarkRecorder::Record() noexcept {
    auto made = UniquePtr<PrefabMarkStep>::TryMake(allocator_, allocator_, store_);
    Result<void> recorded = made ? Result<void>::Success() : Result<void>::Failure(made.Error());
    for (usize index = 0; recorded && index < touched_.Size(); ++index) {
        Touched& touched = touched_[index];
        const PrefabExplicitOverrides* marks = store_.Find(touched.instance, touched.level);
        if (marks == nullptr) {
            continue;
        }

        PrefabExplicitNode after(allocator_);
        recorded = marks->CopyNode(touched.address, after);
        PrefabMarkEntry entry(allocator_);
        if (recorded) {
            recorded = DiffPrefabExplicitNodes(touched.before, after, entry.change);
        }

        if (!recorded || entry.change.IsEmpty()) {
            continue;
        }

        entry.instance = touched.instance;
        entry.level = touched.level;
        entry.object = touched.object;
        entry.address = Move(touched.address);
        recorded = made.Value()->Add(Move(entry));
    }

    touched_.Clear();
    if (recorded && !made.Value()->IsEmpty()) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = history_.RecordStructural(step);
    }

    if (!recorded) {
        Log::Error(LogEditorBackend,
                   "The override marks of an edit could not be recorded ({Error}); undoing the "
                   "edit leaves the values marked as overrides",
                   ErrorCodeName(recorded.Error()));
    }
}

void PrefabMarkRecorder::Restore() noexcept {
    for (const Touched& touched : touched_) {
        PrefabExplicitOverrides* marks = store_.Find(touched.instance, touched.level);
        if (marks == nullptr) {
            continue;
        }

        PrefabExplicitNode now(allocator_);
        PrefabExplicitChange change(allocator_);
        Result<void> restored = marks->CopyNode(touched.address, now);
        if (restored) {
            restored = DiffPrefabExplicitNodes(touched.before, now, change);
        }

        if (restored) {
            restored = marks->ChangeNode(touched.address, change.removed, change.added);
        }

        if (!restored) {
            Log::Error(LogEditorBackend,
                       "The override marks of a cancelled edit could not be restored ({Error}); "
                       "the values stay marked as overrides",
                       ErrorCodeName(restored.Error()));
        }
    }

    touched_.Clear();
}

void PrefabMarkRecorder::OnTransactionClosing(TransactionHistory& history, uint64 id) noexcept {
    (void)history;
    closing_ = id;
    Record();
}

void PrefabMarkRecorder::OnTransactionEvent(const TransactionEvent& event) noexcept {
    switch (event.kind) {
    case TransactionEventKind::Canceled:
        Restore();
        closing_ = 0;
        break;
    case TransactionEventKind::Started:
    case TransactionEventKind::Finalized:
        // 일부를 되돌리지 못한 취소도 Finalized로 끝난다. 그 값들은 남았으므로 표지도 둔다.
        touched_.Clear();
        closing_ = 0;
        break;
    default:
        break;
    }
}

void PrefabMarkRecorder::Drop(uint64 serial) noexcept {
    usize kept = 0;
    for (usize index = 0; index < edits_.Size(); ++index) {
        if (edits_[index].serial == serial) {
            continue;
        }

        if (kept != index) {
            edits_[kept] = Move(edits_[index]);
        }

        ++kept;
    }

    (void)edits_.TryRemoveAt(kept, edits_.Size() - kept);
}

} // namespace rocks::editor::detail
