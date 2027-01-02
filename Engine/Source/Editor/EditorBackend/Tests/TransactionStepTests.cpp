#include <ReflectionTestFixtures/AssignFixture.generated.h>
#include <ReflectionTestFixtures/ClassFlagFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/ModuleRegistration.h>
#include <Object/ObjectRegistry.h>
#include <Object/PathTarget.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

#include "PackageTrackerTestSupport.h"

// Transaction 단계 목록 시험이다(Docs/Design/RocksStrata/17-StructuralChanges.ko.md 17.11절
// ST4c3b): 가짜 구조 단계로 봉인(구조 단계 뒤 같은 필드의 새 기록)·적용 순서(undo 뒤에서부터, redo
// 앞에서부터)·구조 진입 검사(열린 Transaction·열린 편집·Interactive)·실패 계약(첫 단계 전 Failure,
// 뒤는 단계별 실패와 건너뜀)·Cancel(CheckApply 거부, 구조 실패 시 닫힌 Transaction 유지)을 보고,
// AssignHolder의 강한 참조 필드(ObjectRef·ObjectRefArray)가 참조 기록으로 되돌려지고 고정·구조
// 단계의 고정 해제·예산 계수·받지 않는 모양의 기록 불완전을 본다.
namespace transaction_step_tests_file {

using namespace rocks;
using namespace rocks::editor;
using reflection_fixture::AssignHolder;
using reflection_fixture::AssignTarget;

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

constexpr usize MaxCalls = 16;
constexpr usize TargetCount = 3;

struct Fixture;

// 가짜 구조 단계다: Apply마다 (id, 방향, 그때 holder.count)를 기록하고, 설정에 따라 실패한다.
struct StepLog {
    struct Call {
        uint32 id = 0;
        bool toRedoSide = false;
        int32 countSeen = 0;
    };

    Call calls[MaxCalls] = {};
    usize count = 0;
};

class FakeStep final : public StructuralStep {
public:
    FakeStep(Fixture& fixture, StepLog& log, uint32 id) noexcept
        : fixture_(fixture), log_(log), id_(id) {
    }

    Result<void> CheckApply() const noexcept override {
        return ready == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(ready);
    }

    Result<void> Prepare() noexcept override {
        ++prepared;
        return prepareFail == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(prepareFail);
    }

    Result<void> Apply(bool toRedoSide) noexcept override;

    usize AppendChanged(Array<ObjectHandle>&, Array<ObjectHandle>&) const noexcept override {
        return changes;
    }

    void Finish() noexcept override {
        ++finished;
    }

    bool Covers(ObjectHandle handle) const noexcept override {
        return !covered.IsNull() && handle == covered;
    }

    // World 객체 handle을 쥐지 않는다(15장 15.13절 4 — 명시적 무동작).
    Result<bool> RemapObjects(const ObjectRemapTable&) noexcept override {
        return Result<bool>::Success(false);
    }

    usize BoxCount() const noexcept override {
        return boxes;
    }

    ErrorCode ready = ErrorCode::None;
    ErrorCode fail = ErrorCode::None;
    ErrorCode prepareFail = ErrorCode::None;
    ObjectHandle covered{};
    usize boxes = 1;
    // AppendChanged가 알릴 바꾼 수와 Prepare·Finish 호출 수다.
    usize changes = 0;
    usize prepared = 0;
    usize finished = 0;

private:
    Fixture& fixture_;
    StepLog& log_;
    uint32 id_ = 0;
};

struct Fixture {
    explicit Fixture(SystemAllocator& allocator_, TransactionLimits limits = {}) noexcept
        : allocator(allocator_), types(allocator_), registration(types, allocator_),
          registry(allocator_, types, {0x53544550, 1}), access(registry.OwnerAccess()),
          editing(allocator_, registry, registry.OwnerAccess(), limits) {
    }

    bool Start() noexcept {
        if (!generated::ReflectionTestFixtures::RegisterModuleTypes(registration)) {
            return false;
        }

        auto made = registry.NewObject<AssignHolder>(access, TypeIdOf<AssignHolder>(), {}, {});
        if (!made) {
            return false;
        }

        holderRoot = Move(made.Value());
        holder = holderRoot.Handle();
        for (usize index = 0; index < TargetCount; ++index) {
            auto target =
                registry.NewObject<AssignTarget>(access, TypeIdOf<AssignTarget>(), {}, {});
            if (!target) {
                return false;
            }

            targetRoots[index] = Move(target.Value());
            targets[index] = targetRoots[index].Handle();
        }

        return Parse("count", countPath) && Parse("next", nextPath) &&
               Parse("group[0]", groupPath) && Parse("slots[0]", slotPath) && editing.Start();
    }

    bool Parse(const char* text, PropertyPathBuffer& out) noexcept {
        auto lease = types.Acquire(TypeIdOf<AssignHolder>());
        return lease && ParsePropertyPath(lease.Value(), StringView(text), out);
    }

    // holder의 Borrow를 쥔 채 body(object)를 부른다.
    template <class F>
    ErrorCode With(F&& body) noexcept {
        auto borrowed = registry.Resolve<AssignHolder>(access, holder);
        if (!borrowed) {
            return borrowed.Error();
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return resolved.Error();
        }

        const Result<void> done = body(*resolved.Value());
        return done ? ErrorCode::None : done.Error();
    }

    int32 Count() noexcept {
        int32 seen = -1;
        (void)With([&](AssignHolder& object) noexcept {
            seen = object.count;
            return Result<void>::Success();
        });
        return seen;
    }

    ObjectHandle Next() noexcept {
        ObjectHandle seen{};
        (void)With([&](AssignHolder& object) noexcept {
            seen = object.next.Handle();
            return Result<void>::Success();
        });
        return seen;
    }

    usize GroupSize() noexcept {
        usize seen = 0;
        (void)With([&](AssignHolder& object) noexcept {
            seen = object.group.Size();
            return Result<void>::Success();
        });
        return seen;
    }

    Result<EditOutcome> SetCount(int64 value) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle objects[] = {holder};
        return EditField(registry, access, objects, countPath.View(), field,
                         EditChangeKind::Committed, EditOrigin::User);
    }

    Result<EditOutcome> SetNext(ObjectHandle target) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::ObjectReference;
        field.reference = target;
        const ObjectHandle objects[] = {holder};
        return EditField(registry, access, objects, nextPath.View(), field,
                         EditChangeKind::Committed, EditOrigin::User);
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    // 가짜 단계를 열린 Transaction에 더한다(covered는 그 단계가 덮는 handle — 성공하면 단계 주소,
    // 실패하면 nullptr).
    FakeStep* AddStep(StepLog& log, uint32 id, ObjectHandle covered = {}) noexcept {
        auto made = UniquePtr<FakeStep>::TryMake(allocator, *this, log, id);
        if (!made) {
            return nullptr;
        }

        FakeStep* step = made.Value().Get();
        step->covered = covered;
        UniquePtr<StructuralStep> owned = Move(made.Value());
        return History().RecordStructural(owned) ? step : nullptr;
    }

    SystemAllocator& allocator;
    TypeRegistry types;
    ModuleRegistration registration;
    ObjectRegistry registry;
    ObjectAccessContext access;
    RootRef<AssignHolder> holderRoot;
    RootRef<AssignTarget> targetRoots[TargetCount];
    ObjectHandle holder{};
    ObjectHandle targets[TargetCount] = {};
    PropertyPathBuffer countPath;
    PropertyPathBuffer nextPath;
    PropertyPathBuffer groupPath;
    PropertyPathBuffer slotPath;
    // 기록부는 Registry·객체 root보다 먼저 부서진다(선언 순서 — 상자·고정이 Registry를 쥔다).
    RegistryEditing editing;
};

Result<void> FakeStep::Apply(bool toRedoSide) noexcept {
    if (log_.count < MaxCalls) {
        log_.calls[log_.count++] = {id_, toRedoSide, fixture_.Count()};
    }

    return fail == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(fail);
}

// 쓰기 콜백 안에서 구조 진입 검사를 본다(열린 편집 — Busy).
struct EntryProbe {
    Fixture& fixture;
    ErrorCode seen = ErrorCode::None;
};

EditWrite ProbeEntry(void* user, ObjectHandle, uint32) noexcept {
    auto& probe = *static_cast<EntryProbe*>(user);
    probe.seen = ErrorOf(probe.fixture.History().CheckStructuralEntry());
    return EditWrite{EditWriteState::NotWritten, false, ErrorCode::None};
}

// 쓰기 콜백 안에서 열린 Transaction의 Cancel을 부른다(열린 편집 — Busy).
struct CancelProbe {
    Fixture& fixture;
    uint64 id = 0;
    ErrorCode seen = ErrorCode::None;
};

EditWrite ProbeCancel(void* user, ObjectHandle, uint32) noexcept {
    auto& probe = *static_cast<CancelProbe*>(user);
    probe.seen = ErrorOf(probe.fixture.History().Cancel(probe.id));
    return EditWrite{EditWriteState::NotWritten, false, ErrorCode::None};
}

// group에 target을 붙이는 쓰기 콜백이다(owner Borrow를 쥐고 Registry 컨테이너 API로).
struct GroupAdd {
    Fixture& fixture;
    ObjectHandle target{};
};

EditWrite AddToGroup(void* user, ObjectHandle object, uint32) noexcept {
    auto& add = *static_cast<GroupAdd*>(user);
    const ErrorCode added = add.fixture.With([&](AssignHolder& holder) noexcept {
        return add.fixture.registry.AddReference(add.fixture.access, object, holder.group,
                                                 add.target);
    });
    return added == ErrorCode::None ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                                    : EditWrite{EditWriteState::NotWritten, false, added};
}

// group을 비우는 쓰기 콜백이다.
EditWrite ClearGroup(void* user, ObjectHandle object, uint32) noexcept {
    auto& fixture = *static_cast<Fixture*>(user);
    const ErrorCode cleared = fixture.With([&](AssignHolder& holder) noexcept {
        return fixture.registry.ClearReferences(fixture.access, object, holder.group);
    });
    return cleared == ErrorCode::None ? EditWrite{EditWriteState::Written, true, ErrorCode::None}
                                      : EditWrite{EditWriteState::NotWritten, false, cleared};
}

} // namespace

// 봉인과 순서: count 1 → 구조 A → count 2 → 구조 B는 단계 넷이다(봉인 뒤 같은 필드의 새 기록).
// undo는 B(count 2를 본다) → count 2→1 → A(count 1) → count 1→0, redo는 거꾸로다. 구조 단계만 있는
// Transaction도 End가 버리지 않는다.
TEST(TransactionStep_SealingAndOrder) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    StepLog log;
    {
        TransactionScope scope(history, "Mixed");
        REQUIRE(fixture.SetCount(1));
        REQUIRE(fixture.AddStep(log, 1));
        REQUIRE(fixture.SetCount(2));
        REQUIRE(fixture.AddStep(log, 2));
    }

    REQUIRE(history.UndoCount() == 1);
    CHECK(history.BoxCount() == 4);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 2 && undone.Value().objects.written == 2);
    CHECK(fixture.Count() == 0);
    REQUIRE(log.count == 2);
    CHECK(log.calls[0].id == 2 && log.calls[0].toRedoSide && log.calls[0].countSeen == 2);
    CHECK(log.calls[1].id == 1 && log.calls[1].toRedoSide && log.calls[1].countSeen == 1);

    REQUIRE(history.Redo());
    CHECK(fixture.Count() == 2);
    REQUIRE(log.count == 4);
    CHECK(log.calls[2].id == 1 && !log.calls[2].toRedoSide && log.calls[2].countSeen == 1);
    CHECK(log.calls[3].id == 2 && !log.calls[3].toRedoSide && log.calls[3].countSeen == 2);

    {
        TransactionScope scope(history, "Structural Only");
        REQUIRE(fixture.AddStep(log, 3));
    }

    CHECK(history.UndoCount() == 2 && history.NextUndoTitle() == StringView("Structural Only"));
}

// 구조 진입 검사: 열린 Transaction 없음 NotFound, 편집 쓰기 안(열린 편집)·진행 중 Interactive Busy,
// 편집이 끝나면(일반·Interactive Cancel — origin Undo 포함) 다시 된다. 빈 단계는
// InvalidArgument이고 실패한 단계는 호출자에게 남는다.
TEST(TransactionStep_StructuralEntryChecks) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    CHECK(ErrorOf(history.CheckStructuralEntry()) == ErrorCode::NotFound);
    TransactionScope scope(history, "Entry");
    REQUIRE(history.CheckStructuralEntry());

    const ObjectHandle objects[] = {fixture.holder};
    const EditItem items[] = {{fixture.countPath.View(), EditChangeKind::Committed}};
    EntryProbe probe{fixture};
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &ProbeEntry, &probe));
    CHECK(probe.seen == ErrorCode::Busy);
    REQUIRE(history.CheckStructuralEntry());

    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        CHECK(ErrorOf(history.CheckStructuralEntry()) == ErrorCode::Busy);
        REQUIRE(begun.Value().Cancel());
    }

    REQUIRE(history.CheckStructuralEntry());
    // origin Undo 편집도 쓰이지 않거나 취소되면 열린 편집에서 빠진다.
    probe.seen = ErrorCode::None;
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::Undo},
                        &ProbeEntry, &probe));
    CHECK(probe.seen == ErrorCode::Busy);
    REQUIRE(history.CheckStructuralEntry());
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::Undo});
        REQUIRE(begun);
        REQUIRE(begun.Value().Cancel());
    }

    REQUIRE(history.CheckStructuralEntry());
    UniquePtr<StructuralStep> empty;
    CHECK(ErrorOf(history.RecordStructural(empty)) == ErrorCode::InvalidArgument);
}

// 실패 계약: 첫 단계(마지막 구조 단계)의 바꾼 것 없는 실패와 구조 단계의 CheckApply·Prepare 거부는
// Failure이고 아무것도 쓰지 않는다. 값 단계를 쓴 뒤 구조 단계가 실패하면 Success와 단계별
// 실패이고, 남은 값 단계도 적용된다. 구조 단계는 건너뛰지 않는다 — 항목별 교환 상태라 redo도 늘
// 적용한다(17.11절 c2 리뷰).
TEST(TransactionStep_FailureContract) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    StepLog log;
    FakeStep* first = nullptr;
    FakeStep* last = nullptr;
    {
        TransactionScope scope(history, "Steps");
        REQUIRE(fixture.SetCount(1));
        first = fixture.AddStep(log, 1);
        REQUIRE(first);
        REQUIRE(fixture.SetCount(2));
        last = fixture.AddStep(log, 2);
        REQUIRE(last);
    }

    last->fail = ErrorCode::Busy;
    CHECK(ErrorOf(history.Undo()) == ErrorCode::Busy);
    CHECK(fixture.Count() == 2 && history.UndoCount() == 1);

    // 값 단계 뒤의 구조 단계를 지금 적용할 수 없으면 쓰기 전에 거부한다(위치 그대로).
    last->fail = ErrorCode::None;
    first->ready = ErrorCode::Busy;
    const usize checked = log.count;
    CHECK(ErrorOf(history.Undo()) == ErrorCode::Busy);
    CHECK(fixture.Count() == 2 && history.UndoCount() == 1 && log.count == checked);
    first->ready = ErrorCode::None;

    // Prepare 실패도 쓰기 전 거부다.
    first->prepareFail = ErrorCode::OutOfMemory;
    CHECK(ErrorOf(history.Undo()) == ErrorCode::OutOfMemory);
    CHECK(fixture.Count() == 2 && history.UndoCount() == 1 && log.count == checked);
    first->prepareFail = ErrorCode::None;

    first->fail = ErrorCode::StaleHandle;
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 1 && undone.Value().structuralFailed == 1);
    CHECK(undone.Value().structuralError == ErrorCode::StaleHandle);
    CHECK(fixture.Count() == 0);

    first->fail = ErrorCode::None;
    const usize before = log.count;
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().skipped == 0 && redone.Value().structuralApplied == 2);
    CHECK(fixture.Count() == 2);
    REQUIRE(log.count == before + 2);
    CHECK(log.calls[before].id == 1 && !log.calls[before].toRedoSide);
    CHECK(log.calls[before + 1].id == 2);
    // 바꾼 것을 알리지 않은 적용은 마무리를 부르지 않는다(더할 때의 한 번만).
    CHECK(first->finished == 1 && last->finished == 1);
}

// 바꾼 것이 있는 실패는 쓴 것이다: 첫 단계여도 Success와 단계별 실패이고 위치가 옮겨진다. 바꾼
// 단계는 Finish가 불린다(성공·실패 모두). 같은 방향을 다시 적용할 수 있다(redo 뒤 undo).
TEST(TransactionStep_PartialStructuralFailure) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    StepLog log;
    FakeStep* step = nullptr;
    {
        TransactionScope scope(history, "Partial");
        step = fixture.AddStep(log, 1);
        REQUIRE(step);
    }

    // RecordStructural이 더한 뒤 Finish를 부른다.
    CHECK(step->finished == 1);
    step->fail = ErrorCode::Busy;
    step->changes = 1;
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralFailed == 1 &&
          undone.Value().structuralError == ErrorCode::Busy);
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 1);
    CHECK(step->finished == 2 && step->prepared == 1);

    step->fail = ErrorCode::None;
    step->changes = 0;
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().structuralApplied == 1 && step->finished == 2);
    REQUIRE(history.Undo());
    REQUIRE(log.count == 3);
    CHECK(log.calls[2].toRedoSide);
}

// 바꾼 것 없는 구조 단계의 성공은 쓴 것이 아니다(17.11절 c2 재검토): 뒤 단계(undo 순서로 먼저)가
// 이미 목표 쪽이라 바꾼 것 없이 성공하고 앞 단계가 바꾼 것 없이 실패하면 Failure이고 위치 그대로다.
TEST(TransactionStep_UnchangedSuccessIsNotWritten) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    StepLog log;
    FakeStep* first = nullptr;
    {
        TransactionScope scope(history, "Two");
        first = fixture.AddStep(log, 1);
        REQUIRE(first && fixture.AddStep(log, 2));
    }

    first->fail = ErrorCode::Busy;
    CHECK(ErrorOf(history.Undo()) == ErrorCode::Busy);
    CHECK(history.UndoCount() == 1 && history.RedoCount() == 0);
    first->fail = ErrorCode::None;
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 2 && history.RedoCount() == 1);
}

// 확보한 구조 기록(17.11절 c2 재검토): ReserveStructural(0)은 InvalidArgument다. 확보한 칸이 남은
// 동안 RecordStructural은 진입 검사를 다시 하지 않는다 — 그 사이 열린 Interactive 편집이 있어도
// 기록한다. 칸을 다 쓰면 다시 검사하고(Busy), Transaction이 닫히면 남은 칸을 버린다.
TEST(TransactionStep_ReservedRecordSkipsEntryCheck) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    StepLog log;
    const ObjectHandle objects[] = {fixture.holder};
    const EditItem items[] = {{fixture.countPath.View(), EditChangeKind::Committed}};
    {
        TransactionScope scope(history, "Reserved");
        CHECK(ErrorOf(history.ReserveStructural(0)) == ErrorCode::InvalidArgument);
        REQUIRE(history.ReserveStructural(2));
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        CHECK(ErrorOf(history.CheckStructuralEntry()) == ErrorCode::Busy);
        CHECK(fixture.AddStep(log, 1) != nullptr);
        CHECK(fixture.AddStep(log, 2) != nullptr);
        CHECK(fixture.AddStep(log, 3) == nullptr);
        REQUIRE(begun.Value().Cancel());
        REQUIRE(history.ReserveStructural(1));
    }

    {
        TransactionScope scope(history, "Next");
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        CHECK(fixture.AddStep(log, 4) == nullptr);
        REQUIRE(begun.Value().Cancel());
    }

    CHECK(history.UndoCount() == 1);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 2);
}

// 덮던 구조 단계를 버리면 남은 기록이 다시 고정한다(17.11절 c2 재검토): Clear의 next 기록이 쥔 t0을
// Cover 단계가 덮어 놓게 하고, Cover를 redo 쪽에서 버리거나(새 Transaction) Cancel로 버리면 t0이
// 다시 고정되어 Collect에 살아남는다.
TEST(TransactionStep_DroppedCoverRepins) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle t0 = fixture.targets[0];
    {
        TransactionScope scope(history, "Setup");
        REQUIRE(fixture.SetNext(t0));
    }

    for (RootRef<AssignTarget>& root : fixture.targetRoots) {
        root = RootRef<AssignTarget>();
    }

    {
        TransactionScope scope(history, "Clear");
        REQUIRE(fixture.SetNext(ObjectHandle{}));
    }

    StepLog log;
    {
        TransactionScope scope(history, "Cover");
        REQUIRE(fixture.AddStep(log, 1, t0));
    }

    // 덮는 Cover를 되돌린 뒤 새 Transaction이 redo 쪽을 버린다.
    REQUIRE(history.Undo());
    {
        TransactionScope scope(history, "Other");
        REQUIRE(fixture.SetCount(5));
    }

    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.registry.Resolve<AssignTarget>(fixture.access, t0));

    // Cancel로 버린 덮개도 같다.
    {
        TransactionScope scope(history, "Cover Again");
        REQUIRE(fixture.AddStep(log, 2, t0));
        REQUIRE(scope.Cancel());
    }

    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.registry.Resolve<AssignTarget>(fixture.access, t0));
}

// Cancel: 구조 단계를 지금 적용할 수 없으면 Busy로 거부하고 Transaction을 연 채 둔다. 값 단계를
// 되쓴 뒤 구조 단계가 실패하면 버리지 않고 닫힌 Transaction으로 남긴다 — 그 뒤 undo는 구조 단계만,
// redo는 전부를 적용한다.
TEST(TransactionStep_CancelRules) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    StepLog log;
    auto begun = history.Begin("Cancel");
    REQUIRE(begun);
    FakeStep* step = fixture.AddStep(log, 1);
    REQUIRE(step);
    REQUIRE(fixture.SetCount(5));
    step->ready = ErrorCode::Busy;
    CHECK(ErrorOf(history.Cancel(begun.Value())) == ErrorCode::Busy);
    CHECK(history.IsOpen() && fixture.Count() == 5 && log.count == 0);

    step->ready = ErrorCode::None;
    step->fail = ErrorCode::InvalidArgument;
    auto canceled = history.Cancel(begun.Value());
    REQUIRE(canceled);
    CHECK(canceled.Value().structuralFailed == 1 && canceled.Value().objects.written == 1);
    CHECK(fixture.Count() == 0);
    CHECK(!history.IsOpen() && history.UndoCount() == 1);
    // 바깥 범위의 늦은 End·같은 id의 Cancel은 아무것도 하지 않는다.
    REQUIRE(history.End(begun.Value()));
    auto again = history.Cancel(begun.Value());
    REQUIRE(again);
    CHECK(again.Value().objects.written == 0 && history.UndoCount() == 1);

    // 남은 Transaction의 undo는 실패한 구조 단계만 다시 시도하고(값 대상은 이미 되쓰였다), redo는
    // 취소했던 값 편집까지 되살린다.
    step->fail = ErrorCode::None;
    const usize before = log.count;
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 1 && undone.Value().skipped == 1);
    CHECK(undone.Value().objects.written == 0 && fixture.Count() == 0);
    REQUIRE(log.count == before + 1);
    CHECK(log.calls[before].toRedoSide);
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().structuralApplied == 1 && fixture.Count() == 5);
}

// 편집 관찰자 안(열린 편집)의 Cancel은 Busy이고 Transaction을 연 채 둔다.
TEST(TransactionStep_CancelInsideEditIsBusy) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    auto begun = history.Begin("Inside");
    REQUIRE(begun);
    REQUIRE(fixture.SetCount(4));
    const ObjectHandle objects[] = {fixture.holder};
    const EditItem items[] = {{fixture.countPath.View(), EditChangeKind::Committed}};
    CancelProbe probe{fixture, begun.Value()};
    REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &ProbeCancel, &probe));
    CHECK(probe.seen == ErrorCode::Busy);
    CHECK(history.IsOpen() && fixture.Count() == 4);
    REQUIRE(history.Cancel(begun.Value()));
    CHECK(fixture.Count() == 0);
}

// 참조 기록: next(ObjectRef)와 group(ObjectRefArray) 편집이 되돌려지고, 끊긴 대상은 고정되어 GC를
// 넘긴다. 구조 단계가 덮는 handle은 고정이 풀려 회수된다. 참조 기록은 handle 수만큼 예산에 센다.
// 받지 않는 모양(정적 배열 안 참조)은 기록 불완전이고 그것만 있으면 End가 버린다.
TEST(TransactionStep_ReferenceRecordsAndPins) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    {
        TransactionScope scope(history, "Setup");
        REQUIRE(fixture.SetNext(targets[0]));
        const ObjectHandle objects[] = {fixture.holder};
        const EditItem items[] = {{fixture.groupPath.View(), EditChangeKind::Committed}};
        for (usize index = 0; index < TargetCount; ++index) {
            GroupAdd add{fixture, targets[index]};
            REQUIRE(EditObjects(fixture.registry, fixture.access,
                                {objects, items, EditOrigin::User}, &AddToGroup, &add));
        }
    }

    // 기록은 편집 전 내용(next null, group 빈 배열)이라 handle이 없다 — 각 1로 센다.
    CHECK(history.BoxCount() == 2);
    for (RootRef<AssignTarget>& root : fixture.targetRoots) {
        root = RootRef<AssignTarget>();
    }

    StepLog log;
    {
        TransactionScope scope(history, "Clear");
        REQUIRE(fixture.SetNext(ObjectHandle{}));
        const ObjectHandle objects[] = {fixture.holder};
        const EditItem items[] = {{fixture.groupPath.View(), EditChangeKind::Committed}};
        REQUIRE(EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                            &ClearGroup, &fixture));
        // 구조 단계가 t2를 덮는다 — group 기록이 쥔 t2의 고정을 놓는다.
        REQUIRE(fixture.AddStep(log, 1, targets[2]));
    }

    // Clear의 group 기록은 3 handle(t0, t1, t2)이다: Setup 2 + next 1 + group 3 + 구조 1.
    CHECK(history.BoxCount() == 7);
    CHECK(fixture.GroupSize() == 0 && fixture.Next().IsNull());
    REQUIRE(fixture.registry.Collect(fixture.access));
    // t0(next·group 기록)·t1(group 기록)은 고정으로 살고, 구조 단계가 덮은 t2는 회수된다.
    CHECK(fixture.registry.Resolve<AssignTarget>(fixture.access, targets[0]));
    CHECK(fixture.registry.Resolve<AssignTarget>(fixture.access, targets[1]));
    CHECK(!fixture.registry.Resolve<AssignTarget>(fixture.access, targets[2]));

    // undo는 구조 단계를 되돌리지만 group 기록의 t2가 회수되어 holder 대상 전체가 실패한다(쓰지
    // 않는다).
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 1 && undone.Value().objects.failed == 1);
    CHECK(fixture.Next().IsNull() && fixture.GroupSize() == 0);
}

// 다리 고정: 적용이 두 객체의 참조를 기록 쪽으로 옮길 때, 앞 객체 뒤의 추적기 콜백이 Collect를
// 불러도 뒤 객체에서 떨어진 대상은 다시 고정되기 전에 회수되지 않는다. 예산 계수는 적용 뒤 다시
// 센다.
TEST(TransactionStep_BridgePinsSurviveCollectDuringApply) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    auto second =
        fixture.registry.NewObject<AssignHolder>(fixture.access, TypeIdOf<AssignHolder>(), {}, {});
    REQUIRE(second);
    const ObjectHandle holders[] = {fixture.holder, second.Value().Handle()};
    FieldValue value(allocator);
    value.kind = ValueKind::ObjectReference;
    for (usize index = 0; index < 2; ++index) {
        value.reference = fixture.targets[index];
        const ObjectHandle one[] = {holders[index]};
        REQUIRE(EditField(fixture.registry, fixture.access, one, fixture.nextPath.View(), value,
                          EditChangeKind::Committed, EditOrigin::User));
    }

    for (RootRef<AssignTarget>& root : fixture.targetRoots) {
        root = RootRef<AssignTarget>();
    }

    {
        TransactionScope scope(history, "Clear Both");
        value.reference = ObjectHandle{};
        REQUIRE(EditField(fixture.registry, fixture.access, holders, fixture.nextPath.View(), value,
                          EditChangeKind::Committed, EditOrigin::User));
    }

    REQUIRE(history.Undo());
    CHECK(history.BoxCount() == 2);
    // 되쓴 객체마다 적용 3단계가 패키지를 묻는다(19장 19.3절) — 첫 물음에서 Collect를 부른다.
    package_tracker_test::TestPackageTracker tracker;
    struct CollectProbe {
        Fixture* fixture = nullptr;
        ErrorCode collected = ErrorCode::None;
        bool done = false;
    } probe{&fixture};
    tracker.user = &probe;
    tracker.onPackageOf = [](void* user) noexcept {
        auto& state = *static_cast<CollectProbe*>(user);
        if (!state.done) {
            state.done = true;
            state.collected = ErrorOf(state.fixture->registry.Collect(state.fixture->access));
        }
    };
    history.SetPackageTracker(&tracker);
    // redo가 두 객체의 next를 기록 쪽으로 옮긴다 — 첫 대상 뒤 콜백의 Collect가 둘째 대상을 회수하면
    // 다음 undo가 실패한다.
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().objects.written == 2 && tracker.packageOfCalls == 2);
    CHECK(probe.done && probe.collected == ErrorCode::None);
    history.SetPackageTracker(nullptr);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.written == 2 && undone.Value().objects.failed == 0);
    CHECK(fixture.Next() == fixture.targets[0]);
}

namespace {

// 적용 알림(OnUndoApplied)마다 Collect를 부르는 관찰자다(다리 고정의 빈틈을 드러낸다).
class CollectOnApply final : public EditObserver {
public:
    explicit CollectOnApply(Fixture& fixture) noexcept : fixture_(fixture) {
    }

    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch&) noexcept override {
        ++calls;
        const auto collected = fixture_.registry.Collect(fixture_.access);
        if (!collected && error == ErrorCode::None) {
            error = collected.Error();
        }
    }

    usize calls = 0;
    ErrorCode error = ErrorCode::None;

private:
    Fixture& fixture_;
};

} // namespace

// 다리 고정은 단계 여럿에 걸친다(c1 리뷰): [V1(next t0 → t1), 구조, V2(next t1 → t2)]를 undo하면
// V2가 t1을 객체에 넣고 V1 교환이 그것을 다시 떼어 V1 기록에 넣는다 — 다시 고정하기 전 V1의 적용
// 알림에서 Collect가 돌아도 t1이 회수되지 않아야 redo가 된다.
TEST(TransactionStep_BridgePinsAcrossSteps) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    REQUIRE(fixture.SetNext(targets[0]));
    StepLog log;
    {
        TransactionScope scope(history, "Retarget Twice");
        REQUIRE(fixture.SetNext(targets[1]));
        REQUIRE(fixture.AddStep(log, 1) != nullptr);
        REQUIRE(fixture.SetNext(targets[2]));
    }

    for (RootRef<AssignTarget>& root : fixture.targetRoots) {
        root = RootRef<AssignTarget>();
    }

    CollectOnApply collector(fixture);
    REQUIRE(fixture.editing.Observers().Add(collector));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.failed == 0 && fixture.Next() == targets[0]);
    CHECK(collector.calls == 2 && collector.error == ErrorCode::None);
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().objects.failed == 0 && fixture.Next() == targets[2]);
    fixture.editing.Observers().Remove(collector);
}

namespace {

// group 항목은 끊지 않는 거르기다(진입점의 World 장부 간선 거르기 자리).
bool SkipGroup(void* user, const StrongReferenceField& entry) noexcept {
    return !(entry.field == *static_cast<const Guid*>(user));
}

// holder를 기록 없이 next t0, group [t0, t1]로 둔다(Registry 직접 — 편집 진입점이 아니다).
ErrorCode SetCutStart(Fixture& fixture) noexcept {
    return fixture.With([&](AssignHolder& holder) noexcept {
        const ObjectHandle* targets = fixture.targets;
        const Result<void> steps[] = {
            fixture.registry.SetReference(fixture.access, fixture.holder, holder.next, targets[0]),
            fixture.registry.AddReference(fixture.access, fixture.holder, holder.group, targets[0]),
            fixture.registry.AddReference(fixture.access, fixture.holder, holder.group,
                                          targets[1])};
        for (const Result<void>& step : steps) {
            if (!step) {
                return Result<void>::Failure(step.Error());
            }
        }

        return Result<void>::Success();
    });
}

bool GroupIs(Fixture& fixture, ObjectHandle first, ObjectHandle second) noexcept {
    bool same = false;
    (void)fixture.With([&](AssignHolder& holder) noexcept {
        same = holder.group.Size() == 2 && holder.group[0] == first && holder.group[1] == second;
        return Result<void>::Success();
    });
    return same;
}

Guid FieldIdOf(const char* name) noexcept {
    for (const FieldSchema& field : GeneratedType<AssignHolder>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == StringView(name)) {
            return field.id;
        }
    }

    return Guid{};
}

} // namespace

// 강제 참조 끊기(17.11절 ST4c3c): 열린 Transaction 밖은 NotFound. 대상을 가리키는 필드를 null로
// 끊고(끊은 수 — 배열 길이 그대로) 끊기 전 내용을 확정 기록으로 남겨 undo가 되살리고 redo가 다시
// 끊는다. 끊긴 대상은 기록의 고정으로 GC를 넘긴다. 거르기가 뺀 항목은 그대로이고, 끊을 수 없는
// 자리(정적 배열 slots)가 남으면 Unsupported로 아무것도 쓰지 않는다.
TEST(TransactionStep_CutStrongReferences) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    REQUIRE(SetCutStart(fixture) == ErrorCode::None);
    const ObjectHandle doomed[] = {targets[0]};
    CHECK(ErrorOf(history.CutStrongReferences(doomed, nullptr, nullptr, nullptr)) ==
          ErrorCode::NotFound);

    {
        TransactionScope scope(history, "Cut");
        auto cut = history.CutStrongReferences(doomed, nullptr, nullptr, nullptr);
        REQUIRE(cut);
        CHECK(cut.Value() == 2);
    }

    CHECK(fixture.Next().IsNull() && GroupIs(fixture, ObjectHandle{}, targets[1]));
    REQUIRE(history.UndoCount() == 1);
    // next 기록 1 + group 기록 2 handle(t0, t1)
    CHECK(history.BoxCount() == 3);
    fixture.targetRoots[0] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(fixture.registry.Resolve<AssignTarget>(fixture.access, targets[0]));

    REQUIRE(history.Undo());
    CHECK(fixture.Next() == targets[0] && GroupIs(fixture, targets[0], targets[1]));
    REQUIRE(history.Redo());
    CHECK(fixture.Next().IsNull() && GroupIs(fixture, ObjectHandle{}, targets[1]));
    REQUIRE(history.Undo());

    // 거르기: group 항목은 끊지 않는다.
    const Guid group = FieldIdOf("group");
    {
        TransactionScope scope(history, "Cut Next Only");
        auto cut =
            history.CutStrongReferences(doomed, &SkipGroup, nullptr, const_cast<Guid*>(&group));
        REQUIRE(cut);
        CHECK(cut.Value() == 1);
    }

    CHECK(fixture.Next().IsNull() && GroupIs(fixture, targets[0], targets[1]));
    REQUIRE(history.Undo());
    CHECK(fixture.Next() == targets[0]);

    // 끊을 수 없는 자리(slots[0] → t1)가 있으면 아무것도 쓰지 않는다.
    REQUIRE(fixture.With([&](AssignHolder& holder) noexcept {
        return fixture.registry.SetReference(fixture.access, fixture.holder, holder.slots[0],
                                             targets[1]);
    }) == ErrorCode::None);
    const ObjectHandle second[] = {targets[1]};
    {
        TransactionScope scope(history, "Refused");
        CHECK(ErrorOf(history.CutStrongReferences(second, nullptr, nullptr, nullptr)) ==
              ErrorCode::Unsupported);
    }

    CHECK(GroupIs(fixture, targets[0], targets[1]));
}

// 짝을 준 끊기: 짝이 있는 대상은 새 객체로 바꾸고 없는 것은 null로 끊는다. undo와 redo가 오간다.
TEST(TransactionStep_CutReplacesPairs) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    REQUIRE(SetCutStart(fixture) == ErrorCode::None);
    const ObjectHandle doomed[] = {targets[1], targets[0]};
    const ObjectReplacement twice[] = {{targets[0], targets[2]}, {targets[0], targets[1]}};
    {
        TransactionScope scope(history, "Refused");
        CHECK(ErrorOf(history.CutStrongReferences(doomed, nullptr, nullptr, nullptr, nullptr,
                                                  twice)) == ErrorCode::InvalidArgument);
    }

    CHECK(fixture.Next() == targets[0] && GroupIs(fixture, targets[0], targets[1]));
    const ObjectReplacement pairs[] = {{targets[0], targets[2]}};
    {
        TransactionScope scope(history, "Replace");
        auto cut = history.CutStrongReferences(doomed, nullptr, nullptr, nullptr, nullptr, pairs);
        REQUIRE(cut);
        CHECK(cut.Value() == 3);
    }

    for (uint32 round = 0; round < 2; ++round) {
        CHECK(fixture.Next() == targets[2] && GroupIs(fixture, targets[2], ObjectHandle{}));
        REQUIRE(history.Undo());
        CHECK(fixture.Next() == targets[0] && GroupIs(fixture, targets[0], targets[1]));
        REQUIRE(history.Redo());
    }

    // 영수증으로 되돌리면 짝으로 바꾼 것도 돌아온다.
    const ObjectHandle moved[] = {targets[2]};
    const ObjectReplacement back[] = {{targets[2], targets[1]}};
    TransactionScope scope(history, "Revert");
    CutReceipt receipt(allocator);
    REQUIRE(history.CutStrongReferences(moved, nullptr, nullptr, nullptr, &receipt, back));
    CHECK(fixture.Next() == targets[1] && GroupIs(fixture, targets[1], ObjectHandle{}));
    REQUIRE(history.RevertCut(receipt));
    CHECK(fixture.Next() == targets[2] && GroupIs(fixture, targets[2], ObjectHandle{}));
}

// 준비한 값을 쓰면 상자가 쓰기 전 값을 담는다. 같은 edits를 다시 쓰면 되돌아가고, undo는
// Transaction 전으로 돌아간다. 차례가 잘못됐거나 죽은 객체가 섞이면 아무것도 쓰지 않는다.
TEST(TransactionStep_SwapRecorded) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const Guid count = FieldIdOf("count");
    const auto prepare = [&](int64 value, FieldValueEdit& out) noexcept {
        Allocator& objects = fixture.registry.ObjectAllocator();
        auto box = UniquePtr<DetachedValue>::TryMake(objects, objects);
        if (!box || !CaptureUndoValue(fixture.registry, fixture.access, fixture.holder, count,
                                      *box.Value())) {
            return false;
        }

        FieldValue next(allocator);
        next.kind = ValueKind::Int32;
        next.signedInteger = value;
        if (!PathWrite(fixture.registry, fixture.access, PathTarget::Value(*box.Value()),
                       fixture.countPath.View(), next)) {
            return false;
        }

        out.owner = fixture.holder;
        out.field = count;
        out.box = Move(box.Value());
        return true;
    };
    FieldValueEdit edits[1];
    REQUIRE(prepare(7, edits[0]));
    CHECK(ErrorOf(history.SwapRecorded(edits)) == ErrorCode::NotFound);
    CHECK(fixture.Count() == 0);
    {
        TransactionScope scope(history, "Swap");
        REQUIRE(history.SwapRecorded(edits));
        CHECK(fixture.Count() == 7);
        REQUIRE(history.SwapRecorded(edits));
        CHECK(fixture.Count() == 0);
        REQUIRE(history.SwapRecorded(edits));
    }

    REQUIRE(history.UndoCount() == 1);
    for (uint32 round = 0; round < 2; ++round) {
        CHECK(fixture.Count() == 7);
        REQUIRE(history.Undo());
        CHECK(fixture.Count() == 0);
        REQUIRE(history.Redo());
    }

    FieldValueEdit twice[2];
    REQUIRE(prepare(8, twice[0]) && prepare(9, twice[1]));
    FieldValueEdit dead[2];
    REQUIRE(prepare(8, dead[0]) && prepare(9, dead[1]));
    dead[1].owner = ObjectHandle{};
    TransactionScope scope(history, "Refused");
    CHECK(ErrorOf(history.SwapRecorded(twice)) == ErrorCode::InvalidArgument);
    CHECK(!history.SwapRecorded(dead));
    CHECK(fixture.Count() == 7);
}

// struct 필드(mixed) 안의 참조 끊기: 나머지 멤버(정수·문자열)는 그대로이고 undo·redo가 오간다. 첫
// undo 뒤에도 문자열 버퍼의 소유가 맞는다(Collect와 소멸이 본다).
TEST(TransactionStep_CutStructMember) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    const StringView note("a note that is longer than any inline buffer of a string");
    REQUIRE(fixture.With([&](AssignHolder& holder) noexcept {
        holder.mixed.weight = 3;
        if (auto written = holder.mixed.note.TryAssign(note); !written) {
            return written;
        }

        return fixture.registry.SetReference(fixture.access, fixture.holder, holder.mixed.link,
                                             targets[0]);
    }) == ErrorCode::None);
    auto is = [&](ObjectHandle link) noexcept {
        bool same = false;
        (void)fixture.With([&](AssignHolder& holder) noexcept {
            same = holder.mixed.weight == 3 && holder.mixed.note.View() == note &&
                   holder.mixed.link.Handle() == link;
            return Result<void>::Success();
        });
        return same;
    };
    const ObjectHandle doomed[] = {targets[0]};
    {
        TransactionScope scope(history, "Cut");
        auto cut = history.CutStrongReferences(doomed, nullptr, nullptr, nullptr);
        REQUIRE(cut);
        CHECK(cut.Value() == 1);
    }

    CHECK(is(ObjectHandle{}));
    fixture.targetRoots[0] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Collect(fixture.access));
    for (uint32 round = 0; round < 2; ++round) {
        REQUIRE(history.Undo());
        CHECK(is(targets[0]));
        REQUIRE(history.Redo());
        CHECK(is(ObjectHandle{}));
        REQUIRE(fixture.registry.Collect(fixture.access));
    }
}

// 구조 단계 뒤(새 값 단계)의 끊기: ReadOnly 단일 참조(anchorLink)와 Map 값(named a — 키는 그대로)을
// 끊고, undo가 둘을 되살린 뒤 구조 단계를 되돌리며 redo가 다시 끊는다. 끊지 않은 next는 그대로다.
TEST(TransactionStep_CutReadOnlyAndMapAfterStep) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    REQUIRE(fixture.With([&](AssignHolder& holder) noexcept {
        const Result<void> steps[] = {
            fixture.registry.SetReference(fixture.access, fixture.holder, holder.anchorLink,
                                          targets[0]),
            fixture.registry.SetMapReference(fixture.access, fixture.holder, holder.named,
                                             StringView("a"), targets[0]),
            fixture.registry.SetReference(fixture.access, fixture.holder, holder.next, targets[1])};
        for (const Result<void>& step : steps) {
            if (!step) {
                return Result<void>::Failure(step.Error());
            }
        }

        return Result<void>::Success();
    }) == ErrorCode::None);
    auto isCut = [&fixture, targets](bool cut) noexcept {
        bool same = false;
        (void)fixture.With([&](AssignHolder& holder) noexcept {
            const ObjectHandle expected = cut ? ObjectHandle{} : targets[0];
            const ObjectHandle* a = holder.named.Find(StringView("a"));
            same = holder.anchorLink.Handle() == expected && a != nullptr && *a == expected &&
                   holder.next.Handle() == targets[1];
            return Result<void>::Success();
        });
        return same;
    };

    StepLog log;
    const ObjectHandle doomed[] = {targets[0]};
    {
        TransactionScope scope(history, "Step Then Cut");
        REQUIRE(fixture.AddStep(log, 1) != nullptr);
        auto cut = history.CutStrongReferences(doomed, nullptr, nullptr, nullptr);
        REQUIRE(cut);
        CHECK(cut.Value() == 2);
    }

    CHECK(isCut(true));
    fixture.targetRoots[0] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(history.Undo());
    CHECK(isCut(false));
    REQUIRE(log.count == 1 && log.calls[0].id == 1);
    REQUIRE(history.Redo());
    CHECK(isCut(true));
}

// Required 필드를 끊으면 owner를 저장할 수 없게 되므로 끊기 전체가 Unsupported이고 아무것도 쓰지
// 않는다(c1 리뷰).
TEST(TransactionStep_CutRefusesRequiredField) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle target = fixture.targets[0];
    auto made = fixture.registry.NewObject<reflection_fixture::ClassFlagHolder>(
        fixture.access, TypeIdOf<reflection_fixture::ClassFlagHolder>(), {}, {});
    REQUIRE(made);
    const ObjectHandle owner = made.Value().Handle();
    auto readBoth = [&](ObjectHandle& strong, ObjectHandle& needed) noexcept {
        auto borrowed =
            fixture.registry.Resolve<reflection_fixture::ClassFlagHolder>(fixture.access, owner);
        if (!borrowed) {
            return false;
        }

        auto resolved = borrowed.Value().Get();
        if (!resolved) {
            return false;
        }

        strong = resolved.Value()->strong.Handle();
        needed = resolved.Value()->needed.Handle();
        return true;
    };
    {
        auto borrowed =
            fixture.registry.Resolve<reflection_fixture::ClassFlagHolder>(fixture.access, owner);
        REQUIRE(borrowed);
        auto resolved = borrowed.Value().Get();
        REQUIRE(resolved);
        REQUIRE(
            fixture.registry.SetReference(fixture.access, owner, resolved.Value()->strong, target));
        REQUIRE(
            fixture.registry.SetReference(fixture.access, owner, resolved.Value()->needed, target));
    }

    const ObjectHandle doomed[] = {target};
    {
        TransactionScope scope(history, "Refused");
        CHECK(ErrorOf(history.CutStrongReferences(doomed, nullptr, nullptr, nullptr)) ==
              ErrorCode::Unsupported);
    }

    ObjectHandle strong{};
    ObjectHandle needed{};
    REQUIRE(readBoth(strong, needed));
    CHECK(strong == target && needed == target);
    CHECK(history.UndoCount() == 0);

    // 짝으로 바꾸면 null이 되지 않으므로 받는다.
    const ObjectHandle next = fixture.targets[1];
    const ObjectReplacement pairs[] = {{target, next}};
    {
        TransactionScope scope(history, "Replace");
        auto cut = history.CutStrongReferences(doomed, nullptr, nullptr, nullptr, nullptr, pairs);
        CHECK(cut && cut.Value() == 2);
    }

    REQUIRE(readBoth(strong, needed));
    CHECK(strong == next && needed == next);
    REQUIRE(history.Undo());
    REQUIRE(readBoth(strong, needed));
    CHECK(strong == target && needed == target);
}

// 첫 기록 규칙: 같은 Transaction에서 먼저 바꾼 필드를 끊으면 옛 기록(Transaction 전 내용)을 두고
// 새 기록은 버린다 — undo는 Transaction 전으로 돌아간다.
TEST(TransactionStep_CutKeepsFirstRecord) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    REQUIRE(SetCutStart(fixture) == ErrorCode::None);
    {
        TransactionScope scope(history, "Retarget Then Cut");
        REQUIRE(fixture.SetNext(targets[2]));
        const ObjectHandle doomed[] = {targets[2]};
        auto cut = history.CutStrongReferences(doomed, nullptr, nullptr, nullptr);
        REQUIRE(cut);
        CHECK(cut.Value() == 1);
    }

    CHECK(fixture.Next().IsNull());
    REQUIRE(history.Undo());
    CHECK(fixture.Next() == targets[0]);
    REQUIRE(history.Redo());
    CHECK(fixture.Next().IsNull());
}

// 받지 않는 모양(정적 배열 안 참조 slots)은 기록 불완전이다: 그것만 바꾼 Transaction은 End가
// 버리고, 값 필드와 함께면 값 필드만 되돌린다.
TEST(TransactionStep_UnsupportedShapeIsIncomplete) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    FieldValue slot(allocator);
    slot.kind = ValueKind::ObjectReference;
    slot.reference = fixture.targets[0];
    const ObjectHandle objects[] = {fixture.holder};
    {
        TransactionScope scope(history, "Slot Only");
        REQUIRE(EditField(fixture.registry, fixture.access, objects, fixture.slotPath.View(), slot,
                          EditChangeKind::Committed, EditOrigin::User));
    }

    CHECK(history.UndoCount() == 0);
    {
        TransactionScope scope(history, "Count And Slot");
        REQUIRE(fixture.SetCount(3));
        slot.reference = fixture.targets[1];
        REQUIRE(EditField(fixture.registry, fixture.access, objects, fixture.slotPath.View(), slot,
                          EditChangeKind::Committed, EditOrigin::User));
    }

    REQUIRE(history.UndoCount() == 1);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().incomplete);
    CHECK(fixture.Count() == 0);
}

// 끊기 영수증(17.11절 c2 리뷰): RevertCut이 끊기 전 내용으로 되쓰고 새 기록을 빼서 끊기만 담은
// Transaction은 End가 버린다. 같은 필드를 앞서 기록했으면(첫 기록 규칙) 영수증이 쥔 기록으로 되쓰고
// 옛 기록은 남아 undo가 Transaction 전 값으로 돌린다. 다른 Transaction의 영수증은 InvalidArgument,
// 쓰인 영수증에 다시 끊기는 InvalidArgument다.
TEST(TransactionStep_RevertCut) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    {
        TransactionScope scope(history, "Setup");
        REQUIRE(fixture.SetNext(targets[0]));
    }

    const ObjectHandle first[] = {targets[0]};
    CutReceipt receipt(allocator);
    {
        TransactionScope scope(history, "Cut Only");
        auto cut = history.CutStrongReferences(first, nullptr, nullptr, nullptr, &receipt);
        REQUIRE(cut);
        CHECK(cut.Value() == 1 && receipt.Count() == 1 && fixture.Next().IsNull());
        CHECK(ErrorOf(history.CutStrongReferences(first, nullptr, nullptr, nullptr, &receipt)) ==
              ErrorCode::InvalidArgument);
        REQUIRE(history.RevertCut(receipt));
        CHECK(receipt.Count() == 0 && fixture.Next() == targets[0]);
    }

    CHECK(history.UndoCount() == 1);
    const ObjectHandle second[] = {targets[1]};
    {
        TransactionScope scope(history, "Set Then Cut");
        REQUIRE(fixture.SetNext(targets[1]));
        REQUIRE(history.CutStrongReferences(second, nullptr, nullptr, nullptr, &receipt));
        CHECK(fixture.Next().IsNull());
        REQUIRE(history.RevertCut(receipt));
        CHECK(fixture.Next() == targets[1]);
    }

    REQUIRE(history.UndoCount() == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.Next() == targets[0]);
    REQUIRE(history.Redo());
    CHECK(fixture.Next() == targets[1]);

    // 끊은 Transaction이 닫혔어도 가장 최근이면 그 기록으로 되돌리고, 끊기만 담았으면 버린다(hook이
    // End로 닫은 경우 — 17.11절 c2 재검토 중 1).
    {
        TransactionScope scope(history, "Closed Receipt");
        REQUIRE(history.CutStrongReferences(second, nullptr, nullptr, nullptr, &receipt));
    }

    CHECK(history.UndoCount() == 3 && fixture.Next().IsNull());
    REQUIRE(history.RevertCut(receipt));
    CHECK(receipt.Count() == 0 && fixture.Next() == targets[1] && history.UndoCount() == 2);

    // Cancel한 Transaction의 끊기는 Cancel이 되돌렸다 — 무동작 성공이다.
    {
        TransactionScope scope(history, "Canceled Receipt");
        REQUIRE(history.CutStrongReferences(second, nullptr, nullptr, nullptr, &receipt));
        REQUIRE(scope.Cancel());
    }

    CHECK(fixture.Next() == targets[1]);
    REQUIRE(history.RevertCut(receipt));
    CHECK(receipt.Count() == 0 && fixture.Next() == targets[1] && history.UndoCount() == 2);

    // 그 뒤 다른 Transaction이 더해졌으면 되돌리지 않는다.
    {
        TransactionScope scope(history, "Stale Receipt");
        REQUIRE(history.CutStrongReferences(second, nullptr, nullptr, nullptr, &receipt));
    }

    {
        TransactionScope scope(history, "Later");
        REQUIRE(fixture.SetCount(3));
    }

    CHECK(ErrorOf(history.RevertCut(receipt)) == ErrorCode::InvalidArgument);
}

// 원소 struct 배열 안 참조의 끊기(17.11절 ST4c3a2): undo·redo가 원소의 값과 참조를 함께 되돌리고,
// 끊은 뒤 값 멤버가 바뀌어도 RevertCut은 끊기 전 내용으로 되쓴다.
TEST(TransactionStep_CutStructElements) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    const ObjectHandle* targets = fixture.targets;
    REQUIRE(fixture.With([&](AssignHolder& holder) noexcept -> Result<void> {
        for (usize at = 0; at < 2; ++at) {
            auto index = fixture.registry.AddElement(fixture.access, fixture.holder, holder.items);
            if (!index) {
                return Result<void>::Failure(index.Error());
            }

            holder.items[at].weight = static_cast<int32>(at) + 1;
            if (auto linked = fixture.registry.SetElementReference(
                    fixture.access, fixture.holder, holder.items, at, holder.items[at].link,
                    targets[at]);
                !linked) {
                return linked;
            }
        }

        return Result<void>::Success();
    }) == ErrorCode::None);
    const auto itemsAre = [&](int32 weight, ObjectHandle first) noexcept {
        bool same = false;
        (void)fixture.With([&](AssignHolder& holder) noexcept {
            same = holder.items.Size() == 2 && holder.items[0].weight == weight &&
                   holder.items[1].weight == 2 && holder.items[0].link.Handle() == first &&
                   holder.items[1].link.Handle() == targets[1];
            return Result<void>::Success();
        });
        return same;
    };

    const ObjectHandle doomed[] = {targets[0]};
    {
        TransactionScope scope(history, "Cut");
        auto cut = history.CutStrongReferences(doomed, nullptr, nullptr, nullptr);
        REQUIRE(cut);
        CHECK(cut.Value() == 1);
    }

    CHECK(itemsAre(1, ObjectHandle{}));
    fixture.targetRoots[0] = RootRef<AssignTarget>();
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(history.Undo());
    CHECK(itemsAre(1, targets[0]));
    REQUIRE(history.Redo());
    CHECK(itemsAre(1, ObjectHandle{}));
    REQUIRE(history.Undo());

    CutReceipt receipt(allocator);
    {
        TransactionScope scope(history, "Revert");
        REQUIRE(history.CutStrongReferences(doomed, nullptr, nullptr, nullptr, &receipt));
        REQUIRE(fixture.With([](AssignHolder& holder) noexcept {
            holder.items[0].weight = 9;
            return Result<void>::Success();
        }) == ErrorCode::None);
        REQUIRE(history.RevertCut(receipt));
    }

    CHECK(itemsAre(1, targets[0]));
}

// 확보 칸 돌려놓기(17.11절 c2 재검토 하 2): CancelReservation 뒤에는 기록이 다시 진입 검사를
// 받는다.
TEST(TransactionStep_CancelReservation) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    TransactionHistory& history = fixture.History();
    StepLog log;
    const ObjectHandle objects[] = {fixture.holder};
    const EditItem items[] = {{fixture.countPath.View(), EditChangeKind::Committed}};
    TransactionScope scope(history, "Returned");
    REQUIRE(history.ReserveStructural(2));
    history.CancelReservation(2);
    auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                        {objects, items, EditOrigin::User});
    REQUIRE(begun);
    CHECK(fixture.AddStep(log, 1) == nullptr);
    REQUIRE(begun.Value().Cancel());
    history.CancelReservation(1);
    CHECK(fixture.AddStep(log, 2) != nullptr);
}

} // namespace transaction_step_tests_file
