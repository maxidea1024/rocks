#include <ReflectionTestFixtures/EditFixture.generated.h>

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <TestSupport/Test.h>

#include "PackageTrackerTestSupport.h"

// Transaction 기록부 시험이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.9절 — ST4b 완료
// 기준). 창·장치 없이 리플렉션 시험 fixture(EditTarget)로 값 편집·drag·잠정 기록
// 철회·중첩·취소·적용·기록 실패·예산·장벽·관찰자 공존·통지 순서를 본다. undo·redo 왕복은 객체
// 그래프 저장 byte로 비교한다.
namespace transaction_history_tests_file {

using namespace rocks;
using namespace rocks::editor;
using EditTarget = reflection_fixture::EditTarget;
using EditTargetChild = reflection_fixture::EditTargetChild;

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

struct Fixture {
    explicit Fixture(Allocator& allocator_, TransactionLimits limits = {}) noexcept
        : allocator(allocator_), types(allocator_), registry(allocator_, types, {0x45445452, 1}),
          editing(allocator_, registry, registry.OwnerAccess(), limits) {
    }

    bool Start() noexcept {
        if (!GeneratedType<EditTarget>::Register(types) ||
            !GeneratedType<EditTargetChild>::Register(types)) {
            return false;
        }

        return Parse("level", levelPath) && Parse("title", titlePath) &&
               Parse("partner", partnerPath) && editing.Start();
    }

    bool Parse(const char* text, PropertyPathBuffer& out) noexcept {
        auto lease = types.Acquire(TypeIdOf<EditTarget>());
        return lease && ParsePropertyPath(lease.Value(), StringView(text), out);
    }

    RootRef<EditTarget> Make(int32 level) noexcept {
        auto created = registry.NewObject<EditTarget>(access, TypeIdOf<EditTarget>(), {}, {});
        if (!created) {
            return RootRef<EditTarget>();
        }

        if (EditTarget* target = Get(created.Value().Handle())) {
            target->level = level;
        }

        return Move(created.Value());
    }

    EditTarget* Get(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<EditTarget>(access, object);
        if (!borrowed) {
            return nullptr;
        }

        auto target = borrowed.Value().Get();
        return target ? target.Value() : nullptr;
    }

    int32 Level(ObjectHandle object) noexcept {
        EditTarget* target = Get(object);
        return target ? target->level : -1;
    }

    Result<EditOutcome> SetLevel(Span<const ObjectHandle> objects, int64 value) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        return EditField(registry, access, objects, levelPath.View(), field,
                         EditChangeKind::Committed, EditOrigin::User);
    }

    Result<EditOutcome> SetTitle(Span<const ObjectHandle> objects, const char* value) noexcept {
        FieldValue field(allocator);
        field.kind = ValueKind::Utf8String;
        if (!field.string.TryAssign(StringView(value))) {
            return Result<EditOutcome>::Failure(ErrorCode::OutOfMemory);
        }

        return EditField(registry, access, objects, titlePath.View(), field,
                         EditChangeKind::Committed, EditOrigin::User);
    }

    Array<uint8> Save(ObjectHandle root) noexcept {
        auto saved = SaveObjectGraph(allocator, registry, access, root);
        return saved ? Move(saved.Value()) : Array<uint8>(allocator);
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    // 기록부는 Registry보다 먼저 부서진다(선언 순서 — 상자가 ObjectAllocator를 쥔다).
    RegistryEditing editing;
    PropertyPathBuffer levelPath;
    PropertyPathBuffer titlePath;
    PropertyPathBuffer partnerPath;
};

bool SameBytes(const Array<uint8>& a, const Array<uint8>& b) noexcept {
    if (a.Size() != b.Size() || a.IsEmpty()) {
        return false;
    }

    for (usize index = 0; index < a.Size(); ++index) {
        if (a[index] != b[index]) {
            return false;
        }
    }

    return true;
}

// level을 value로 경로 쓰기(setter 경유)한다. fail이면 쓰지 않고 NotWritten을 돌려준다.
struct LevelWrite {
    Fixture& fixture;
    int64 value = 0;
    bool fail = false;
};

EditWrite WriteLevel(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<LevelWrite*>(user);
    if (write.fail) {
        return EditWrite{EditWriteState::NotWritten, false, ErrorCode::InvalidArgument};
    }

    FieldValue value(write.fixture.allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = write.value;
    if (auto written = PathWrite(write.fixture.registry, write.fixture.access, object,
                                 write.fixture.levelPath.View(), value);
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

// 상태 통지 순서를 모은다.
class EventLog final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (count < MaxEvents) {
            kinds[count++] = event.kind;
        }
    }

    static constexpr usize MaxEvents = 32;
    TransactionEventKind kinds[MaxEvents] = {};
    usize count = 0;
};

// 같은 목록의 다른 관찰자(시험용 dirty 표시)다. onBefore가 있으면 첫 Before 안에서 한 번 부른다.
class CountingObserver final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
        ++before;
        if (onBefore) {
            auto call = onBefore;
            onBefore = nullptr;
            call(user);
        }
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
        ++after;
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    uint32 before = 0;
    uint32 after = 0;
    void (*onBefore)(void* user) noexcept = nullptr;
    void* user = nullptr;
};

} // namespace

// 값 편집: 두 객체·두 필드 한 Transaction의 undo가 편집 전 그래프로, redo가 편집 뒤 그래프로
// 돌아간다(저장 byte 비교). 같은 Transaction의 두 편집은 같은 대상에 붙는다.
TEST(Transaction_ValueEditsUndoAndRedoRoundTrip) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(1);
    auto b = fixture.Make(2);
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    const Array<uint8> beforeA = fixture.Save(a.Handle());
    const Array<uint8> beforeB = fixture.Save(b.Handle());
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Set Level And Title");
        REQUIRE(scope.IsOpen());
        REQUIRE(fixture.SetLevel(objects, 7));
        REQUIRE(fixture.SetTitle(objects, "renamed"));
    }

    CHECK(!history.IsOpen());
    CHECK(history.UndoCount() == 1 && history.RedoCount() == 0);
    CHECK(history.NextUndoTitle() == StringView("Set Level And Title"));
    // 대상 둘(객체마다 하나), 필드 둘씩이다.
    CHECK(history.BoxCount() == 4);
    const Array<uint8> afterA = fixture.Save(a.Handle());
    const Array<uint8> afterB = fixture.Save(b.Handle());
    CHECK(!SameBytes(beforeA, afterA));

    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.written == 2 && undone.Value().objects.failed == 0);
    CHECK(SameBytes(fixture.Save(a.Handle()), beforeA));
    CHECK(SameBytes(fixture.Save(b.Handle()), beforeB));
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 1);
    CHECK(ErrorOf(history.Undo()) == ErrorCode::NotFound);

    REQUIRE(history.Redo());
    CHECK(SameBytes(fixture.Save(a.Handle()), afterA));
    CHECK(SameBytes(fixture.Save(b.Handle()), afterB));
    CHECK(ErrorOf(history.Redo()) == ErrorCode::NotFound);
}

namespace {

// 적용 통지(OnUndoApplied)의 객체 순서를 모은다.
class OrderProbe final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch& batch) noexcept override {
        for (const ObjectHandle object : batch.objects) {
            if (count < MaxObjects) {
                objects[count++] = object;
            }
        }
    }

    static constexpr usize MaxObjects = 8;
    ObjectHandle objects[MaxObjects] = {};
    usize count = 0;
};

} // namespace

// 한 값 단계 안에서 Outer가 깊은 대상을 owner보다 먼저 적용한다(15.4절 대상 순서 — UE
// ChangedObjects.KeyStableSort). 같은 깊이는 기록 순이다.
TEST(Transaction_TargetsApplyDeepestOuterFirst) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto owner = fixture.Make(1);
    auto other = fixture.Make(2);
    REQUIRE(!owner.Handle().IsNull() && !other.Handle().IsNull());
    auto child = fixture.registry.NewObject<EditTarget>(fixture.access, TypeIdOf<EditTarget>(),
                                                        owner.Handle(), "Child");
    REQUIRE(child);
    auto grand = fixture.registry.NewObject<EditTarget>(fixture.access, TypeIdOf<EditTarget>(),
                                                        child.Value().Handle(), "Grand");
    REQUIRE(grand);
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Levels");
        const ObjectHandle objects[] = {owner.Handle(), child.Value().Handle(),
                                        grand.Value().Handle(), other.Handle()};
        REQUIRE(fixture.SetLevel(objects, 5));
    }

    OrderProbe probe;
    REQUIRE(fixture.editing.Observers().Add(probe));
    REQUIRE(history.Undo());
    fixture.editing.Observers().Remove(probe);
    REQUIRE(probe.count == 4);
    CHECK(probe.objects[0] == grand.Value().Handle());
    CHECK(probe.objects[1] == child.Value().Handle());
    CHECK(probe.objects[2] == owner.Handle() && probe.objects[3] == other.Handle());
    CHECK(fixture.Level(owner.Handle()) == 1 && fixture.Level(other.Handle()) == 2);
}

// drag(Begin → Update × N → Commit)는 undo 하나이고 시작 값으로 돌아간다.
TEST(Transaction_InteractiveDragIsOneUndo) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(3);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();
    auto token = history.BeginToken("Drag Level");
    REQUIRE(token);
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        LevelWrite write{fixture, 4};
        for (int64 value = 4; value <= 6; ++value) {
            write.value = value;
            REQUIRE(edit.Update(&WriteLevel, &write));
        }

        write.value = 9;
        REQUIRE(edit.Commit(&WriteLevel, &write));
    }

    REQUIRE(token.Value().End());
    CHECK(fixture.Level(objects[0]) == 9);
    CHECK(history.UndoCount() == 1 && history.BoxCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Level(objects[0]) == 3);
    REQUIRE(history.Redo());
    CHECK(fixture.Level(objects[0]) == 9);
}

// 잠정 기록 철회: 쓰기 실패(NotWritten)·BeforeEdit 실패·Interactive Cancel·같은 값 편집은 기록을
// 남기지 않아 빈 Transaction이 버려지고 redo 목록이 남는다.
TEST(Transaction_UnwrittenEditsAreWithdrawn) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "First");
        REQUIRE(fixture.SetLevel(objects, 2));
    }

    REQUIRE(history.Undo());
    REQUIRE(history.RedoCount() == 1);

    // 쓰기 실패: 편집은 Success(부분 실패 결과)이지만 기록은 철회된다.
    {
        TransactionScope scope(history, "Failed Write");
        LevelWrite write{fixture, 5, true};
        auto edited = EditObjects(fixture.registry, fixture.access,
                                  {objects, items, EditOrigin::User}, &WriteLevel, &write);
        REQUIRE(edited);
        CHECK(edited.Value().failed == 1);
        CHECK(history.BoxCount() == 0);
    }

    CHECK(history.RedoCount() == 1 && history.UndoCount() == 0);

    // BeforeEdit 실패.
    fixture.Get(objects[0])->rejectBefore = ErrorCode::Unsupported;
    {
        TransactionScope scope(history, "Rejected");
        CHECK(ErrorOf(fixture.SetLevel(objects, 6)) == ErrorCode::Unsupported);
    }

    fixture.Get(objects[0])->rejectBefore = ErrorCode::None;
    CHECK(history.RedoCount() == 1);

    // Interactive Cancel.
    {
        TransactionScope scope(history, "Canceled Drag");
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        LevelWrite write{fixture, 8};
        REQUIRE(edit.Update(&WriteLevel, &write));
        REQUIRE(edit.Cancel());
    }

    CHECK(fixture.Level(objects[0]) == 1);
    CHECK(history.RedoCount() == 1);

    // 같은 값은 편집에서 빠진다(Before가 없다).
    {
        TransactionScope scope(history, "Same Value");
        REQUIRE(fixture.SetLevel(objects, 1));
    }

    CHECK(history.RedoCount() == 1 && history.UndoCount() == 0);
    REQUIRE(history.Redo());
    CHECK(fixture.Level(objects[0]) == 2);
}

namespace {

struct InnerEdit {
    Fixture* fixture = nullptr;
    ObjectHandle object{};
    bool done = false;
};

void EditOtherInsideBefore(void* user) noexcept {
    auto& inner = *static_cast<InnerEdit*>(user);
    const ObjectHandle objects[] = {inner.object};
    inner.done = static_cast<bool>(inner.fixture->SetLevel(objects, 40));
}

} // namespace

// 재진입 편집(관찰자 안의 편집)은 일련번호로 짝이 갈려 둘 다 기록되고 undo 하나가 둘 다 되돌린다.
// 같은 목록의 다른 관찰자도 통지를 받는다(공존).
TEST(Transaction_ReentrantEditsPairBySerial) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    CountingObserver dirty;
    REQUIRE(fixture.editing.Observers().Add(dirty));
    auto a = fixture.Make(1);
    auto b = fixture.Make(2);
    const ObjectHandle outer[] = {a.Handle()};
    InnerEdit inner{&fixture, b.Handle()};
    dirty.onBefore = &EditOtherInsideBefore;
    dirty.user = &inner;
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Outer");
        REQUIRE(fixture.SetLevel(outer, 10));
    }

    CHECK(inner.done);
    CHECK(fixture.Level(a.Handle()) == 10 && fixture.Level(b.Handle()) == 40);
    CHECK(dirty.before == 2 && dirty.after == 2);
    CHECK(history.UndoCount() == 1 && history.BoxCount() == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.Level(a.Handle()) == 1 && fixture.Level(b.Handle()) == 2);
    fixture.editing.Observers().Remove(dirty);
}

// 중첩: 안쪽 End는 닫지 않는다, 안쪽 Cancel 뒤 바깥 범위 소멸은 아무것도 하지 않는다, 모르는 id의
// End는 InvalidArgument, 토큰을 끝내지 않고 소멸하면 End한다.
TEST(Transaction_NestingIdsAndTokens) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(1);
    const ObjectHandle objects[] = {a.Handle()};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope outer(history, "Outer");
        {
            TransactionScope inner(history, "Inner");
            CHECK(inner.Id() == outer.Id());
            REQUIRE(fixture.SetLevel(objects, 2));
        }

        CHECK(history.IsOpen());
        REQUIRE(fixture.SetLevel(objects, 3));
    }

    CHECK(!history.IsOpen() && history.UndoCount() == 1);
    CHECK(ErrorOf(history.End(9999)) == ErrorCode::InvalidArgument);

    {
        TransactionScope outer(history, "Outer Canceled");
        {
            TransactionScope inner(history, "Inner Cancel");
            REQUIRE(fixture.SetLevel(objects, 5));
            REQUIRE(inner.Cancel());
            CHECK(!inner.IsOpen());
        }

        CHECK(!history.IsOpen());
        CHECK(fixture.Level(objects[0]) == 3);
    }

    CHECK(history.UndoCount() == 1);

    {
        auto token = history.BeginToken("Dropped Token");
        REQUIRE(token);
        REQUIRE(fixture.SetLevel(objects, 4));
    }

    CHECK(!history.IsOpen() && history.UndoCount() == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.Level(objects[0]) == 3);
}

// 취소: Cancel이 확정 기록을 되돌리고 떼어 둔 redo를 되살린다(UE와 다른 점). drag 중 Cancel은
// Busy이고 Transaction이 남는다. 기록 없는 Cancel은 적용하지 않는다.
TEST(Transaction_CancelRestoresValuesAndRedo) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Kept");
        REQUIRE(fixture.SetLevel(objects, 2));
    }

    REQUIRE(history.Undo());
    {
        TransactionScope scope(history, "Canceled");
        REQUIRE(fixture.SetLevel(objects, 6));
        CHECK(history.RedoCount() == 0);
        auto canceled = scope.Cancel();
        REQUIRE(canceled);
        CHECK(canceled.Value().objects.written == 1);
    }

    CHECK(fixture.Level(objects[0]) == 1);
    CHECK(history.RedoCount() == 1 && history.UndoCount() == 0);

    auto token = history.BeginToken("Drag");
    REQUIRE(token);
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        LevelWrite write{fixture, 4};
        REQUIRE(edit.Update(&WriteLevel, &write));
        CHECK(ErrorOf(token.Value().Cancel()) == ErrorCode::Busy);
        CHECK(history.IsOpen() && token.Value().IsOpen());
        CHECK(ErrorOf(history.Undo()) == ErrorCode::Busy);
        REQUIRE(edit.Cancel());
    }

    auto empty = token.Value().Cancel();
    REQUIRE(empty);
    CHECK(empty.Value().objects.written == 0);
    CHECK(!history.IsOpen() && history.RedoCount() == 1);
}

namespace {

struct ReentryProbe {
    TransactionHistory* history = nullptr;
    bool armed = false;
    uint32 calls = 0;
    ErrorCode reset = ErrorCode::None;
    ErrorCode undo = ErrorCode::None;
    ErrorCode begin = ErrorCode::None;
};

void ReenterHistory(void* user) noexcept {
    auto& probe = *static_cast<ReentryProbe*>(user);
    if (!probe.armed) {
        return;
    }

    ++probe.calls;
    probe.reset = ErrorOf(probe.history->Reset());
    probe.undo = ErrorOf(probe.history->Undo());
    probe.begin = ErrorOf(probe.history->Begin("Inside"));
}

} // namespace

// 적용: 새 Transaction이 redo를 지운다, 적용 중 패키지 추적기 콜백(Docs/Design/RocksStrata/
// 19-EditDocuments.ko.md 19.3절 적용 1단계 — 패키지마다 SetDirty) 안의 Reset·Undo·Begin은 Busy,
// Discard된 객체가 있는 undo가 나머지를 되돌리고 그 대상은 다음 방향에서 건너뛴다(교환 상태).
TEST(Transaction_ApplyRulesAndTrackerReentry) {
    SystemAllocator allocator;
    package_tracker_test::TestPackageTracker tracker;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(1);
    auto b = fixture.Make(2);
    const ObjectHandle objects[] = {a.Handle(), b.Handle()};
    TransactionHistory& history = fixture.History();
    const AssetId packages[] = {package_tracker_test::TestPackageId(1),
                                package_tracker_test::TestPackageId(2)};
    REQUIRE(tracker.Open(packages[0]) && tracker.Open(packages[1]));
    REQUIRE(tracker.Assign(objects[0], packages[0]) && tracker.Assign(objects[1], packages[1]));
    ReentryProbe probe{&history};
    tracker.onSetDirty = &ReenterHistory;
    tracker.user = &probe;
    history.SetPackageTracker(&tracker);
    {
        TransactionScope scope(history, "Both");
        REQUIRE(fixture.SetLevel(objects, 5));
    }

    CHECK(tracker.Dirty(packages[0]) && tracker.Dirty(packages[1]));
    probe.armed = true;
    REQUIRE(history.Undo());
    probe.armed = false;
    CHECK(!tracker.Dirty(packages[0]) && !tracker.Dirty(packages[1]));
    CHECK(probe.calls == 2);
    CHECK(probe.reset == ErrorCode::Busy && probe.undo == ErrorCode::Busy &&
          probe.begin == ErrorCode::Busy);
    CHECK(history.RedoCount() == 1);
    {
        TransactionScope scope(history, "Replaces Redo");
        REQUIRE(fixture.SetLevel(objects, 8));
    }

    // 되돌린 "Both"는 새 Transaction이 redo 목록째 지웠다.
    CHECK(history.RedoCount() == 0 && history.UndoCount() == 1);
    REQUIRE(fixture.registry.Discard(fixture.access, objects[1]));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.written == 1 && undone.Value().objects.failed == 1);
    CHECK(fixture.Level(objects[0]) == 1);
    // 되쓰지 못한 대상은 redo 방향이 맞지 않아 건너뛴다(실패로 세지 않는다).
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().objects.written == 1 && redone.Value().objects.failed == 0);
    CHECK(redone.Value().skipped == 1);
    CHECK(fixture.Level(objects[0]) == 8);
    history.SetPackageTracker(nullptr);
}

// 강한 참조 필드(partner)는 참조 기록으로 담긴다(17.11절 ST4c3b): 참조만 바꾼 Transaction도
// 남고, 편집으로 끊긴 대상은 기록부가 고정해 GC가 회수하지 않으므로 undo가 그 대상을 되쓴다. 받지
// 않는 모양의 기록 불완전은 TransactionStepTests가 본다.
TEST(Transaction_ReferenceFieldsAreRecordedAndPinned) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(1);
    auto other = fixture.Make(0);
    const ObjectHandle objects[] = {a.Handle()};
    const ObjectHandle target = other.Handle();
    FieldValue partner(allocator);
    partner.kind = ValueKind::ObjectReference;
    partner.reference = target;
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Partner Only");
        REQUIRE(EditField(fixture.registry, fixture.access, objects, fixture.partnerPath.View(),
                          partner, EditChangeKind::Committed, EditOrigin::User));
    }

    CHECK(history.UndoCount() == 1 && history.BoxCount() == 1);
    // 대상의 root를 놓아도 partner가 쥔다. 편집으로 끊으면 기록부 고정만 남는다.
    other = RootRef<EditTarget>();
    partner.reference = ObjectHandle{};
    {
        TransactionScope scope(history, "Level And Partner");
        REQUIRE(fixture.SetLevel(objects, 4));
        REQUIRE(EditField(fixture.registry, fixture.access, objects, fixture.partnerPath.View(),
                          partner, EditChangeKind::Committed, EditOrigin::User));
    }

    REQUIRE(history.UndoCount() == 2);
    REQUIRE(fixture.registry.Collect(fixture.access));
    CHECK(fixture.Get(target) != nullptr);
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(!undone.Value().incomplete && undone.Value().objects.written == 1);
    CHECK(fixture.Level(objects[0]) == 1);
    CHECK(fixture.Get(objects[0])->partner.Handle() == target);
    REQUIRE(history.Undo());
    CHECK(fixture.Get(objects[0])->partner.Handle().IsNull());
    // 두 기록이 모두 redo 쪽에서 대상을 쥔다 — 다시 회수해도 redo가 된다.
    REQUIRE(fixture.registry.Collect(fixture.access));
    REQUIRE(history.Redo());
    CHECK(fixture.Get(objects[0])->partner.Handle() == target);
    REQUIRE(history.Redo());
    CHECK(fixture.Get(objects[0])->partner.Handle().IsNull() && fixture.Level(objects[0]) == 4);
}

// 예산·장벽: Transaction 수 상한에서 가장 오래된 것부터 버리고 장벽 위치를 보정한다. 상자 수 상한도
// 같다. Reset이 장벽을 비운다.
TEST(Transaction_BudgetAndBarriers) {
    SystemAllocator allocator;
    TransactionLimits limits;
    limits.maxTransactions = 2;
    limits.maxBoxes = 3;
    Fixture fixture(allocator, limits);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(0);
    const ObjectHandle objects[] = {a.Handle()};
    TransactionHistory& history = fixture.History();
    for (int64 value = 1; value <= 3; ++value) {
        TransactionScope scope(history, "Step");
        REQUIRE(fixture.SetLevel(objects, value));
    }

    CHECK(history.UndoCount() == 2);
    REQUIRE(history.PushUndoBarrier());
    CHECK(history.CanUndo().error == ErrorCode::Unsupported);
    {
        TransactionScope scope(history, "After Barrier");
        REQUIRE(fixture.SetLevel(objects, 4));
    }

    // 가장 오래된 것을 버려 장벽이 2 → 1로 내려간다: undo 하나만 된다.
    CHECK(history.UndoCount() == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.Level(objects[0]) == 3);
    CHECK(history.CanUndo().error == ErrorCode::Unsupported);
    REQUIRE(history.PopUndoBarrier());
    CHECK(ErrorOf(history.PopUndoBarrier()) == ErrorCode::InvalidArgument);
    REQUIRE(history.PushUndoBarrier());
    REQUIRE(history.Reset());
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 0);
    REQUIRE(history.Begin("Open"));
    CHECK(ErrorOf(history.Reset()) == ErrorCode::Busy);
    // 열린 동안의 장벽 변경은 닫힐 때 되살리는 장벽과 섞이므로 막는다.
    CHECK(ErrorOf(history.PushUndoBarrier()) == ErrorCode::Busy);
    REQUIRE(history.End(history.OpenId()));
    CHECK(ErrorOf(history.PopUndoBarrier()) == ErrorCode::InvalidArgument);

    // 상자 수 상한: 두 필드씩 두 Transaction이면 상자 4 > 3이라 새 Transaction이 가장 오래된 것을
    // 버린다.
    auto b = fixture.Make(0);
    const ObjectHandle both[] = {a.Handle(), b.Handle()};
    for (int64 value = 10; value <= 12; ++value) {
        TransactionScope scope(history, "Two Boxes");
        REQUIRE(fixture.SetLevel(both, value));
    }

    CHECK(history.UndoCount() == 2 && history.BoxCount() == 4);
}

namespace {

// UndoApplied 통지 안에서 기록부 비우기를 예약한다(발행 중이라 바로 비우지 못한다).
class ResetOnUndo final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind == TransactionEventKind::UndoApplied) {
            history->RequestReset();
            requestedDuringEvent = history->ResetRequested();
        }
    }

    TransactionHistory* history = nullptr;
    bool requestedDuringEvent = false;
};

} // namespace

// 비우기 예약(RequestReset): 쉬고 있으면 바로 비우고, 열린 Transaction 동안이면 Cancel·End로 쉬게
// 될 때, undo 통지 안이면 Undo가 끝날 때 비운다.
TEST(Transaction_RequestedResetWaitsForIdle) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(0);
    const ObjectHandle objects[] = {a.Handle()};
    TransactionHistory& history = fixture.History();
    const auto record = [&](int64 value) noexcept {
        TransactionScope scope(history, "Step");
        return static_cast<bool>(fixture.SetLevel(objects, value));
    };

    REQUIRE(record(1) && record(2));
    history.RequestReset();
    CHECK(history.UndoCount() == 0 && !history.ResetRequested());

    REQUIRE(record(3));
    REQUIRE(history.Begin("Open"));
    REQUIRE(fixture.SetLevel(objects, 4));
    history.RequestReset();
    CHECK(history.ResetRequested());
    REQUIRE(history.Cancel(history.OpenId()));
    CHECK(fixture.Level(objects[0]) == 3);
    CHECK(history.UndoCount() == 0 && !history.ResetRequested());

    REQUIRE(history.Begin("Open"));
    REQUIRE(fixture.SetLevel(objects, 5));
    history.RequestReset();
    REQUIRE(history.End(history.OpenId()));
    CHECK(history.UndoCount() == 0 && !history.ResetRequested());

    REQUIRE(record(6) && record(7));
    ResetOnUndo probe;
    probe.history = &history;
    REQUIRE(history.AddListener(probe));
    REQUIRE(history.Undo());
    history.RemoveListener(probe);
    CHECK(probe.requestedDuringEvent && !history.ResetRequested());
    CHECK(history.UndoCount() == 0 && history.RedoCount() == 0 && fixture.Level(objects[0]) == 6);
}

// 통지 순서: Started → Finalized → HistoryChanged, 빈 Transaction은 Canceled, undo는 UndoApplied →
// HistoryChanged, Cancel은 Canceled → HistoryChanged. 관찰자 목록이 Registry에서 떼이면 undo가
// NotReady다.
TEST(Transaction_EventsAndDetachedObservers) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    EventLog events;
    TransactionHistory& history = fixture.History();
    REQUIRE(history.AddListener(events));
    CHECK(ErrorOf(history.AddListener(events)) == ErrorCode::InvalidArgument);
    auto a = fixture.Make(1);
    const ObjectHandle objects[] = {a.Handle()};
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(fixture.SetLevel(objects, 2));
    }

    {
        TransactionScope scope(history, "Empty");
    }

    REQUIRE(history.Undo());
    {
        TransactionScope scope(history, "Cancel Me");
        REQUIRE(fixture.SetLevel(objects, 3));
        REQUIRE(scope.Cancel());
    }

    const TransactionEventKind expected[] = {
        TransactionEventKind::Started,        TransactionEventKind::Finalized,
        TransactionEventKind::HistoryChanged, TransactionEventKind::Started,
        TransactionEventKind::Canceled,       TransactionEventKind::UndoApplied,
        TransactionEventKind::HistoryChanged, TransactionEventKind::Started,
        TransactionEventKind::Canceled,       TransactionEventKind::HistoryChanged};
    REQUIRE(events.count == sizeof(expected) / sizeof(expected[0]));
    for (usize index = 0; index < events.count; ++index) {
        CHECK(events.kinds[index] == expected[index]);
    }

    history.RemoveListener(events);
    fixture.registry.SetEditObservers(nullptr);
    CHECK(ErrorOf(history.Redo()) == ErrorCode::NotReady);
    fixture.registry.SetEditObservers(&fixture.editing.Observers());
    REQUIRE(history.Redo());
    CHECK(fixture.Level(objects[0]) == 2);
}

namespace {

struct FailingOuter {
    Fixture* fixture = nullptr;
    ObjectHandle object{};
    bool done = false;
};

void EditSameFieldInsideBefore(void* user) noexcept {
    auto& inner = *static_cast<FailingOuter*>(user);
    const ObjectHandle objects[] = {inner.object};
    inner.done = static_cast<bool>(inner.fixture->SetLevel(objects, 30));
}

// 기록부 적용 중(OnUndoApplied) 기록부 연산은 Busy다.
class ApplyProbe final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch&) noexcept override {
        ++calls;
        reset = ErrorOf(history->Reset());
        undo = ErrorOf(history->Undo());
        begin = ErrorOf(history->Begin("Inside Apply"));
        cancel = ErrorOf(history->Cancel(1));
    }

    TransactionHistory* history = nullptr;
    uint32 calls = 0;
    ErrorCode reset = ErrorCode::None;
    ErrorCode undo = ErrorCode::None;
    ErrorCode begin = ErrorCode::None;
    ErrorCode cancel = ErrorCode::None;
};

} // namespace

// 재진입 편집이 같은 (객체, 필드)를 쓰고 바깥 편집이 그 객체를 쓰지 못해도(NotWritten) 기록이 남아
// undo가 편집 전 값으로 돌아간다(첫 기록은 바깥 편집의 잠정 기록 — 안쪽 편집이 확정한다).
TEST(Transaction_ReentrantSameFieldSurvivesOuterFailure) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    CountingObserver dirty;
    REQUIRE(fixture.editing.Observers().Add(dirty));
    auto a = fixture.Make(1);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    FailingOuter inner{&fixture, a.Handle()};
    dirty.onBefore = &EditSameFieldInsideBefore;
    dirty.user = &inner;
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Outer Fails");
        LevelWrite write{fixture, 9, true};
        auto edited = EditObjects(fixture.registry, fixture.access,
                                  {objects, items, EditOrigin::User}, &WriteLevel, &write);
        REQUIRE(edited);
        CHECK(edited.Value().failed == 1);
    }

    CHECK(inner.done);
    CHECK(fixture.Level(objects[0]) == 30);
    REQUIRE(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Level(objects[0]) == 1);
    fixture.editing.Observers().Remove(dirty);
}

// drag의 Update가 쓰고 Commit이 쓰지 못해도(NotWritten) Update가 쓴 기록은 확정된다.
TEST(Transaction_DragCommitFailureKeepsUpdateRecord) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(2);
    const ObjectHandle objects[] = {a.Handle()};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();
    auto token = history.BeginToken("Drag");
    REQUIRE(token);
    {
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        LevelWrite write{fixture, 5};
        REQUIRE(edit.Update(&WriteLevel, &write));
        write.fail = true;
        auto committed = edit.Commit(&WriteLevel, &write);
        REQUIRE(committed);
        CHECK(committed.Value().failed == 1);
    }

    REQUIRE(token.Value().End());
    CHECK(fixture.Level(objects[0]) == 5);
    REQUIRE(history.UndoCount() == 1);
    REQUIRE(history.Undo());
    CHECK(fixture.Level(objects[0]) == 2);
}

// 기록부 적용 중(다른 관찰자의 OnUndoApplied 안) Reset·Undo·Begin·Cancel은 Busy다.
TEST(Transaction_OperationsInsideApplyAreBusy) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    ApplyProbe probe;
    probe.history = &fixture.History();
    REQUIRE(fixture.editing.Observers().Add(probe));
    auto a = fixture.Make(1);
    const ObjectHandle objects[] = {a.Handle()};
    {
        TransactionScope scope(fixture.History(), "Edit");
        REQUIRE(fixture.SetLevel(objects, 2));
    }

    REQUIRE(fixture.History().Undo());
    CHECK(probe.calls == 1);
    CHECK(probe.reset == ErrorCode::Busy && probe.undo == ErrorCode::Busy &&
          probe.begin == ErrorCode::Busy && probe.cancel == ErrorCode::Busy);
    CHECK(fixture.Level(objects[0]) == 1 && fixture.History().RedoCount() == 1);
    fixture.editing.Observers().Remove(probe);
}

// 예산으로 떼어 둔 Transaction과 장벽은 빈 End·Cancel 뒤 되살아난다.
TEST(Transaction_EvictionIsRestoredByEmptyClose) {
    SystemAllocator allocator;
    TransactionLimits limits;
    limits.maxTransactions = 2;
    Fixture fixture(allocator, limits);
    REQUIRE(fixture.Start());
    auto a = fixture.Make(0);
    const ObjectHandle objects[] = {a.Handle()};
    TransactionHistory& history = fixture.History();
    for (int64 value = 1; value <= 2; ++value) {
        TransactionScope scope(history, "Step");
        REQUIRE(fixture.SetLevel(objects, value));
    }

    REQUIRE(history.PushUndoBarrier());
    {
        // 열면 가장 오래된 것을 떼어 두고 장벽을 내린다. 비어 닫히면 둘 다 되돌린다.
        TransactionScope scope(history, "Empty");
        CHECK(history.UndoCount() == 1);
    }

    CHECK(history.UndoCount() == 2);
    CHECK(history.CanUndo().error == ErrorCode::Unsupported);
    {
        TransactionScope scope(history, "Canceled");
        REQUIRE(fixture.SetLevel(objects, 9));
        REQUIRE(scope.Cancel());
    }

    CHECK(history.UndoCount() == 2 && fixture.Level(objects[0]) == 2);
    CHECK(history.CanUndo().error == ErrorCode::Unsupported);
    REQUIRE(history.PopUndoBarrier());
    REQUIRE(history.Undo());
    REQUIRE(history.Undo());
    CHECK(fixture.Level(objects[0]) == 0);
}

} // namespace transaction_history_tests_file
