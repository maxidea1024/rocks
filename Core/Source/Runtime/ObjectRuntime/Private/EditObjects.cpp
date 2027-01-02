#include <Object/EditObjects.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "EditUndoReferences.h"
#include "PropertyPathInternal.h"

#include <Base/PlacementNew.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/FieldValueSame.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/ObjectRegistry.h>

// 편집 진입점(Object/EditObjects.h — Docs/Design/ChangeNotification.ko.md CN-D17–CN-D19·CN-D27)의
// 구현이다: 관찰자 발행, 다중 선택 순서(같은 값 제외 → CanEdit → 동반 필드 → Before → 쓰기 →
// After), 짝 불변식, Interactive 편집, undo 기록·적용(CN-D28)과 그 둘이 함께 쓰는 setter 없는 원자
// 되쓰기.
namespace rocks {

namespace {

inline constexpr LogCategory LogObjectEdit{"Object.Edit"};

} // namespace

EditObservers::EditObservers(Allocator& allocator) noexcept : entries_(allocator) {
}

Result<void> EditObservers::Add(EditObserver& observer) noexcept {
    for (const Entry& entry : entries_) {
        if (entry.observer == &observer) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return entries_.TryPushBack(Entry{&observer, nextSerial_++});
}

void EditObservers::Remove(EditObserver& observer) noexcept {
    for (usize index = 0; index < entries_.Size(); ++index) {
        if (entries_[index].observer != &observer) {
            continue;
        }

        // 발행 중이면 자리를 비워 두고 가장 바깥 발행이 끝날 때 줄인다(제거는 즉시 효력).
        if (dispatching_ != 0) {
            entries_[index].observer = nullptr;
            removed_ = true;
        } else {
            (void)entries_.TryRemoveAt(index);
        }

        return;
    }
}

usize EditObservers::Count() const noexcept {
    usize count = 0;
    for (const Entry& entry : entries_) {
        count += entry.observer ? 1 : 0;
    }

    return count;
}

// 관찰자 발행이다(EditObservers의 friend): limit보다 먼저 등록되고 아직 등록된 관찰자에게만 보낸다.
struct EditDispatch {
    static uint64 Limit(const EditObservers* list) noexcept {
        return list ? list->nextSerial_ : 0;
    }

    template <class Call>
    static void Each(EditObservers* list, uint64 limit, Call&& call) noexcept {
        if (!list) {
            return;
        }

        ++list->dispatching_;
        for (usize index = 0; index < list->entries_.Size(); ++index) {
            const EditObservers::Entry entry = list->entries_[index];
            if (entry.observer && entry.serial < limit) {
                call(*entry.observer);
            }
        }

        if (--list->dispatching_ == 0 && list->removed_) {
            list->removed_ = false;
            for (usize index = list->entries_.Size(); index > 0; --index) {
                if (!list->entries_[index - 1].observer) {
                    (void)list->entries_.TryRemoveAt(index - 1);
                }
            }
        }
    }
};

namespace {

// 필드 통지 묶음을 연다. 열 수 없으면 원인을 남기고 빈 묶음이다(그 편집의 필드 통지는 바로 나간다 —
// 통지를 잃지는 않는다).
NotifyGroup OpenNotifyGroup(ObjectRegistry& registry, const ObjectAccessContext& access) noexcept {
    auto opened = registry.BeginNotifyGroup(access);
    if (!opened) {
        Log::Error(LogObjectEdit,
                   "Edit could not open a notify group; field notifications are sent immediately: "
                   "{Error}",
                   StringView(ErrorCodeName(opened.Error())));
        return NotifyGroup();
    }

    return Move(opened.Value());
}

// objects 중 items 하나라도 문지기(EditGuard)나 타입 hook canEdit이 거부한 첫 대상의 색인이다(모두
// 받으면 NoTargetIndex). 질문 출처는 origin이다. 타입 조회·Resolve 오류는 그 오류다.
Result<uint32> FindRefusedTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 Span<const ObjectHandle> objects, Span<const EditItem> items,
                                 EditOrigin origin) noexcept {
    const EditObservers* observers = registry.GetEditObservers();
    const bool isReplay = origin == EditOrigin::Propagation || origin == EditOrigin::Undo;
    const EditGuard* guard = observers != nullptr && !isReplay ? observers->Guard() : nullptr;
    for (uint32 index = 0; index < objects.Size(); ++index) {
        auto lease = registry.AcquireType(access, objects[index]);
        if (!lease) {
            return Result<uint32>::Failure(lease.Error());
        }

        // hook이 없는 타입도 문지기에는 묻는다.
        for (usize item = 0; guard != nullptr && item < items.Size(); ++item) {
            const PropertyPath& path = items[item].path;
            if (!guard->AllowsEdit(objects[index],
                                   EditQuery{path.steps[0].fieldId, path, origin})) {
                return Result<uint32>::Success(index);
            }
        }

        const RuntimeTypeOps::EditHookOps hooks = lease.Value().Ops().editHooks;
        if (!hooks.canEdit) {
            continue;
        }

        auto borrowed = registry.Resolve<Object>(access, objects[index]);
        if (!borrowed) {
            return Result<uint32>::Failure(borrowed.Error());
        }

        auto target = borrowed.Value().Get();
        if (!target) {
            return Result<uint32>::Failure(target.Error());
        }

        for (const EditItem& item : items) {
            const EditQuery query{item.path.steps[0].fieldId, item.path, origin};
            ObjectAccessScope scope(access);
            if (!hooks.canEdit(*target.Value(), query)) {
                return Result<uint32>::Success(index);
            }
        }
    }

    return Result<uint32>::Success(NoTargetIndex);
}

// 편집 하나의 실행 문맥이다(객체 목록은 같은 값을 뺀 뒤 — 순서 유지). observers·limit은 관찰자
// Before 때의 목록과 발행 한도다: After·Cancelled는 그 목록이 지금도 걸려 있을 때만 보낸다(CN-D18
// 짝 규칙 — 편집 중 목록이 바뀌면 새 목록은 Before를 받지 않았다).
struct EditRun {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Span<const EditItem> items;
    EditOrigin origin;
    Span<const ObjectHandle> objects;
    // objects[i]의 원래 요청 색인이다(쓰기 콜백의 objectIndex — 같은 값 판정과 같은 색인).
    Span<const uint32> requests;
    EditObservers* observers = nullptr;
    uint64 limit = 0;
    // 편집 진입점 호출의 번호다(EditBatch::serial).
    uint64 serial = 0;
    // 편집 동반 필드다(CN-D31 — (1b)에서 모은 뒤 Before·After·Cancelled batch에 싣는다).
    Span<const EditCompanion> companions{};

    EditChange Change(uint32 objectIndex, uint32 itemIndex, EditChangeKind kind) const noexcept {
        const EditItem& item = items[itemIndex];
        EditChange change;
        change.object = objects[objectIndex];
        change.memberField = item.path.steps[0].fieldId;
        change.path = item.path;
        change.pathIndex = itemIndex;
        change.kind = kind == EditChangeKind::General ? item.kind : kind;
        change.elementIndex = item.elementIndex;
        change.origin = origin;
        change.objectIndex = objectIndex;
        change.batchSize = static_cast<uint32>(objects.Size());
        return change;
    }

    EditBatch Batch(EditChangeKind kind, Span<const EditObjectResult> results) const noexcept {
        return EditBatch{objects, items, origin, kind, results, {}, serial, companions};
    }

    template <class Call>
    void Dispatch(Call&& call) const noexcept {
        if (observers && registry.GetEditObservers() == observers) {
            EditDispatch::Each(observers, limit, call);
        }
    }

    // 객체의 편집 hook 칸이다(타입 조회 실패는 그 오류).
    Result<RuntimeTypeOps::EditHookOps> Hooks(ObjectHandle object) const noexcept {
        auto lease = registry.AcquireType(access, object);
        if (!lease) {
            return Result<RuntimeTypeOps::EditHookOps>::Failure(lease.Error());
        }

        return Result<RuntimeTypeOps::EditHookOps>::Success(lease.Value().Ops().editHooks);
    }

    // (1) 객체·항목마다 CanEdit이다(하나라도 거짓이면 Unsupported).
    Result<void> CheckCanEdit() const noexcept {
        auto refused = FindRefusedTarget(registry, access, objects, items, origin);
        if (!refused) {
            return Result<void>::Failure(refused.Error());
        }

        return refused.Value() == NoTargetIndex ? Result<void>::Success()
                                                : Result<void>::Failure(ErrorCode::Unsupported);
    }

    // 객체 하나의 BeforeEdit를 항목 순서로 부른다. 성공한 항목 수를 succeeded에 둔다.
    Result<void> BeforeObject(uint32 objectIndex, EditChangeKind kind,
                              uint32& succeeded) const noexcept {
        succeeded = 0;
        auto hooks = Hooks(objects[objectIndex]);
        if (!hooks) {
            return Result<void>::Failure(hooks.Error());
        }

        if (!hooks.Value().beforeEdit) {
            succeeded = static_cast<uint32>(items.Size());
            return Result<void>::Success();
        }

        auto borrowed = registry.Resolve<Object>(access, objects[objectIndex]);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto target = borrowed.Value().Get();
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        for (uint32 item = 0; item < items.Size(); ++item) {
            ObjectAccessScope scope(access);
            if (auto before =
                    hooks.Value().beforeEdit(*target.Value(), Change(objectIndex, item, kind));
                !before) {
                return before;
            }

            ++succeeded;
        }

        return Result<void>::Success();
    }

    // 객체 하나의 처음 count 항목에 AfterEdit를 부른다(객체가 죽었으면 부르지 않는다 — 부를
    // 객체가 없다).
    void AfterObject(uint32 objectIndex, uint32 count, EditChangeKind kind,
                     const EditObjectResult& result) const noexcept {
        if (count == 0) {
            return;
        }

        auto hooks = Hooks(objects[objectIndex]);
        if (!hooks || !hooks.Value().afterEdit) {
            return;
        }

        auto borrowed = registry.Resolve<Object>(access, objects[objectIndex]);
        if (!borrowed) {
            return;
        }

        auto target = borrowed.Value().Get();
        if (!target) {
            return;
        }

        for (uint32 item = 0; item < count; ++item) {
            EditChange change = Change(objectIndex, item, kind);
            change.write = result.write;
            change.changed = result.changed;
            change.cancelled = result.cancelled;
            change.result = result.result;
            ObjectAccessScope scope(access);
            hooks.Value().afterEdit(*target.Value(), change);
        }
    }

    // (2) 관찰자 Before → 객체·항목마다 BeforeEdit다. 실패하면 이미 Before를 받은 객체에
    // AfterEdit(cancelled)·관찰자 OnEditCancelled를 보내고 그 오류다.
    Result<void> RunBefore(EditChangeKind kind) const noexcept {
        const EditBatch batch = Batch(kind, {});
        Dispatch([&batch](EditObserver& observer) noexcept { observer.OnBeforeEdit(batch); });
        for (uint32 index = 0; index < objects.Size(); ++index) {
            uint32 succeeded = 0;
            auto before = BeforeObject(index, kind, succeeded);
            if (before) {
                continue;
            }

            EditObjectResult cancelled;
            cancelled.cancelled = true;
            for (uint32 done = 0; done < index; ++done) {
                cancelled.object = objects[done];
                AfterObject(done, static_cast<uint32>(items.Size()), kind, cancelled);
            }

            cancelled.object = objects[index];
            AfterObject(index, succeeded, kind, cancelled);
            Dispatch(
                [&batch](EditObserver& observer) noexcept { observer.OnEditCancelled(batch); });
            return before;
        }

        return Result<void>::Success();
    }
};

// (1b) 객체·항목마다 동반 필드 hook이다(Docs/Design/ChangeNotification.ko.md CN-D31): 객체마다 알린
// 필드를 검사해(그 형의 최상위 필드여야 한다) 같은 객체 안의 중복과 편집 항목의 최상위 필드를 빼고
// out에 objectIndex 순으로 둔다. hook은 kind로 만든 EditChange를 받는다(같은 편집의 BeforeEdit와
// 같다). 실패하면 원인을 남기고 그 오류다(out은 그대로 버린다).
Result<void> CollectCompanions(const EditRun& run, EditChangeKind kind,
                               Array<EditCompanion>& out) noexcept {
    Array<Guid> fields(run.registry.ObjectAllocator());
    for (uint32 objectIndex = 0; objectIndex < run.objects.Size(); ++objectIndex) {
        const ObjectHandle object = run.objects[objectIndex];
        auto lease = run.registry.AcquireType(run.access, object);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const TypeLease& type = lease.Value();
        const auto collect = type.Ops().editHooks.collectEditCompanions;
        if (!collect) {
            continue;
        }

        auto borrowed = run.registry.Resolve<Object>(run.access, object);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto target = borrowed.Value().Get();
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        fields.Clear();
        for (uint32 item = 0; item < run.items.Size(); ++item) {
            const EditChange change = run.Change(objectIndex, item, kind);
            EditCompanions companions(change, fields);
            ObjectAccessScope scope(run.access);
            if (auto collected = collect(*target.Value(), companions); !collected) {
                Log::Error(LogObjectEdit,
                           "Edit companions of {Type} #{Slot} could not be collected: {Error}",
                           type.Name(), object.slot, StringView(ErrorCodeName(collected.Error())));
                return collected;
            }
        }

        const usize start = out.Size();
        for (const Guid& field : fields) {
            if (type.FieldIndex(field) == TypeLease::NoField) {
                Log::Error(LogObjectEdit,
                           "Edit companions of {Type} name field {Field}, which is not a "
                           "top-level field of the type",
                           type.Name(), field);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            bool listed = false;
            for (const EditItem& item : run.items) {
                listed = listed || item.path.steps[0].fieldId == field;
            }

            for (usize index = start; !listed && index < out.Size(); ++index) {
                listed = out[index].field == field;
            }

            if (listed) {
                continue;
            }

            if (auto pushed = out.TryPushBack(EditCompanion{objectIndex, field}); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// 쓰기 하나를 결과에 더한다.
void Tally(const EditWrite& write, EditOutcome& outcome) noexcept {
    switch (write.state) {
    case EditWriteState::Written:
        ++outcome.written;
        break;
    case EditWriteState::Partial:
        ++outcome.partial;
        break;
    case EditWriteState::NotWritten:
        break;
    }

    if (write.error != ErrorCode::None) {
        outcome.failed += write.state == EditWriteState::NotWritten ? 1 : 0;
        if (outcome.firstError == ErrorCode::None) {
            outcome.firstError = write.error;
        }
    }
}

// (3)·(4)다: succeeded가 항목 수보다 작은 객체(이번 갱신의 BeforeEdit 실패)는 쓰지 않고 그 객체의
// 성공한 항목에 AfterEdit(cancelled)를 보낸다. 쓰기·After·관찰자 After를 한 통지 묶음 안에서
// 한다(필드 통지는 관찰자 After 뒤에 나간다).
EditOutcome WriteAndAfter(const EditRun& run, EditChangeKind kind, EditWriteFunction write,
                          void* user, Span<const uint32> succeeded,
                          Span<EditObjectResult> results) noexcept {
    EditOutcome outcome;
    NotifyGroup group = OpenNotifyGroup(run.registry, run.access);
    for (uint32 index = 0; index < run.objects.Size(); ++index) {
        EditObjectResult& result = results[index];
        result = EditObjectResult{};
        result.object = run.objects[index];
        if (succeeded[index] != run.items.Size()) {
            result.cancelled = true;
            continue;
        }

        const EditWrite written = write(user, run.objects[index], run.requests[index]);
        result.write = written.state;
        result.changed = written.changed;
        result.result = written.error;
        Tally(written, outcome);
    }

    for (uint32 index = 0; index < run.objects.Size(); ++index) {
        run.AfterObject(index, succeeded[index], kind, results[index]);
    }

    const EditBatch batch = run.Batch(kind, Span<const EditObjectResult>(results));
    run.Dispatch([&batch](EditObserver& observer) noexcept { observer.OnAfterEdit(batch); });
    return outcome;
}

bool ValidRequest(const EditRequest& request) noexcept {
    if (request.objects.IsEmpty() || request.items.IsEmpty()) {
        return false;
    }

    for (const EditItem& item : request.items) {
        if (item.path.steps.IsEmpty()) {
            return false;
        }
    }

    return true;
}

// (0) differs가 거짓인 객체를 뺀다(남은 객체의 원래 요청 색인을 indices에 둔다).
Result<void> FilterObjects(const EditRequest& request, EditDiffersFunction differs, void* user,
                           Array<ObjectHandle>& out, Array<uint32>& indices,
                           uint32& unchanged) noexcept {
    unchanged = 0;
    for (uint32 index = 0; index < request.objects.Size(); ++index) {
        if (differs && !differs(user, request.objects[index], index)) {
            ++unchanged;
            continue;
        }

        if (auto pushed = out.TryPushBack(request.objects[index]); !pushed) {
            return pushed;
        }

        if (auto pushed = indices.TryPushBack(index); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// PreparedAttach 작업 배열이다(이동할 수 없는 형식이라 Array 대신 — 할당은 Reserve 한 번). Fresh가
// 앞 자리를 빈 준비로 되돌려 준다(대상마다 다시 쓴다).
class PreparedSlots {
public:
    explicit PreparedSlots(Allocator& allocator) noexcept : allocator_(&allocator) {
    }

    PreparedSlots(const PreparedSlots&) = delete;
    PreparedSlots& operator=(const PreparedSlots&) = delete;

    ~PreparedSlots() {
        for (usize index = count_; index > 0; --index) {
            slots_[index - 1].~PreparedAttach();
        }

        if (slots_) {
            (void)allocator_->Deallocate(slots_);
        }
    }

    // count 자리를 확보한다(한 번만 부른다 — 할당 실패 OutOfMemory).
    Result<void> Reserve(usize count) noexcept {
        if (count == 0) {
            return Result<void>::Success();
        }

        auto memory = allocator_->Allocate(sizeof(PreparedAttach) * count, alignof(PreparedAttach));
        if (!memory) {
            return Result<void>::Failure(memory.Error());
        }

        slots_ = static_cast<PreparedAttach*>(memory.Value());
        for (; count_ < count; ++count_) {
            ::new (slots_ + count_) PreparedAttach();
        }

        return Result<void>::Success();
    }

    // 처음 count 자리(확보한 수 이하)를 빈 준비로 되돌린 view다.
    Span<PreparedAttach> Fresh(usize count) noexcept {
        for (usize index = 0; index < count; ++index) {
            slots_[index].~PreparedAttach();
            ::new (slots_ + index) PreparedAttach();
        }

        return Span<PreparedAttach>(slots_, count);
    }

private:
    Allocator* allocator_;
    PreparedAttach* slots_ = nullptr;
    usize count_ = 0;
};

// 대상 하나를 원자 교환한다(CN-D19·CN-D28 — undo·Interactive 취소의 setter 없는 되쓰기): 모든
// 최상위 필드 자리를 준비(기록 상자 — CaptureUndoValue가 되쓰기 표시를 켰다: ReadOnly 허용, 검증
// hook 없이 — 기록 당시 유효했던 값)한 뒤 묶음 게시 하나에서 상자와 맞바꾼다. 참조 기록(plan이
// 있으면 — Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절)은 같은 묶음에 간선 변경과 새
// 대상 재확인을 선언하고 함께 바꾼다. 실패는 준비 단계와 구간 열기(새 대상이 죽었거나 기대 타입이
// 아님)에서만 나고 그때 아무것도 바꾸지 않는다(게시는 무할당 교환이고 서로 다른 최상위 필드의
// 자리는 겹치지 않는다 — 기록도 그대로다). 성공하면 상자·참조 기록에는 바꾸기 전 객체 값이
// 남는다. Apply·통지는 부르지 않는다(ApplyFields — 모든 교환 뒤).
Result<void> SwapTarget(ObjectRegistry& registry, const ObjectAccessContext& access,
                        ObjectHandle object, Span<const Guid> fields,
                        Span<DetachedValue* const> boxes, Span<PreparedAttach> prepared,
                        Span<const Guid> referenceFields = {},
                        Span<UndoReferenceValue* const> references = {},
                        detail::UndoReferencePlan* plan = nullptr) noexcept {
    auto stamp = registry.MutationStamp(access, object);
    if (!stamp) {
        return Result<void>::Failure(stamp.Error());
    }

    for (usize index = 0; index < fields.Size(); ++index) {
        const PathStep step{fields[index], 0, PathSelector::None};
        const PropertyPath unit{Span<const PathStep>(&step, 1), {}};
        if (auto located = PathPrepareAttach(registry, access, object, unit, *boxes[index],
                                             prepared[index], nullptr, false);
            !located) {
            return located;
        }
    }

    const bool referencing = !referenceFields.IsEmpty();
    if (referencing) {
        if (auto planned = plan->Prepare(registry, access, object, referenceFields, references);
            !planned) {
            plan->Abandon();
            return planned;
        }
    }

    // 게시 구간 동안 owner를 빌려 둔다(경로 쓰기의 게시와 같다 — PathRunner의 Attach).
    auto owner = registry.Resolve(access, object);
    if (!owner) {
        if (referencing) {
            plan->Abandon();
        }

        return Result<void>::Failure(owner.Error());
    }

    auto batch =
        registry.BeginBatchPublish(access, object, stamp.Value(),
                                   referencing ? plan->Targets() : Span<const BatchTargetCheck>(),
                                   referencing ? plan->Edges() : Span<const BatchEdgeChange>());
    if (!batch) {
        if (referencing) {
            plan->Abandon();
        }

        return Result<void>::Failure(batch.Error());
    }

    for (usize index = 0; index < fields.Size(); ++index) {
        prepared[index].Publish(batch.Value());
    }

    if (referencing) {
        plan->Publish(batch.Value());
    }

    batch.Value().End();
    if (referencing) {
        plan->Commit();
    }

    return Result<void>::Success();
}

// 교환된 대상의 필드마다 Apply(CN-D13)를 부르고 notify면 필드 통지를 예약한다(열린 통지 묶음이면
// 묶음이 닫힐 때 — 모든 교환 뒤에 부른다, CN-D28). 교환 뒤라 객체 조회 실패는 계약 밖이다 — 원인을
// 남긴다.
void ApplyFields(ObjectRegistry& registry, const ObjectAccessContext& access, ObjectHandle object,
                 Span<const Guid> fields, bool notify = true) noexcept {
    if (fields.IsEmpty()) {
        return;
    }

    auto lease = registry.AcquireType(access, object);
    auto borrowed = registry.Resolve<Object>(access, object);
    ErrorCode failed = !lease ? lease.Error() : (!borrowed ? borrowed.Error() : ErrorCode::None);
    for (usize index = 0; failed == ErrorCode::None && index < fields.Size(); ++index) {
        const usize position = lease.Value().FieldIndex(fields[index]);
        const RuntimeFieldOps* ops =
            position != TypeLease::NoField ? lease.Value().FieldOps(position) : nullptr;
        if (!ops || !ops->apply) {
            continue;
        }

        // Apply가 객체를 파괴 요청할 수 있으므로 필드마다 다시 꺼낸다(조회는 객체마다 한 번).
        auto target = borrowed.Value().Get();
        if (!target) {
            failed = target.Error();
            break;
        }

        ObjectAccessScope scope(access);
        ops->apply(*target.Value());
    }

    if (failed != ErrorCode::None) {
        Log::Error(LogObjectEdit, "Restored fields could not run Apply: {Error}",
                   StringView(ErrorCodeName(failed)));
    }

    for (const Guid& field : fields) {
        // 통지하지 않는 되쓰기도 값은 바뀌었으므로 복제 표시는 세운다.
        if (notify) {
            (void)registry.NotifyIfTarget(access, object, field);
        } else {
            (void)registry.MarkNetDirty(access, object, field);
        }
    }
}

// 되쓴 대상 하나의 AfterUndo다(UE PostEditUndo — hook이 없거나 객체가 죽었으면 부르지 않는다).
void AfterUndoObject(ObjectRegistry& registry, const ObjectAccessContext& access,
                     const UndoEvent& event) noexcept {
    auto lease = registry.AcquireType(access, event.object);
    if (!lease || !lease.Value().Ops().editHooks.afterUndo) {
        return;
    }

    auto borrowed = registry.Resolve<Object>(access, event.object);
    if (!borrowed) {
        return;
    }

    auto target = borrowed.Value().Get();
    if (!target) {
        return;
    }

    ObjectAccessScope scope(access);
    lease.Value().Ops().editHooks.afterUndo(*target.Value(), event);
}

// EditField의 쓰기·같은 값 판정 문맥이다.
struct FieldEdit {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    PropertyPath path;
    const FieldValue& value;
};

bool FieldDiffers(void* user, ObjectHandle object, uint32) noexcept {
    auto& edit = *static_cast<FieldEdit*>(user);
    return EditValueDiffers(edit.registry, edit.access, object, edit.path, edit.value);
}

EditWrite FieldWrite(void* user, ObjectHandle object, uint32) noexcept {
    auto& edit = *static_cast<FieldEdit*>(user);
    if (auto written = PathWrite(edit.registry, edit.access, object, edit.path, edit.value);
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

} // namespace

Result<EditOutcome> EditObjects(ObjectRegistry& registry, const ObjectAccessContext& access,
                                const EditRequest& request, EditWriteFunction write, void* user,
                                EditDiffersFunction differs) noexcept {
    if (!write || !ValidRequest(request)) {
        return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto entered = registry.CheckEditEntry(access); !entered) {
        return Result<EditOutcome>::Failure(entered.Error());
    }

    Array<ObjectHandle> objects(registry.ObjectAllocator());
    Array<uint32> requests(registry.ObjectAllocator());
    uint32 unchanged = 0;
    if (auto filtered = FilterObjects(request, differs, user, objects, requests, unchanged);
        !filtered) {
        return Result<EditOutcome>::Failure(filtered.Error());
    }

    EditOutcome outcome;
    outcome.unchanged = unchanged;
    if (objects.IsEmpty()) {
        return Result<EditOutcome>::Success(outcome);
    }

    EditObservers* observers = registry.GetEditObservers();
    EditRun run{registry,
                access,
                request.items,
                request.origin,
                objects.View(),
                requests.View(),
                observers,
                EditDispatch::Limit(observers),
                registry.NextEditSerial()};
    if (auto allowed = run.CheckCanEdit(); !allowed) {
        return Result<EditOutcome>::Failure(allowed.Error());
    }

    Array<EditCompanion> companions(registry.ObjectAllocator());
    if (auto collected = CollectCompanions(run, EditChangeKind::General, companions); !collected) {
        return Result<EditOutcome>::Failure(collected.Error());
    }

    run.companions = companions.View();
    Array<uint32> succeeded(registry.ObjectAllocator());
    Array<EditObjectResult> results(registry.ObjectAllocator());
    if (auto sized = succeeded.TryResize(objects.Size()); !sized) {
        return Result<EditOutcome>::Failure(sized.Error());
    }

    if (auto sized = results.TryResize(objects.Size()); !sized) {
        return Result<EditOutcome>::Failure(sized.Error());
    }

    if (auto before = run.RunBefore(EditChangeKind::General); !before) {
        return Result<EditOutcome>::Failure(before.Error());
    }

    for (uint32& count : succeeded) {
        count = static_cast<uint32>(request.items.Size());
    }

    EditOutcome written =
        WriteAndAfter(run, EditChangeKind::General, write, user, succeeded.View(), results.View());
    written.unchanged = unchanged;
    return Result<EditOutcome>::Success(written);
}

Result<uint32> CanEditTargets(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const ObjectHandle> objects, PropertyPath path,
                              EditOrigin origin) noexcept {
    if (objects.IsEmpty() || path.steps.IsEmpty()) {
        return Result<uint32>::Failure(ErrorCode::InvalidArgument);
    }

    const EditItem items[] = {{path, EditChangeKind::Committed}};
    return FindRefusedTarget(registry, access, objects, Span<const EditItem>(items), origin);
}

Result<EditOutcome> EditField(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const ObjectHandle> objects, PropertyPath path,
                              const FieldValue& value, EditChangeKind kind,
                              EditOrigin origin) noexcept {
    const EditItem items[] = {{path, kind}};
    FieldEdit edit{registry, access, path, value};
    return EditObjects(registry, access, EditRequest{objects, Span<const EditItem>(items), origin},
                       &FieldWrite, &edit, &FieldDiffers);
}

// 진행 중인 Interactive 편집이다. 접근 문맥은 복사해 둔다. 시작 값 상자는 객체마다 항목의 고유
// 최상위 필드 다음에 그 객체의 동반 필드(CN-D31) 순서다(boxFields — 객체 i는 boxStarts[i]부터
// boxStarts[i + 1] 전, undo 기록과 같은 상자 — CN-D28). 값 상자에 담을 수 없는 강한 참조 필드는
// 같은 순서로 참조 기록에 따로 둔다(referenceFields — 객체 i는 referenceStarts[i]부터). open은
// 객체마다 열린 짝의 항목 수(Begin의 BeforeEdit — 다음 갱신이 생략하고 그 갱신의 AfterEdit가
// 닫는다), succeeded·results·prepared는 Begin에서 확보한 갱신·취소용 배열이다(Cancel — 소멸자 포함
// — 은 할당하지 않는다).
struct InteractiveEdit::State {
    State(ObjectRegistry& registry_, const ObjectAccessContext& access_,
          const EditRequest& request) noexcept
        : registry(registry_), access(access_), items(request.items), origin(request.origin),
          objects(registry_.ObjectAllocator()), requests(registry_.ObjectAllocator()),
          companions(registry_.ObjectAllocator()), boxFields(registry_.ObjectAllocator()),
          boxStarts(registry_.ObjectAllocator()), open(registry_.ObjectAllocator()),
          succeeded(registry_.ObjectAllocator()), results(registry_.ObjectAllocator()),
          prepared(registry_.ObjectAllocator()), boxes(registry_.ObjectAllocator()),
          boxPointers(registry_.ObjectAllocator()), referenceFields(registry_.ObjectAllocator()),
          referenceStarts(registry_.ObjectAllocator()), records(registry_.ObjectAllocator()),
          recordPointers(registry_.ObjectAllocator()), plan(registry_.ObjectAllocator()) {
    }

    ~State() {
        if (counted) {
            registry.AdjustInteractiveEdits(-1);
        }
    }

    EditRun Run() const noexcept {
        return EditRun{registry,        access,    items, origin, objects.View(),
                       requests.View(), observers, limit, serial, companions.View()};
    }

    // 객체 하나의 시작 값 상자 자리 수와 필드다.
    usize BoxCount(uint32 object) const noexcept {
        return boxStarts[object + 1] - boxStarts[object];
    }

    Span<const Guid> BoxFields(uint32 object) const noexcept {
        return Span<const Guid>(boxFields.Data() + boxStarts[object], BoxCount(object));
    }

    // 객체 하나의 참조 기록 필드와 기록이다(BoxFields와 같은 규칙).
    Span<const Guid> ReferenceFields(uint32 object) const noexcept {
        return Span<const Guid>(referenceFields.Data() + referenceStarts[object],
                                referenceStarts[object + 1] - referenceStarts[object]);
    }

    Span<UndoReferenceValue* const> References(uint32 object) const noexcept {
        return Span<UndoReferenceValue* const>(recordPointers.Data() + referenceStarts[object],
                                               referenceStarts[object + 1] -
                                                   referenceStarts[object]);
    }

    // 갱신·취소가 hook·관찰자를 부르는 동안 켜 둔다(같은 편집의 재진입 Busy).
    struct Stepping {
        explicit Stepping(State& owner) noexcept : state(owner) {
            state.stepping = true;
        }

        ~Stepping() {
            state.stepping = false;
        }

        Stepping(const Stepping&) = delete;
        Stepping& operator=(const Stepping&) = delete;

        State& state;
    };

    // 진행 중 표시를 내린다(한 번만).
    void Uncount() noexcept {
        if (counted) {
            counted = false;
            registry.AdjustInteractiveEdits(-1);
        }
    }

    ObjectRegistry& registry;
    ObjectAccessContext access;
    Span<const EditItem> items;
    EditOrigin origin;
    Array<ObjectHandle> objects;
    // objects[i]의 Begin 요청 색인이다(갱신·Commit 쓰기 콜백의 objectIndex).
    Array<uint32> requests;
    // Begin에서 모은 동반 필드다(Commit·Cancel까지 같은 목록 — EditBatch::companions).
    Array<EditCompanion> companions;
    Array<Guid> boxFields;
    // 객체마다 boxFields 시작 자리다(객체 수 + 1 — 끝은 boxFields 크기).
    Array<usize> boxStarts;
    Array<uint32> open;
    Array<uint32> succeeded;
    Array<EditObjectResult> results;
    // Cancel의 원자 교환 준비 자리다(객체 하나의 상자 수 중 가장 큰 수 — Begin에서 확보).
    PreparedSlots prepared;
    Array<UniquePtr<DetachedValue>> boxes;
    // boxes 원소의 주소 목록이다(Cancel이 객체마다 UndoTarget과 같은 포인터 view로 넘긴다).
    Array<DetachedValue*> boxPointers;
    // 값 상자에 담을 수 없는 필드의 시작 내용이다(강한 참조 — undo와 같은 참조 기록).
    Array<Guid> referenceFields;
    // 객체마다 referenceFields 시작 자리다(객체 수 + 1).
    Array<usize> referenceStarts;
    Array<UniquePtr<UndoReferenceValue>> records;
    // records 원소의 주소 목록이다(UndoTarget::references와 같은 포인터 view).
    Array<UndoReferenceValue*> recordPointers;
    // Cancel의 참조 되쓰기 준비다(자리는 객체 하나의 기록 수 중 가장 큰 수 — Begin에서 확보).
    detail::UndoReferencePlan plan;
    // Begin의 관찰자 목록과 발행 한도다(After·Cancelled는 Begin의 Before를 받은 관찰자에게만).
    EditObservers* observers = nullptr;
    uint64 limit = 0;
    // Begin에서 받은 편집 일련번호다(Commit·Cancel까지 같은 번호 — EditBatch::serial).
    uint64 serial = 0;
    // Registry의 진행 중 Interactive 수에 들어가 있는지다(Begin 시작부터 Commit·Cancel 끝까지).
    bool counted = false;
    // 갱신·취소 중이다(Stepping).
    bool stepping = false;
    bool active = false;
};

namespace {

// 동반 필드(형이 고른 필드 — 호출자는 원인을 모른다)의 시작 값을 둘 수 없으면 원인을 남긴다
// (Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.9절 4). 항목 필드는 호출자가 고른 것이라
// 남기지 않는다.
void LogCompanionCaptureFailure(const InteractiveEdit::State& state, uint32 object, Guid field,
                                ErrorCode error) noexcept {
    for (const EditItem& item : state.items) {
        if (item.path.steps[0].fieldId == field) {
            return;
        }
    }

    auto lease = state.registry.AcquireType(state.access, state.objects[object]);
    const StringView type = lease ? lease.Value().Name() : StringView("(unknown type)");
    Log::Error(LogObjectEdit,
               "Edit companion {Field} of {Type} #{Slot} cannot keep a start value for an "
               "interactive edit: {Error}",
               field, type, state.objects[object].slot, StringView(ErrorCodeName(error)));
}

// object의 field의 지금 값을 시작 값 목록에 넣는다: 값 상자에, 강한 참조를 담아 상자가 거절하면
// 참조 기록에 둔다(기록부 RecordBefore와 같은 순서). 어느 쪽도 담지 못하는 모양은 Unsupported다.
Result<void> AddStartField(InteractiveEdit::State& state, uint32 object, Guid field) noexcept {
    Allocator& allocator = state.registry.ObjectAllocator();
    auto box = UniquePtr<DetachedValue>::TryMake(allocator, allocator);
    if (!box) {
        return Result<void>::Failure(box.Error());
    }

    auto captured =
        CaptureUndoValue(state.registry, state.access, state.objects[object], field, *box.Value());
    if (captured) {
        if (auto pushed = state.boxFields.TryPushBack(field); !pushed) {
            return pushed;
        }

        if (auto pushed = state.boxPointers.TryPushBack(box.Value().Get()); !pushed) {
            return pushed;
        }

        return state.boxes.TryPushBack(Move(box.Value()));
    }

    if (captured.Error() != ErrorCode::Unsupported) {
        LogCompanionCaptureFailure(state, object, field, captured.Error());
        return captured;
    }

    auto record = UniquePtr<UndoReferenceValue>::TryMake(allocator, allocator);
    if (!record) {
        return Result<void>::Failure(record.Error());
    }

    if (auto recorded = CaptureUndoReferences(state.registry, state.access, state.objects[object],
                                              field, *record.Value());
        !recorded) {
        LogCompanionCaptureFailure(state, object, field, recorded.Error());
        return recorded;
    }

    if (auto pushed = state.referenceFields.TryPushBack(field); !pushed) {
        return pushed;
    }

    if (auto pushed = state.recordPointers.TryPushBack(record.Value().Get()); !pushed) {
        return pushed;
    }

    return state.records.TryPushBack(Move(record.Value()));
}

// 객체마다 항목 최상위 필드와 그 객체의 동반 필드(CN-D31)의 시작 값(메모리 — getter를 거치지
// 않는다)을 상자나 참조 기록으로 두고 Cancel의 준비 자리를 확보한다.
Result<void> DetachStartValues(InteractiveEdit::State& state) noexcept {
    usize widest = 0;
    usize widestReferences = 0;
    usize companion = 0;
    for (uint32 object = 0; object < state.objects.Size(); ++object) {
        if (auto pushed = state.boxStarts.TryPushBack(state.boxFields.Size()); !pushed) {
            return pushed;
        }

        if (auto pushed = state.referenceStarts.TryPushBack(state.referenceFields.Size());
            !pushed) {
            return pushed;
        }

        for (usize item = 0; item < state.items.Size(); ++item) {
            const Guid field = state.items[item].path.steps[0].fieldId;
            bool seen = false;
            for (usize earlier = 0; earlier < item; ++earlier) {
                seen = seen || state.items[earlier].path.steps[0].fieldId == field;
            }

            if (!seen) {
                if (auto added = AddStartField(state, object, field); !added) {
                    return added;
                }
            }
        }

        // 동반 필드는 이미 중복·항목 필드를 뺐다(CollectCompanions).
        for (; companion < state.companions.Size() &&
               state.companions[companion].objectIndex == object;
             ++companion) {
            if (auto added = AddStartField(state, object, state.companions[companion].field);
                !added) {
                return added;
            }
        }

        const usize width = state.boxFields.Size() - state.boxStarts[object];
        widest = width > widest ? width : widest;
        const usize references = state.referenceFields.Size() - state.referenceStarts[object];
        widestReferences = references > widestReferences ? references : widestReferences;
    }

    if (auto pushed = state.boxStarts.TryPushBack(state.boxFields.Size()); !pushed) {
        return pushed;
    }

    if (auto pushed = state.referenceStarts.TryPushBack(state.referenceFields.Size()); !pushed) {
        return pushed;
    }

    if (widestReferences != 0) {
        if (auto reserved = state.plan.Reserve(widestReferences); !reserved) {
            return reserved;
        }
    }

    return state.prepared.Reserve(widest);
}

// 이번 갱신의 객체마다 BeforeEdit다: 짝이 열린 객체는 생략하고(Begin의 BeforeEdit가 이 갱신의
// 짝이다), 나머지는 부른다(실패한 객체는 이번 갱신에서 쓰지 않는다 — 성공한 항목 수를 succeeded에
// 둔다).
void BeforeEach(const InteractiveEdit::State& state, const EditRun& run, EditChangeKind kind,
                Span<uint32> succeeded) noexcept {
    for (uint32 index = 0; index < run.objects.Size(); ++index) {
        if (state.open[index] != 0) {
            succeeded[index] = state.open[index];
            continue;
        }

        (void)run.BeforeObject(index, kind, succeeded[index]);
    }
}

} // namespace

InteractiveEdit::InteractiveEdit(State* state) noexcept : state_(state) {
}

InteractiveEdit::InteractiveEdit(InteractiveEdit&& other) noexcept : state_(other.state_) {
    other.state_ = nullptr;
}

InteractiveEdit& InteractiveEdit::operator=(InteractiveEdit&& other) noexcept {
    if (this != &other) {
        Reset();
        state_ = other.state_;
        other.state_ = nullptr;
    }

    return *this;
}

InteractiveEdit::~InteractiveEdit() {
    Reset();
}

void InteractiveEdit::Reset() noexcept {
    if (!state_) {
        return;
    }

    if (state_->active) {
        if (auto cancelled = Cancel(); !cancelled) {
            Log::Error(LogObjectEdit,
                       "Interactive edit was destroyed and its cancel failed: {Error}",
                       StringView(ErrorCodeName(cancelled.Error())));
        }
    }

    ObjectRegistry& registry = state_->registry;
    state_->~State();
    (void)registry.ObjectAllocator().Deallocate(state_);
    state_ = nullptr;
}

bool InteractiveEdit::IsActive() const noexcept {
    return state_ && state_->active;
}

Result<InteractiveEdit> InteractiveEdit::Begin(ObjectRegistry& registry,
                                               const ObjectAccessContext& access,
                                               const EditRequest& request,
                                               EditDiffersFunction differs, void* user) noexcept {
    if (!ValidRequest(request)) {
        return Result<InteractiveEdit>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto entered = registry.CheckEditEntry(access); !entered) {
        return Result<InteractiveEdit>::Failure(entered.Error());
    }

    auto memory = registry.ObjectAllocator().Allocate(sizeof(State), alignof(State));
    if (!memory) {
        return Result<InteractiveEdit>::Failure(memory.Error());
    }

    InteractiveEdit edit(::new (memory.Value()) State(registry, access, request));
    State& state = *edit.state_;
    uint32 unchanged = 0;
    if (auto filtered =
            FilterObjects(request, differs, user, state.objects, state.requests, unchanged);
        !filtered) {
        return Result<InteractiveEdit>::Failure(filtered.Error());
    }

    if (state.objects.IsEmpty()) {
        return Result<InteractiveEdit>::Failure(ErrorCode::InvalidArgument);
    }

    const usize count = state.objects.Size();
    if (auto sized = state.open.TryResize(count); !sized) {
        return Result<InteractiveEdit>::Failure(sized.Error());
    }

    if (auto sized = state.succeeded.TryResize(count); !sized) {
        return Result<InteractiveEdit>::Failure(sized.Error());
    }

    if (auto sized = state.results.TryResize(count); !sized) {
        return Result<InteractiveEdit>::Failure(sized.Error());
    }

    state.observers = registry.GetEditObservers();
    state.limit = EditDispatch::Limit(state.observers);
    state.serial = registry.NextEditSerial();
    // hook(CanEdit·동반 필드·BeforeEdit)·관찰자 안의 다른 편집도 Busy다(개정 12 — 진행 중 표시는
    // Begin의 첫 hook보다 먼저 올린다, Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.9절 4 개정
    // 11. 실패하면 State 소멸이 내린다).
    state.counted = true;
    registry.AdjustInteractiveEdits(1);
    if (auto allowed = state.Run().CheckCanEdit(); !allowed) {
        return Result<InteractiveEdit>::Failure(allowed.Error());
    }

    // 동반 필드는 Begin에서 한 번 모은다(갱신·Commit은 다시 모으지 않는다 — UE도 drag 시작의
    // Modify 한 번이 기록이다).
    if (auto collected =
            CollectCompanions(state.Run(), EditChangeKind::Interactive, state.companions);
        !collected) {
        return Result<InteractiveEdit>::Failure(collected.Error());
    }

    if (auto detached = DetachStartValues(state); !detached) {
        return Result<InteractiveEdit>::Failure(detached.Error());
    }

    const EditRun run = state.Run();
    if (auto before = run.RunBefore(EditChangeKind::Interactive); !before) {
        return Result<InteractiveEdit>::Failure(before.Error());
    }

    for (uint32& items : state.open) {
        items = static_cast<uint32>(request.items.Size());
    }

    state.active = true;
    return Result<InteractiveEdit>::Success(Move(edit));
}

Result<EditOutcome> InteractiveEdit::Step(EditChangeKind kind, EditWriteFunction write,
                                          void* user) noexcept {
    if (!IsActive() || !write) {
        return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    State& state = *state_;
    if (state.stepping) {
        return Result<EditOutcome>::Failure(ErrorCode::Busy);
    }

    if (auto entered = state.registry.CheckEditEntry(state.access, true); !entered) {
        return Result<EditOutcome>::Failure(entered.Error());
    }

    const State::Stepping stepping(state);
    const bool commit = kind == EditChangeKind::Committed;
    if (commit) {
        state.active = false;
    }

    const EditRun run = state.Run();
    BeforeEach(state, run, kind, state.succeeded.View());
    for (uint32& items : state.open) {
        items = 0;
    }

    const EditOutcome outcome =
        WriteAndAfter(run, kind, write, user, state.succeeded.View(), state.results.View());
    if (commit) {
        state.Uncount();
    }

    return Result<EditOutcome>::Success(outcome);
}

Result<EditOutcome> InteractiveEdit::Update(EditWriteFunction write, void* user) noexcept {
    return Step(EditChangeKind::Interactive, write, user);
}

Result<EditOutcome> InteractiveEdit::Commit(EditWriteFunction write, void* user) noexcept {
    return Step(EditChangeKind::Committed, write, user);
}

Result<void> InteractiveEdit::Cancel() noexcept {
    if (!IsActive()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    State& state = *state_;
    if (state.stepping) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    const State::Stepping stepping(state);
    state.active = false;
    const EditRun run = state.Run();
    // 닫힌 짝은 다시 연다(되쓰기는 그 결과와 무관하다 — undo처럼 기록 값을 복원한다).
    BeforeEach(state, run, EditChangeKind::Interactive, state.succeeded.View());
    for (uint32& items : state.open) {
        items = 0;
    }

    ErrorCode firstError = ErrorCode::None;
    uint32 failed = 0;
    {
        // 되쓰기·Apply·After·관찰자 발행을 한 통지 묶음 안에서 한다(필드 통지는 관찰자 뒤에
        // 나간다).
        NotifyGroup group = OpenNotifyGroup(state.registry, state.access);
        for (uint32 object = 0; object < state.objects.Size(); ++object) {
            const usize boxes = state.BoxCount(object);
            EditObjectResult& result = state.results[object];
            result = EditObjectResult{};
            result.object = state.objects[object];
            result.cancelled = true;
            auto swapped = SwapTarget(
                state.registry, state.access, state.objects[object], state.BoxFields(object),
                Span<DetachedValue* const>(state.boxPointers.Data() + state.boxStarts[object],
                                           boxes),
                state.prepared.Fresh(boxes), state.ReferenceFields(object),
                state.References(object), &state.plan);
            if (swapped) {
                continue;
            }

            result.result = swapped.Error();
            const bool isGone = swapped.Error() == ErrorCode::StaleHandle ||
                                swapped.Error() == ErrorCode::Destroyed;
            if (isGone && !state.registry.Resolve(state.access, state.objects[object])) {
                // Discard된 객체는 건너뛴다(되돌릴 객체가 없다 — 취소로 둔다). 객체는 살아 있고
                // 참조의 시작 대상이 사라진 것은 되쓰기 실패다.
                continue;
            }

            // 되쓰기에 실패한 객체는 쓰인 채다(객체 하나의 되쓰기는 원자다 — 하나도 바꾸지 않았다).
            result.cancelled = false;
            result.write = EditWriteState::Written;
            result.changed = true;
            ++failed;
            firstError = firstError == ErrorCode::None ? swapped.Error() : firstError;
        }

        // Apply는 모든 교환 뒤다(한 필드의 Apply가 아직 되돌리지 않은 값을 보지 않게 — CN-D28).
        for (uint32 object = 0; object < state.objects.Size(); ++object) {
            const EditObjectResult& result = state.results[object];
            if (result.cancelled && result.result == ErrorCode::None) {
                ApplyFields(state.registry, state.access, state.objects[object],
                            state.BoxFields(object));
                ApplyFields(state.registry, state.access, state.objects[object],
                            state.ReferenceFields(object));
            }
        }

        for (uint32 object = 0; object < state.objects.Size(); ++object) {
            const EditObjectResult& result = state.results[object];
            const EditChangeKind kind =
                result.cancelled ? EditChangeKind::Interactive : EditChangeKind::Committed;
            run.AfterObject(object, state.succeeded[object], kind, result);
        }

        const Span<const EditObjectResult> results = state.results.View();
        const EditBatch cancelled = run.Batch(EditChangeKind::Interactive, results);
        run.Dispatch(
            [&cancelled](EditObserver& observer) noexcept { observer.OnEditCancelled(cancelled); });
        if (failed != 0) {
            const EditBatch committed = run.Batch(EditChangeKind::Committed, results);
            run.Dispatch(
                [&committed](EditObserver& observer) noexcept { observer.OnAfterEdit(committed); });
        }
    }

    state.Uncount();
    if (failed != 0) {
        return Result<void>::Failure(firstError);
    }

    return Result<void>::Success();
}

Result<void> CaptureUndoValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ObjectHandle object, Guid field, DetachedValue& out) noexcept {
    // 비어 있지 않은 상자는 앞 기록이다(덮어쓰면 옛 값을 조용히 잃는다). 적용의 교환이 값을 상자
    // allocator째 객체로 옮긴다(CN-D28).
    if (!out.IsEmpty() || &out.GetAllocator() != &registry.ObjectAllocator()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PathStep step{field, 0, PathSelector::None};
    const PropertyPath unit{Span<const PathStep>(&step, 1), {}};
    detail::PathCursor cursor = detail::PathRunner::Make(
        registry, access, object, detail::PathOperation::Detach, nullptr, nullptr, nullptr);
    detail::PathRunner::BindBox(cursor, out, nullptr);
    detail::PathRunner::SkipGetter(cursor);
    if (auto detached = detail::PathRunner::Run(cursor, unit); !detached) {
        out.Reset();
        return detached;
    }

    // 기록 상자는 처음부터 되쓰기 상자다(ApplyUndo·Interactive 취소의 붙이기 — ReadOnly 허용·검증
    // hook 없음). 대입 묶음 같은 다른 붙이기에 넘기지 않는다.
    detail::PathRunner::MarkRestore(out);
    return Result<void>::Success();
}

bool EditValueDiffers(ObjectRegistry& registry, const ObjectAccessContext& access,
                      ObjectHandle object, PropertyPath path, const FieldValue& value) noexcept {
    FieldValue current(registry.ObjectAllocator());
    if (!PathRead(registry, access, object, path, current) || !SameFieldValue(current, value)) {
        return true;
    }

    // getter 필드면 메모리 값도 같아야 같다(CN-D25 — setter의 같은 값은 메모리·getter 둘 다).
    auto lease = registry.AcquireType(access, object);
    if (!lease || path.steps.IsEmpty()) {
        return true;
    }

    const usize position = lease.Value().FieldIndex(path.steps[0].fieldId);
    const RuntimeFieldOps* ops =
        position != TypeLease::NoField ? lease.Value().FieldOps(position) : nullptr;
    if (!ops || !ops->getter) {
        return false;
    }

    DetachedValue box(registry.ObjectAllocator());
    if (!CaptureUndoValue(registry, access, object, path.steps[0].fieldId, box)) {
        return true;
    }

    FieldValue memory(registry.ObjectAllocator());
    return !PathRead(registry, access, PathTarget::Value(box), path, memory) ||
           !SameFieldValue(memory, value);
}

namespace {

// undo 적용 중 표시다(중첩 적용 Busy·IsApplyingUndo — 필드 통지까지 덮는다).
class ApplyingUndoScope {
public:
    explicit ApplyingUndoScope(ObjectRegistry& registry) noexcept : registry_(registry) {
        registry_.SetApplyingUndo(true);
    }

    ApplyingUndoScope(const ApplyingUndoScope&) = delete;
    ApplyingUndoScope& operator=(const ApplyingUndoScope&) = delete;

    ~ApplyingUndoScope() {
        registry_.SetApplyingUndo(false);
    }

private:
    ObjectRegistry& registry_;
};

// 대상 모양 검사의 결과다(가장 많은 값 필드 수·참조 필드 수).
struct UndoTargetWidth {
    bool valid = false;
    usize values = 0;
    usize references = 0;
};

// 대상 모양을 검사한다(유효하지 않음 — 필드가 없는 대상·길이 다름·한 대상 안의 같은 필드(값·참조
// 목록을 합쳐)).
UndoTargetWidth CheckUndoTargets(Span<const UndoTarget> targets) noexcept {
    UndoTargetWidth width;
    for (const UndoTarget& target : targets) {
        const usize valueCount = target.fields.Size();
        const usize referenceCount = target.referenceFields.Size();
        if (valueCount + referenceCount == 0 || valueCount != target.values.Size() ||
            referenceCount != target.references.Size()) {
            return {};
        }

        auto fieldAt = [&target, valueCount](usize index) noexcept {
            return index < valueCount ? target.fields[index]
                                      : target.referenceFields[index - valueCount];
        };
        for (usize index = 1; index < valueCount + referenceCount; ++index) {
            for (usize earlier = 0; earlier < index; ++earlier) {
                if (fieldAt(earlier) == fieldAt(index)) {
                    return {};
                }
            }
        }

        width.values = valueCount > width.values ? valueCount : width.values;
        width.references = referenceCount > width.references ? referenceCount : width.references;
    }

    width.valid = true;
    return width;
}

// 같은 객체가 두 대상이면 참이다(objects를 제자리 정렬 — O(n log n), 호출자가 대상 순서로 다시
// 채운다).
bool HasDuplicateObjects(Span<ObjectHandle> objects) noexcept {
    algo::Sort(objects, &ObjectHandleLess);
    for (usize index = 1; index < objects.Size(); ++index) {
        if (objects[index - 1] == objects[index]) {
            return true;
        }
    }

    return false;
}

} // namespace

Result<void> RebindUndoValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ObjectHandle object, DetachedValue& box) noexcept {
    if (box.IsEmpty() || box.Field() == nullptr || !detail::PathRunner::IsTopLevelRestoreBox(box)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const usize position = lease.Value().FieldIndex(box.FieldId());
    if (position == TypeLease::NoField) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    const FieldSchema& field = lease.Value().Schema().fields[position];
    if (box.Field() == &field) {
        return Result<void>::Success();
    }

    if (!detail::SameFieldShape(*box.Field(), field)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 지금 필드로 한 번 분리해 그 값 형 레코드를 상자의 것과 맞댄다(배치가 같다는 근거).
    DetachedValue probe(registry.ObjectAllocator());
    if (auto captured = CaptureUndoValue(registry, access, object, field.id, probe); !captured) {
        return captured;
    }

    if (probe.Field() != &field || !detail::PathRunner::SameValueBinding(box, probe)) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    detail::PathRunner::AdoptBinding(box, probe, Move(lease.Value()));
    return Result<void>::Success();
}

Result<EditOutcome> ApplyUndo(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const UndoTarget> targets, Span<ErrorCode> perTarget) noexcept {
    if (targets.IsEmpty() || (!perTarget.IsEmpty() && perTarget.Size() != targets.Size())) {
        return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    const UndoTargetWidth width = CheckUndoTargets(targets);
    if (!width.valid) {
        return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto entered = registry.CheckEditEntry(access); !entered) {
        return Result<EditOutcome>::Failure(entered.Error());
    }

    // 안쪽 적용이 같은 상자를 다시 교환하면 기록이 깨진다.
    if (registry.IsApplyingUndo()) {
        return Result<EditOutcome>::Failure(ErrorCode::Busy);
    }

    // 적용 호출 하나의 편집 일련번호다(OnUndoApplied의 EditBatch::serial).
    const uint64 serial = registry.NextEditSerial();
    // 작업 배열은 쓰기 전에 모두 확보한다(할당 실패는 아무것도 쓰지 않는다).
    Allocator& allocator = registry.ObjectAllocator();
    const usize count = targets.Size();
    Array<ObjectHandle> objects(allocator);
    Array<EditObjectResult> results(allocator);
    Array<UndoEvent> events(allocator);
    PreparedSlots prepared(allocator);
    detail::UndoReferencePlan plan(allocator);
    if (auto sized = objects.TryResize(count); !sized) {
        return Result<EditOutcome>::Failure(sized.Error());
    }

    for (usize index = 0; index < count; ++index) {
        objects[index] = targets[index].object;
    }

    if (HasDuplicateObjects(objects.View())) {
        return Result<EditOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    // 관찰자 묶음은 대상 순서다.
    for (usize index = 0; index < count; ++index) {
        objects[index] = targets[index].object;
    }

    if (auto sized = results.TryResize(count); !sized) {
        return Result<EditOutcome>::Failure(sized.Error());
    }

    if (auto sized = events.TryResize(count); !sized) {
        return Result<EditOutcome>::Failure(sized.Error());
    }

    if (auto reserved = prepared.Reserve(width.values); !reserved) {
        return Result<EditOutcome>::Failure(reserved.Error());
    }

    if (auto reserved = plan.Reserve(width.references); !reserved) {
        return Result<EditOutcome>::Failure(reserved.Error());
    }

    EditOutcome outcome;
    ApplyingUndoScope applying(registry);
    {
        // 교환·Apply·AfterUndo·관찰자 발행을 한 통지 묶음 안에서 한다(필드 통지는 관찰자 뒤).
        NotifyGroup group = OpenNotifyGroup(registry, access);
        for (usize index = 0; index < count; ++index) {
            const UndoTarget& target = targets[index];
            EditObjectResult& result = results[index];
            result = EditObjectResult{};
            result.object = target.object;
            events[index] = UndoEvent{target.object, {}, {}, {}};
            auto swapped = SwapTarget(registry, access, target.object, target.fields, target.values,
                                      prepared.Fresh(target.fields.Size()), target.referenceFields,
                                      target.references, &plan);
            if (!swapped) {
                result.result = swapped.Error();
                ++outcome.failed;
                outcome.firstError =
                    outcome.firstError == ErrorCode::None ? swapped.Error() : outcome.firstError;
                continue;
            }

            result.write = EditWriteState::Written;
            result.changed = true;
            ++outcome.written;
            events[index].fields = target.fields;
            events[index].previous = Span<const DetachedValue* const>(target.values);
            events[index].referenceFields = target.referenceFields;
        }

        // Apply는 모든 교환 뒤, AfterUndo는 모든 Apply 뒤다(UE도 모든 Load 뒤 PostEditUndo).
        for (usize index = 0; index < count; ++index) {
            if (results[index].write == EditWriteState::Written) {
                ApplyFields(registry, access, targets[index].object, targets[index].fields);
                ApplyFields(registry, access, targets[index].object,
                            targets[index].referenceFields);
            }
        }

        for (usize index = 0; index < count; ++index) {
            if (results[index].write == EditWriteState::Written) {
                AfterUndoObject(registry, access, events[index]);
            }
        }

        for (usize index = 0; index < perTarget.Size(); ++index) {
            perTarget[index] = results[index].result;
        }

        // undo에는 Before가 없다 — 지금 걸린 목록에 보낸다(발행 중 추가는 빠진다).
        EditObservers* observers = registry.GetEditObservers();
        const EditBatch batch{
            objects.View(), {},    EditOrigin::Undo, EditChangeKind::General, results.View(),
            events.View(),  serial};
        EditDispatch::Each(
            observers, EditDispatch::Limit(observers),
            [&batch](EditObserver& observer) noexcept { observer.OnUndoApplied(batch); });
    }

    return Result<EditOutcome>::Success(outcome);
}

Result<void> AssignDetachedValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  const UndoTarget& target) noexcept {
    const UndoTargetWidth width = CheckUndoTargets(Span<const UndoTarget>(&target, 1));
    if (!width.valid) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const DetachedValue* box : target.values) {
        if (box == nullptr || box->IsEmpty()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (auto entered = registry.CheckEditEntry(access); !entered) {
        return entered;
    }

    // 적용 중인 undo가 같은 객체를 교환하는 중일 수 있다(상자 교환이 섞인다).
    if (registry.IsApplyingUndo()) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    Allocator& allocator = registry.ObjectAllocator();
    PreparedSlots prepared(allocator);
    detail::UndoReferencePlan plan(allocator);
    if (auto reserved = prepared.Reserve(width.values); !reserved) {
        return reserved;
    }

    if (auto reserved = plan.Reserve(width.references); !reserved) {
        return reserved;
    }

    // 다른 타입에서 잡은 상자는 대상 타입의 같은 모양 필드에 다시 묶는다(lease는 교환까지 산다).
    // 먼저 모두 검사하고 묶는다. 교환이 실패하면 처음 필드로 되돌린다(호출자의 상자는 그대로다).
    auto lease = registry.AcquireType(access, target.object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    Array<const FieldSchema*> original(allocator);
    Array<const FieldSchema*> bound(allocator);
    if (!original.TryReserve(target.fields.Size()) || !bound.TryReserve(target.fields.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < target.fields.Size(); ++index) {
        const DetachedValue& box = *target.values[index];
        const usize position = lease.Value().FieldIndex(target.fields[index]);
        if (position == TypeLease::NoField) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        const FieldSchema& field = lease.Value().Schema().fields[position];
        if (box.Field() != &field && !detail::SameFieldShape(*box.Field(), field)) {
            return Result<void>::Failure(ErrorCode::TypeMismatch);
        }

        static_cast<void>(original.TryPushBack(box.Field())); // 예약했다
        static_cast<void>(bound.TryPushBack(&field));
    }

    for (usize index = 0; index < target.fields.Size(); ++index) {
        if (original[index] != bound[index]) {
            detail::PathRunner::RebindBox(*target.values[index], *bound[index]);
        }
    }

    if (auto swapped = SwapTarget(registry, access, target.object, target.fields, target.values,
                                  prepared.Fresh(target.fields.Size()), target.referenceFields,
                                  target.references, &plan);
        !swapped) {
        for (usize index = 0; index < target.fields.Size(); ++index) {
            if (original[index] != bound[index]) {
                detail::PathRunner::RebindBox(*target.values[index], *original[index]);
            }
        }

        return swapped;
    }

    ApplyFields(registry, access, target.object, target.fields, false);
    ApplyFields(registry, access, target.object, target.referenceFields, false);
    return Result<void>::Success();
}

} // namespace rocks

#endif
