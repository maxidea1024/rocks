#include <ReflectionTestFixtures/EditFixture.generated.h>

#include <Base/Compiler.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/StructuralStep.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

#include "PackageTrackerTestSupport.h"

// 기록부 패키지 dirty 시험이다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.3절·19.10절
// ST4e1): 시험 추적기로 편집 → undo 깨끗, 저장 fence(편집 → 저장 → undo dirty → redo 깨끗), 묶음의
// 여러 패키지, 일부 되쓰기·구조 단계 실패 → dirty, 쓰기 전 실패 되돌림, 끌기 취소·빈 End·빈 Cancel
// 뒤 깨끗, 기록 없는 편집 dirty, 선택(내용 아닌) 단계는 기록 없음, 추적기 없음·패키지 밖 객체,
// 통지의 패키지 목록과 문서 revision 거르기(ConcernsPackages). World 구조 기록의 패키지(끊긴 참조
// owner·여러 Level)는 StructuralEditTests가 본다.
namespace package_dirty_tests_file {

using namespace rocks;
using namespace rocks::editor;
using EditTarget = reflection_fixture::EditTarget;
using EditTargetChild = reflection_fixture::EditTargetChild;
using package_tracker_test::TestPackageId;
using package_tracker_test::TestPackageTracker;

namespace {

constexpr usize MaxObjects = 4;
constexpr usize MaxAnchors = 4;
constexpr usize MaxPackagesSeen = 8;

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 기준 객체를 넘기는 가짜 구조 단계다. Apply가 fail로 실패하고, AppendChanged가 changes를 알린다.
class AnchorStep final : public StructuralStep {
public:
    Result<void> CheckApply() const noexcept override {
        return Result<void>::Success();
    }

    Result<void> Apply(bool) noexcept override {
        return fail == ErrorCode::None ? Result<void>::Success() : Result<void>::Failure(fail);
    }

    usize AppendChanged(Array<ObjectHandle>&, Array<ObjectHandle>&) const noexcept override {
        return changes;
    }

    bool Covers(ObjectHandle) const noexcept override {
        return false;
    }

    // World 객체 handle을 쥐지 않는다(15장 15.13절 4 — 명시적 무동작).
    Result<bool> RemapObjects(const ObjectRemapTable&) noexcept override {
        return Result<bool>::Success(false);
    }

    usize BoxCount() const noexcept override {
        return 1;
    }

    void VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept override {
        for (usize index = 0; index < anchorCount; ++index) {
            visitor.Visit(anchors[index]);
        }
    }

    bool ChangesContent() const noexcept override {
        return content;
    }

    bool TouchesObjects() const noexcept override {
        return content;
    }

    ObjectHandle anchors[MaxAnchors] = {};
    usize anchorCount = 0;
    ErrorCode fail = ErrorCode::None;
    usize changes = 1;
    bool content = true;
};

struct Fixture {
    explicit Fixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registry(allocator_, types, {0x50444954, 1}),
          editing(allocator_, registry, registry.OwnerAccess()) {
    }

    ~Fixture() {
        editing.History().SetPackageTracker(nullptr);
    }

    // useTracker면 추적기를 건다.
    bool Start(bool useTracker = true) noexcept {
        if (!GeneratedType<EditTarget>::Register(types) ||
            !GeneratedType<EditTargetChild>::Register(types)) {
            return false;
        }

        auto lease = types.Acquire(TypeIdOf<EditTarget>());
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("level"), levelPath) ||
            !editing.Start()) {
            return false;
        }

        if (useTracker) {
            History().SetPackageTracker(&tracker);
        }

        return true;
    }

    // level 값의 객체를 만들어 package(0이 아니면)에 둔다.
    ObjectHandle Make(int32 level, AssetId package = {}) noexcept {
        if (count == MaxObjects) {
            return {};
        }

        auto created = registry.NewObject<EditTarget>(access, TypeIdOf<EditTarget>(), {}, {});
        if (!created) {
            return {};
        }

        const ObjectHandle handle = created.Value().Handle();
        roots[count++] = Move(created.Value());
        if (EditTarget* target = Get(handle)) {
            target->level = level;
        }

        if (!(package == AssetId{}) && !tracker.Assign(handle, package)) {
            return {};
        }

        return handle;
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

    // 기준 객체 anchors의 단계를 열린 Transaction에 기록한다(실패면 nullptr).
    AnchorStep* AddStep(Span<const ObjectHandle> anchors, bool content = true) noexcept {
        auto made = UniquePtr<AnchorStep>::TryMake(allocator);
        if (!made || anchors.Size() > MaxAnchors) {
            return nullptr;
        }

        AnchorStep* step = made.Value().Get();
        for (const ObjectHandle anchor : anchors) {
            step->anchors[step->anchorCount++] = anchor;
        }

        step->content = content;
        UniquePtr<StructuralStep> owned = Move(made.Value());
        return History().RecordStructural(owned) ? step : nullptr;
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    Allocator& allocator;
    // 추적기는 기록부보다 늦게 부서진다(선언 순서).
    TestPackageTracker tracker;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    RootRef<EditTarget> roots[MaxObjects];
    usize count = 0;
    // 기록부는 Registry보다 먼저 부서진다(선언 순서).
    RegistryEditing editing;
    PropertyPathBuffer levelPath;
};

// level을 value로 경로 쓰기한다(끌기 Update).
struct LevelWrite {
    Fixture& fixture;
    int64 value = 0;
};

EditWrite WriteLevel(void* user, ObjectHandle object, uint32) noexcept {
    auto& write = *static_cast<LevelWrite*>(user);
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

// 종류별 마지막 통지의 패키지 목록을 받는다.
class PackageLog final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        if (event.kind == TransactionEventKind::HistoryChanged ||
            event.kind == TransactionEventKind::Started) {
            return;
        }

        kind = event.kind;
        contentChanged = event.contentChanged;
        size = event.packages.Size() < MaxPackagesSeen ? event.packages.Size() : MaxPackagesSeen;
        for (usize index = 0; index < size; ++index) {
            packages[index] = event.packages[index];
        }
    }

    bool Has(AssetId package) const noexcept {
        for (usize index = 0; index < size; ++index) {
            if (packages[index] == package) {
                return true;
            }
        }

        return false;
    }

    TransactionEventKind kind = TransactionEventKind::HistoryChanged;
    bool contentChanged = false;
    AssetId packages[MaxPackagesSeen] = {};
    usize size = 0;
};

// 한 기록부를 나눠 쓰는 패키지 하나의 문서다(19.4절 AssetDocument의 revision 거르기 모양).
class PackageDocument final : public EditDocument {
public:
    PackageDocument(Allocator& allocator, RegistryEditing& editing, AssetId package) noexcept
        : EditDocument(allocator, editing), package_(package) {
    }

    ~PackageDocument() override {
        Stop();
    }

    bool Contains(ObjectHandle) const noexcept override {
        return false;
    }

    EditScope TargetScope(ObjectHandle) const noexcept override {
        return EditScope::Instance;
    }

    bool ConcernsPackages(Span<const AssetId> packages) const noexcept override {
        if (packages.IsEmpty()) {
            return true;
        }

        for (const AssetId& package : packages) {
            if (package == package_) {
                return true;
            }
        }

        return false;
    }

private:
    AssetId package_;
};

} // namespace

// 편집 → dirty, undo → 깨끗, redo → dirty. 편집 → 저장 → undo는 dirty(디스크와 다르다) → redo는
// 깨끗(저장한 상태). 기록 때 이미 dirty였으면 undo 뒤에도 dirty다.
TEST(PackageDirty_UndoRedoAndSaveFence) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId hero = TestPackageId(1);
    REQUIRE(fixture.tracker.Open(hero));
    const ObjectHandle objects[] = {fixture.Make(1, hero)};
    REQUIRE(!objects[0].IsNull());
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Edit");
        REQUIRE(fixture.SetLevel(objects, 2));
    }

    CHECK(fixture.tracker.Dirty(hero));
    REQUIRE(history.Undo());
    CHECK(!fixture.tracker.Dirty(hero) && fixture.Level(objects[0]) == 1);
    REQUIRE(history.Redo());
    CHECK(fixture.tracker.Dirty(hero) && fixture.Level(objects[0]) == 2);

    fixture.tracker.Save(hero);
    REQUIRE(history.Undo());
    CHECK(fixture.tracker.Dirty(hero));
    REQUIRE(history.Redo());
    CHECK(!fixture.tracker.Dirty(hero));
    // 저장 앞뒤를 여러 번 오간다(기록은 반대 방향 값을 갖는다).
    REQUIRE(history.Undo());
    CHECK(fixture.tracker.Dirty(hero));
    REQUIRE(history.Redo());
    CHECK(!fixture.tracker.Dirty(hero));

    // 이미 dirty인 패키지의 편집은 undo 뒤에도 dirty다.
    {
        TransactionScope scope(history, "Second");
        REQUIRE(fixture.SetLevel(objects, 3));
    }

    {
        TransactionScope scope(history, "Third");
        REQUIRE(fixture.SetLevel(objects, 4));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.tracker.Dirty(hero) && fixture.Level(objects[0]) == 3);
    REQUIRE(history.Undo());
    CHECK(!fixture.tracker.Dirty(hero) && fixture.Level(objects[0]) == 2);
}

// 한 묶음의 여러 패키지: 패키지마다 첫 기록만 남기고(같은 패키지의 두 객체) 각자 기록 때 dirty로
// 돌아간다. 적용 통지와 Finalized(40-PeerRequests 40.19절 2)의 packages는 Transaction의 패키지 기록
// 전체다.
TEST(PackageDirty_MultiplePackagesInOneBatch) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId clean = TestPackageId(1);
    const AssetId dirty = TestPackageId(2);
    REQUIRE(fixture.tracker.Open(clean) && fixture.tracker.Open(dirty));
    fixture.tracker.SetDirty(dirty, true);
    const ObjectHandle objects[] = {fixture.Make(1, clean), fixture.Make(2, clean),
                                    fixture.Make(3, dirty), fixture.Make(4)};
    TransactionHistory& history = fixture.History();
    PackageLog log;
    REQUIRE(history.AddListener(log));
    {
        TransactionScope scope(history, "All");
        REQUIRE(fixture.SetLevel(objects, 9));
    }

    CHECK(log.kind == TransactionEventKind::Finalized && log.size == 2 && !log.contentChanged);
    CHECK(log.Has(clean) && log.Has(dirty));
    CHECK(fixture.tracker.Dirty(clean) && fixture.tracker.Dirty(dirty));
    REQUIRE(history.Undo());
    CHECK(!fixture.tracker.Dirty(clean) && fixture.tracker.Dirty(dirty));
    CHECK(log.kind == TransactionEventKind::UndoApplied && log.size == 2);
    CHECK(log.Has(clean) && log.Has(dirty));
    REQUIRE(history.Redo());
    CHECK(fixture.tracker.Dirty(clean) && fixture.tracker.Dirty(dirty));
    // 값 적용은 문서 revision을 통지로 올리지 않는다(관찰자가 Contains로 센다).
    CHECK(log.kind == TransactionEventKind::RedoApplied && !log.contentChanged);
    history.RemoveListener(log);
}

// 일부 되쓰기 실패: Discard된 객체의 패키지는 undo 뒤에도 dirty다(적용 3단계 — 보수적). 되쓴
// 패키지는 기록 때 값(깨끗)이다.
TEST(PackageDirty_PartialRewriteFailureStaysDirty) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId kept = TestPackageId(1);
    const AssetId lost = TestPackageId(2);
    REQUIRE(fixture.tracker.Open(kept) && fixture.tracker.Open(lost));
    const ObjectHandle objects[] = {fixture.Make(1, kept), fixture.Make(2, lost)};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Both");
        REQUIRE(fixture.SetLevel(objects, 5));
    }

    REQUIRE(fixture.registry.Discard(fixture.access, objects[1]));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().objects.written == 1 && undone.Value().objects.failed == 1);
    CHECK(!fixture.tracker.Dirty(kept) && fixture.tracker.Dirty(lost));
}

// 구조 단계: 기록 때 기준 객체의 패키지를 기록하고 dirty로 둔다(내용 단계만). 되쓴 뒤 실패한 단계의
// 패키지는 dirty다. 바꾼 것 없이 실패한 첫 단계(쓰기 전 실패)는 fence를 되돌린다 — 패키지 상태와
// 기록이 그대로라 다음 undo가 같은 결과를 낸다. 선택 단계(내용 아님)는 패키지를 기록하지 않는다.
TEST(PackageDirty_StructuralStepsAndFailures) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId first = TestPackageId(1);
    const AssetId second = TestPackageId(2);
    REQUIRE(fixture.tracker.Open(first) && fixture.tracker.Open(second));
    const ObjectHandle anchors[] = {fixture.Make(0, first), fixture.Make(0, second),
                                    fixture.Make(0, first)};
    TransactionHistory& history = fixture.History();
    PackageLog log;
    REQUIRE(history.AddListener(log));
    AnchorStep* step = nullptr;
    {
        TransactionScope scope(history, "Structure");
        step = fixture.AddStep(anchors);
        REQUIRE(step != nullptr);
        CHECK(log.kind == TransactionEventKind::StepRecorded && log.size == 2);
    }

    CHECK(fixture.tracker.Dirty(first) && fixture.tracker.Dirty(second));
    REQUIRE(history.Undo());
    CHECK(!fixture.tracker.Dirty(first) && !fixture.tracker.Dirty(second));
    REQUIRE(history.Redo());
    CHECK(fixture.tracker.Dirty(first) && fixture.tracker.Dirty(second));

    // 쓰기 전 실패: Undo가 Failure이고 dirty·기록은 그대로다.
    step->fail = ErrorCode::InvalidArgument;
    step->changes = 0;
    fixture.tracker.SetDirty(second, false);
    CHECK(ErrorOf(history.Undo()) == ErrorCode::InvalidArgument);
    CHECK(fixture.tracker.Dirty(first) && !fixture.tracker.Dirty(second));
    step->fail = ErrorCode::None;
    step->changes = 1;
    REQUIRE(history.Undo());
    CHECK(!fixture.tracker.Dirty(first) && !fixture.tracker.Dirty(second));

    // 바꾼 뒤 실패: 기준 객체의 패키지는 dirty다.
    step->fail = ErrorCode::InvalidArgument;
    auto redone = history.Redo();
    REQUIRE(redone);
    CHECK(redone.Value().structuralFailed == 1);
    CHECK(fixture.tracker.Dirty(first) && fixture.tracker.Dirty(second));
    step->fail = ErrorCode::None;
    history.RemoveListener(log);

    // 선택 단계는 패키지를 기록하지 않는다(기록 뒤에도 깨끗).
    REQUIRE(history.Reset());
    fixture.tracker.SetDirty(first, false);
    fixture.tracker.SetDirty(second, false);
    const uint32 calls = fixture.tracker.setDirtyCalls;
    {
        TransactionScope scope(history, "Select");
        REQUIRE(fixture.AddStep(anchors, false) != nullptr);
    }

    CHECK(!fixture.tracker.Dirty(first) && !fixture.tracker.Dirty(second));
    REQUIRE(history.Undo());
    CHECK(fixture.tracker.setDirtyCalls == calls);
}

// 빈 Transaction: 끌기 Cancel 뒤의 End와 확정 기록 없는 Cancel은 패키지를 기록 때 dirty로
// 되돌린다(이미 dirty였던 패키지는 dirty). 기록이 있는 Cancel은 적용 fence로 기록 때 값이 된다.
TEST(PackageDirty_EmptyTransactionsRestore) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId clean = TestPackageId(1);
    const AssetId dirty = TestPackageId(2);
    REQUIRE(fixture.tracker.Open(clean) && fixture.tracker.Open(dirty));
    fixture.tracker.SetDirty(dirty, true);
    const ObjectHandle objects[] = {fixture.Make(1, clean), fixture.Make(2, dirty)};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();

    for (uint32 mode = 0; mode < 2; ++mode) {
        auto token = history.BeginToken("Drag");
        REQUIRE(token);
        {
            auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                                {objects, items, EditOrigin::User});
            REQUIRE(begun);
            InteractiveEdit edit = Move(begun.Value());
            LevelWrite write{fixture, 7};
            REQUIRE(edit.Update(&WriteLevel, &write));
            CHECK(fixture.tracker.Dirty(clean));
            REQUIRE(edit.Cancel());
        }

        if (mode == 0) {
            REQUIRE(token.Value().End());
        } else {
            auto canceled = token.Value().Cancel();
            REQUIRE(canceled);
            CHECK(canceled.Value().objects.written == 0);
        }

        CHECK(!fixture.tracker.Dirty(clean) && fixture.tracker.Dirty(dirty));
        CHECK(history.UndoCount() == 0 && fixture.Level(objects[0]) == 1);
    }

    {
        TransactionScope scope(history, "Canceled");
        REQUIRE(fixture.SetLevel(objects, 6));
        CHECK(fixture.tracker.Dirty(clean));
        auto canceled = scope.Cancel();
        REQUIRE(canceled);
        CHECK(canceled.Value().objects.written == 2);
    }

    CHECK(!fixture.tracker.Dirty(clean) && fixture.tracker.Dirty(dirty));
}

// 기록 없는 편집(열린 Transaction 없음)은 기록 없이 dirty만 켠다. 그 뒤 기록한 편집의 undo는 기록
// 때 dirty(참)로 돌아간다.
TEST(PackageDirty_UnrecordedEditMarksDirty) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId hero = TestPackageId(1);
    REQUIRE(fixture.tracker.Open(hero));
    const ObjectHandle objects[] = {fixture.Make(1, hero)};
    TransactionHistory& history = fixture.History();
    REQUIRE(fixture.SetLevel(objects, 2));
    CHECK(fixture.tracker.Dirty(hero) && history.UndoCount() == 0);
    {
        TransactionScope scope(history, "Recorded");
        REQUIRE(fixture.SetLevel(objects, 3));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.tracker.Dirty(hero) && fixture.Level(objects[0]) == 2);

    // 기록 없는 구조 변경의 표시: MarkPackages가 dirty로 두고 NoteUnrecorded 통지에 싣는다.
    fixture.tracker.SetDirty(hero, false);
    PackageLog log;
    REQUIRE(history.AddListener(log));
    history.MarkPackages(objects);
    history.NoteUnrecorded();
    CHECK(fixture.tracker.Dirty(hero));
    CHECK(log.kind == TransactionEventKind::Unrecorded && log.size == 1 && log.Has(hero));
    // 패키지를 모으지 않은 NoteUnrecorded는 "모름"(빈 목록)이다.
    history.NoteUnrecorded();
    CHECK(log.kind == TransactionEventKind::Unrecorded && log.size == 0);
    history.RemoveListener(log);
}

// 기록한 뒤 저장한 패키지를 기록 없이 바꾸면, 앞의 기록을 되돌리거나 다시 실행해도 dirty다(그
// 변경이 디스크에 없다). 다른 패키지의 기록은 그대로이고, 저장하면 다시 fence를 따른다.
TEST(PackageDirty_UnrecordedAfterRecordStaysDirty) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId hero = TestPackageId(1);
    const AssetId other = TestPackageId(2);
    REQUIRE(fixture.tracker.Open(hero) && fixture.tracker.Open(other));
    const ObjectHandle objects[] = {fixture.Make(1, hero)};
    const ObjectHandle others[] = {fixture.Make(1, other)};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Hero");
        REQUIRE(fixture.SetLevel(objects, 2));
    }

    {
        TransactionScope scope(history, "Other");
        REQUIRE(fixture.SetLevel(others, 2));
    }

    {
        auto scope = history.BeginUnrecorded();
        REQUIRE(scope);
        REQUIRE(fixture.SetLevel(objects, 5));
    }

    REQUIRE(history.Undo());
    CHECK(!fixture.tracker.Dirty(other));
    REQUIRE(history.Undo());
    CHECK(fixture.tracker.Dirty(hero));
    REQUIRE(history.Redo());
    CHECK(fixture.tracker.Dirty(hero));

    fixture.tracker.Save(hero);
    REQUIRE(history.Undo());
    CHECK(fixture.tracker.Dirty(hero));
    REQUIRE(history.Redo());
    CHECK(!fixture.tracker.Dirty(hero));

    // 구조 변경의 표시(MarkPackages)도 같다.
    history.MarkPackages(objects);
    REQUIRE(history.Undo());
    CHECK(fixture.tracker.Dirty(hero));
}

// 열린 Transaction 안의 기록 밖 변경(MarkPackages)은 마커를 남긴다: 확정 기록 없이 버려도 dirty를
// 되돌리지 않고, 확정 기록이 있으면 undo 뒤에도 dirty다(되돌리지 못한 변경이 남는다).
TEST(PackageDirty_OutsideChangeKeepsDirty) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId hero = TestPackageId(1);
    REQUIRE(fixture.tracker.Open(hero));
    const ObjectHandle objects[] = {fixture.Make(1, hero)};
    const EditItem items[] = {{fixture.levelPath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();
    {
        auto token = history.BeginToken("Drag Then Outside");
        REQUIRE(token);
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        LevelWrite write{fixture, 7};
        REQUIRE(edit.Update(&WriteLevel, &write));
        REQUIRE(edit.Cancel());
        history.MarkPackages(objects);
        REQUIRE(token.Value().End());
    }

    CHECK(fixture.tracker.Dirty(hero) && history.UndoCount() == 0);
    fixture.tracker.Save(hero);
    {
        TransactionScope scope(history, "Recorded Then Outside");
        REQUIRE(fixture.SetLevel(objects, 3));
        history.MarkPackages(objects);
    }

    REQUIRE(history.Undo());
    CHECK(fixture.tracker.Dirty(hero) && fixture.Level(objects[0]) == 1);
}

// 기록 경로의 추적기 콜백(RecordBefore의 SetDirty) 안의 기록부 연산은 Busy다 — 진입점이 연
// Transaction을 콜백이 닫지 못한다.
TEST(PackageDirty_TrackerReentryWhileRecording) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId hero = TestPackageId(1);
    REQUIRE(fixture.tracker.Open(hero));
    const ObjectHandle objects[] = {fixture.Make(1, hero)};
    TransactionHistory& history = fixture.History();
    struct Probe {
        TransactionHistory* history = nullptr;
        bool armed = false;
        uint32 calls = 0;
        ErrorCode end = ErrorCode::None;
        ErrorCode begin = ErrorCode::None;
        ErrorCode reset = ErrorCode::None;
        ErrorCode undo = ErrorCode::None;
        ErrorCode entry = ErrorCode::None;
    } probe{&history};
    fixture.tracker.user = &probe;
    fixture.tracker.onSetDirty = [](void* user) noexcept {
        auto& state = *static_cast<Probe*>(user);
        if (!state.armed) {
            return;
        }

        ++state.calls;
        state.end = ErrorOf(state.history->End(state.history->OpenId()));
        state.begin = ErrorOf(state.history->Begin("Inside"));
        state.reset = ErrorOf(state.history->Reset());
        state.undo = ErrorOf(state.history->Undo());
        state.entry = ErrorOf(state.history->CheckStructuralEntry());
    };
    {
        TransactionScope first(history, "First");
        REQUIRE(fixture.SetLevel(objects, 2));
    }

    {
        TransactionScope scope(history, "Reentry");
        probe.armed = true;
        REQUIRE(fixture.SetLevel(objects, 3));
        probe.armed = false;
        CHECK(history.IsOpen());
    }

    CHECK(probe.calls > 0);
    CHECK(probe.end == ErrorCode::Busy && probe.begin == ErrorCode::Busy &&
          probe.reset == ErrorCode::Busy && probe.undo == ErrorCode::Busy &&
          probe.entry == ErrorCode::Busy);
    CHECK(history.UndoCount() == 2);
}

// 기록하지 않는 변경을 한 쪽이 그 뒤 저장했는지를 저장 수로 안다.
TEST(PackageDirty_FindPackageState) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    REQUIRE(fixture.tracker.Open(TestPackageId(1)));
    const ObjectHandle inside = fixture.Make(1, TestPackageId(1));
    const ObjectHandle outside = fixture.Make(2);
    REQUIRE(!inside.IsNull() && !outside.IsNull());
    PackageDirtyState state;
    CHECK(fixture.History().FindPackageState(inside, state) && !state.dirty);
    const uint64 saves = state.saves;
    const ObjectHandle objects[] = {inside};
    fixture.History().MarkPackages(objects);
    CHECK(fixture.History().FindPackageState(inside, state) && state.dirty && state.saves == saves);
    fixture.tracker.Save(TestPackageId(1));
    CHECK(fixture.History().FindPackageState(inside, state) && !state.dirty && state.saves > saves);
    CHECK(!fixture.History().FindPackageState(outside, state));
    fixture.History().SetPackageTracker(nullptr);
    CHECK(!fixture.History().FindPackageState(inside, state));
}

// 추적기를 기록 뒤에 걸면 그 기록의 구조 단계 적용은 패키지 기록이 없어 기준 객체의 패키지를
// dirty로 둔다(적용 3단계 — 구조 단계 성공 경로도).
TEST(PackageDirty_LateTrackerMarksAnchors) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start(false));
    const AssetId level = TestPackageId(1);
    REQUIRE(fixture.tracker.Open(level));
    const ObjectHandle anchors[] = {fixture.Make(0, level)};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Before Tracker");
        REQUIRE(fixture.AddStep(anchors) != nullptr);
    }

    history.SetPackageTracker(&fixture.tracker);
    CHECK(!fixture.tracker.Dirty(level));
    auto undone = history.Undo();
    REQUIRE(undone);
    CHECK(undone.Value().structuralApplied == 1 && fixture.tracker.Dirty(level));
}

// 추적기가 없으면 기록·적용이 그대로 된다. 패키지 밖 객체(추적기가 모름)와 닫힌 패키지는 SetDirty를
// 부르지 않는다.
TEST(PackageDirty_NoTrackerAndUntrackedObjects) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start(false));
        const ObjectHandle objects[] = {fixture.Make(1, TestPackageId(1))};
        TransactionHistory& history = fixture.History();
        {
            TransactionScope scope(history, "Edit");
            REQUIRE(fixture.SetLevel(objects, 2));
        }

        REQUIRE(history.Undo());
        CHECK(fixture.Level(objects[0]) == 1 && fixture.tracker.setDirtyCalls == 0 &&
              fixture.tracker.packageOfCalls == 0);
    }

    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId closing = TestPackageId(2);
    REQUIRE(fixture.tracker.Open(closing));
    const ObjectHandle loose[] = {fixture.Make(1)};
    const ObjectHandle owned[] = {fixture.Make(1, closing)};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Loose");
        REQUIRE(fixture.SetLevel(loose, 2));
    }

    REQUIRE(history.Undo());
    CHECK(fixture.tracker.setDirtyCalls == 0 && fixture.tracker.packageOfCalls > 0);
    {
        TransactionScope scope(history, "Owned");
        REQUIRE(fixture.SetLevel(owned, 2));
    }

    const uint32 calls = fixture.tracker.setDirtyCalls;
    fixture.tracker.Close(closing);
    REQUIRE(history.Undo());
    CHECK(fixture.Level(owned[0]) == 1 && fixture.tracker.setDirtyCalls == calls);
}

// revision 거르기: 한 기록부를 나눠 쓰는 두 문서 중 통지의 패키지가 자기 것인 문서만 revision이
// 오른다(기록·적용 모두). 빈 목록(모름)은 둘 다 올린다.
TEST(PackageDirty_DocumentsFilterByPackage) {
    SystemAllocator allocator;
    Fixture fixture(allocator);
    REQUIRE(fixture.Start());
    const AssetId left = TestPackageId(1);
    const AssetId right = TestPackageId(2);
    REQUIRE(fixture.tracker.Open(left) && fixture.tracker.Open(right));
    const ObjectHandle anchors[] = {fixture.Make(0, left)};
    PackageDocument leftDocument(allocator, fixture.editing, left);
    PackageDocument rightDocument(allocator, fixture.editing, right);
    REQUIRE(leftDocument.Start() && rightDocument.Start());
    TransactionHistory& history = fixture.History();
    const uint64 leftStart = leftDocument.Revision();
    const uint64 rightStart = rightDocument.Revision();
    {
        TransactionScope scope(history, "Left Only");
        REQUIRE(fixture.AddStep(anchors) != nullptr);
    }

    CHECK(leftDocument.Revision() == leftStart + 1 && rightDocument.Revision() == rightStart);
    REQUIRE(history.Undo());
    CHECK(leftDocument.Revision() == leftStart + 2 && rightDocument.Revision() == rightStart);

    // 패키지를 모르는 기록 없는 변경은 모든 문서가 자기 것으로 본다.
    history.NoteUnrecorded();
    CHECK(leftDocument.Revision() == leftStart + 3 && rightDocument.Revision() == rightStart + 1);
}

} // namespace package_dirty_tests_file
