#include <Object/EditObjects.h>
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PropertyPathInternal.h"

#include <Base/PlacementNew.h>
#include <Core/Diagnostics/Log.h>
#include <Object/FieldValueSame.h>
#include <Object/ObjectBatchPublish.h>
#include <Object/ObjectRegistry.h>

// 편집 진입점(Object/EditObjects.h — Docs/Design/ChangeNotification.ko.md CN-D17–CN-D19·CN-D27)의
// 구현이다: 관찰자 발행, 다중 선택 순서(같은 값 제외 → CanEdit → Before → 쓰기 → After), 짝
// 불변식, Interactive 편집과 시작 값의 setter 없는 되쓰기.
namespace rocks {

namespace {

inline constexpr LogCategory LogObjectEdit{"Object.Edit"};

} // namespace

void EditObserver::OnUndoApplied(const EditBatch&) noexcept {
}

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

// 편집 하나의 실행 문맥이다(객체 목록은 같은 값을 뺀 뒤 — 순서 유지). observers·limit은 관찰자
// Before 때의 목록과 발행 한도다: After·Cancelled는 그 목록이 지금도 걸려 있을 때만 보낸다(CN-D18
// 짝 규칙 — 편집 중 목록이 바뀌면 새 목록은 Before를 받지 않았다).
struct EditRun {
    ObjectRegistry& registry;
    const ObjectAccessContext& access;
    Span<const EditItem> items;
    EditOrigin origin;
    Span<const ObjectHandle> objects;
    EditObservers* observers = nullptr;
    uint64 limit = 0;

    EditChange Change(uint32 objectIndex, uint32 itemIndex, EditChangeKind kind) const noexcept {
        const EditItem& item = items[itemIndex];
        EditChange change;
        change.object = objects[objectIndex];
        change.memberField = item.path.steps[0].fieldId;
        change.path = item.path;
        change.pathIndex = itemIndex;
        change.kind = kind == EditChangeKind::General ? item.kind : kind;
        change.origin = origin;
        change.objectIndex = objectIndex;
        change.batchSize = static_cast<uint32>(objects.Size());
        return change;
    }

    EditBatch Batch(EditChangeKind kind, Span<const EditObjectResult> results) const noexcept {
        return EditBatch{objects, items, origin, kind, results};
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
        for (uint32 index = 0; index < objects.Size(); ++index) {
            auto hooks = Hooks(objects[index]);
            if (!hooks) {
                return Result<void>::Failure(hooks.Error());
            }

            if (!hooks.Value().canEdit) {
                continue;
            }

            auto borrowed = registry.Resolve<Object>(access, objects[index]);
            if (!borrowed) {
                return Result<void>::Failure(borrowed.Error());
            }

            auto target = borrowed.Value().Get();
            if (!target) {
                return Result<void>::Failure(target.Error());
            }

            for (uint32 item = 0; item < items.Size(); ++item) {
                const EditQuery query{items[item].path.steps[0].fieldId, items[item].path};
                ObjectAccessScope scope(access);
                if (!hooks.Value().canEdit(*target.Value(), query)) {
                    return Result<void>::Failure(ErrorCode::Unsupported);
                }
            }
        }

        return Result<void>::Success();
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

        const EditWrite written = write(user, run.objects[index], index);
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

// (0) differs가 거짓인 객체를 뺀다.
Result<void> FilterObjects(const EditRequest& request, EditDiffersFunction differs, void* user,
                           Array<ObjectHandle>& out, uint32& unchanged) noexcept {
    unchanged = 0;
    for (uint32 index = 0; index < request.objects.Size(); ++index) {
        if (differs && !differs(user, request.objects[index], index)) {
            ++unchanged;
            continue;
        }

        if (auto pushed = out.TryPushBack(request.objects[index]); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// 최상위 필드 field를 기록한 값 box로 setter 없이 되쓴다(Interactive 취소 — CN-D19):
// 붙이기(ReadOnly 허용, 검증 hook 없이 — 기록 당시 유효했던 값) → 묶음 게시 → 필드 Apply → 통지.
// box에는 바꾼 값이 남는다.
Result<void> RestoreField(ObjectRegistry& registry, const ObjectAccessContext& access,
                          ObjectHandle object, Guid field, DetachedValue& box) noexcept {
    detail::PathRunner::MarkRestore(box);
    auto stamp = registry.MutationStamp(access, object);
    if (!stamp) {
        return Result<void>::Failure(stamp.Error());
    }

    const PathStep step{field, 0, PathSelector::None};
    const PropertyPath unit{Span<const PathStep>(&step, 1), {}};
    PreparedAttach prepared;
    if (auto located =
            PathPrepareAttach(registry, access, object, unit, box, prepared, nullptr, false);
        !located) {
        return located;
    }

    {
        auto owner = registry.Resolve(access, object);
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        auto batch = registry.BeginBatchPublish(access, object, stamp.Value(), {}, {});
        if (!batch) {
            return Result<void>::Failure(batch.Error());
        }

        prepared.Publish(batch.Value());
        batch.Value().End();
    }

    auto lease = registry.AcquireType(access, object);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    const usize position = lease.Value().FieldIndex(field);
    const RuntimeFieldOps* ops =
        position != TypeLease::NoField ? lease.Value().FieldOps(position) : nullptr;
    if (ops && ops->apply) {
        auto borrowed = registry.Resolve<Object>(access, object);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto target = borrowed.Value().Get();
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        ObjectAccessScope scope(access);
        ops->apply(*target.Value());
    }

    (void)registry.NotifyIfTarget(access, object, field);
    return Result<void>::Success();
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
    FieldValue current(edit.value.GetAllocator());
    if (!PathRead(edit.registry, edit.access, object, edit.path, current)) {
        return true;
    }

    return !SameFieldValue(current, edit.value);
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
    uint32 unchanged = 0;
    if (auto filtered = FilterObjects(request, differs, user, objects, unchanged); !filtered) {
        return Result<EditOutcome>::Failure(filtered.Error());
    }

    EditOutcome outcome;
    outcome.unchanged = unchanged;
    if (objects.IsEmpty()) {
        return Result<EditOutcome>::Success(outcome);
    }

    EditObservers* observers = registry.GetEditObservers();
    const EditRun run{registry,
                      access,
                      request.items,
                      request.origin,
                      objects.View(),
                      observers,
                      EditDispatch::Limit(observers)};
    if (auto allowed = run.CheckCanEdit(); !allowed) {
        return Result<EditOutcome>::Failure(allowed.Error());
    }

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

Result<EditOutcome> EditField(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const ObjectHandle> objects, PropertyPath path,
                              const FieldValue& value, EditChangeKind kind,
                              EditOrigin origin) noexcept {
    const EditItem items[] = {{path, kind}};
    FieldEdit edit{registry, access, path, value};
    return EditObjects(registry, access, EditRequest{objects, Span<const EditItem>(items), origin},
                       &FieldWrite, &edit, &FieldDiffers);
}

// 진행 중인 Interactive 편집이다. 접근 문맥은 복사해 둔다. 시작 값 상자는 객체 × 고유 최상위
// 필드(tops) 순서다. open은 객체마다 열린 짝의 항목 수(Begin의 BeforeEdit — 다음 갱신이 생략하고
// 그 갱신의 AfterEdit가 닫는다), succeeded·results는 Begin에서 확보한 갱신용 배열이다(Cancel —
// 소멸자 포함 — 은 할당하지 않는다).
struct InteractiveEdit::State {
    State(ObjectRegistry& registry_, const ObjectAccessContext& access_,
          const EditRequest& request) noexcept
        : registry(registry_), access(access_), items(request.items), origin(request.origin),
          objects(registry_.ObjectAllocator()), tops(registry_.ObjectAllocator()),
          open(registry_.ObjectAllocator()), succeeded(registry_.ObjectAllocator()),
          results(registry_.ObjectAllocator()) {
    }

    ~State() {
        if (counted) {
            registry.AdjustInteractiveEdits(-1);
        }

        for (usize index = boxCount; index > 0; --index) {
            boxes[index - 1].~DetachedValue();
        }

        if (boxes) {
            (void)registry.ObjectAllocator().Deallocate(boxes);
        }
    }

    EditRun Run() const noexcept {
        return EditRun{registry, access, items, origin, objects.View(), observers, limit};
    }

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
    Array<Guid> tops;
    Array<uint32> open;
    Array<uint32> succeeded;
    Array<EditObjectResult> results;
    DetachedValue* boxes = nullptr;
    usize boxCount = 0;
    // Begin의 관찰자 목록과 발행 한도다(After·Cancelled는 Begin의 Before를 받은 관찰자에게만).
    EditObservers* observers = nullptr;
    uint64 limit = 0;
    // Registry의 진행 중 Interactive 수에 들어가 있는지다(Begin 시작부터 Commit·Cancel 끝까지).
    bool counted = false;
    bool active = false;
};

namespace {

// 객체마다 최상위 필드 시작 값(메모리 — getter를 거치지 않는다)을 상자로 둔다.
Result<void> DetachStartValues(InteractiveEdit::State& state) noexcept {
    for (const EditItem& item : state.items) {
        const Guid field = item.path.steps[0].fieldId;
        bool seen = false;
        for (const Guid& top : state.tops) {
            seen = seen || top == field;
        }

        if (!seen) {
            if (auto pushed = state.tops.TryPushBack(field); !pushed) {
                return pushed;
            }
        }
    }

    const usize count = state.objects.Size() * state.tops.Size();
    Allocator& allocator = state.registry.ObjectAllocator();
    auto memory = allocator.Allocate(sizeof(DetachedValue) * count, alignof(DetachedValue));
    if (!memory) {
        return Result<void>::Failure(memory.Error());
    }

    state.boxes = static_cast<DetachedValue*>(memory.Value());
    for (; state.boxCount < count; ++state.boxCount) {
        ::new (state.boxes + state.boxCount) DetachedValue(allocator);
    }

    for (usize object = 0; object < state.objects.Size(); ++object) {
        for (usize top = 0; top < state.tops.Size(); ++top) {
            const PathStep step{state.tops[top], 0, PathSelector::None};
            const PropertyPath unit{Span<const PathStep>(&step, 1), {}};
            detail::PathCursor cursor =
                detail::PathRunner::Make(state.registry, state.access, state.objects[object],
                                         detail::PathOperation::Detach, nullptr, nullptr, nullptr);
            detail::PathRunner::BindBox(cursor, state.boxes[object * state.tops.Size() + top],
                                        nullptr);
            detail::PathRunner::SkipGetter(cursor);
            if (auto detached = detail::PathRunner::Run(cursor, unit); !detached) {
                return detached;
            }
        }
    }

    return Result<void>::Success();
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
    if (auto filtered = FilterObjects(request, differs, user, state.objects, unchanged);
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
    const EditRun run = state.Run();
    if (auto allowed = run.CheckCanEdit(); !allowed) {
        return Result<InteractiveEdit>::Failure(allowed.Error());
    }

    if (auto detached = DetachStartValues(state); !detached) {
        return Result<InteractiveEdit>::Failure(detached.Error());
    }

    // hook·관찰자 안의 다른 편집도 Busy다(개정 12 — 진행 중 표시는 Before보다 먼저 올린다).
    state.counted = true;
    registry.AdjustInteractiveEdits(1);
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
    if (auto entered = state.registry.CheckEditEntry(state.access, true); !entered) {
        return Result<EditOutcome>::Failure(entered.Error());
    }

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
        // 되쓰기·After·관찰자 발행을 한 통지 묶음 안에서 한다(필드 통지는 관찰자 뒤에 나간다).
        NotifyGroup group = OpenNotifyGroup(state.registry, state.access);
        const usize tops = state.tops.Size();
        for (uint32 object = 0; object < state.objects.Size(); ++object) {
            EditObjectResult& result = state.results[object];
            result = EditObjectResult{};
            result.object = state.objects[object];
            result.cancelled = true;
            for (usize top = 0; top < tops; ++top) {
                auto restored = RestoreField(state.registry, state.access, state.objects[object],
                                             state.tops[top], state.boxes[object * tops + top]);
                if (restored) {
                    continue;
                }

                result.result = restored.Error();
                if (restored.Error() == ErrorCode::StaleHandle ||
                    restored.Error() == ErrorCode::Destroyed) {
                    // Discard된 객체는 건너뛴다(되돌릴 객체가 없다 — 취소로 둔다).
                    break;
                }

                // 되쓰기에 실패한 객체는 쓰인 채다(앞 필드를 되돌렸으면 Partial).
                result.cancelled = false;
                result.write = top == 0 ? EditWriteState::Written : EditWriteState::Partial;
                result.changed = true;
                ++failed;
                firstError = firstError == ErrorCode::None ? restored.Error() : firstError;
                break;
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

} // namespace rocks

#endif
