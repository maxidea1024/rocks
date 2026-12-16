#include <ReflectionTestFixtures/EditFixture.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/ObjectReplaceScope.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/DetachedPath.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 기록부 객체 교체 구간 시험이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 2 — RM1a):
// 열린 동안 기록부 진입이 Busy이고 비우기는 예약만 된다, 겹쳐 열기·쉬지 않을 때 열기 Busy, 닫을 때
// 예약된 비우기와 통지 한 번(변경이 없으면 통지 없음), 구간 안 남의 undo 적용이 문서 revision을
// 닫을 때까지 미룸.
namespace object_replace_scope_tests_file {

using namespace rocks;
using namespace rocks::editor;
using EditTarget = reflection_fixture::EditTarget;

namespace {

template <class T>
ErrorCode ErrorOf(const Result<T>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

struct Fixture {
    explicit Fixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registry(allocator_, types, {0x4F525353, 1}),
          editing(allocator_, registry, registry.OwnerAccess(), {}) {
    }

    bool Start() noexcept {
        if (!GeneratedType<EditTarget>::Register(types)) {
            return false;
        }

        auto lease = types.Acquire(TypeIdOf<EditTarget>());
        return lease && ParsePropertyPath(lease.Value(), StringView("level"), levelPath) &&
               editing.Start();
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

    // level을 기록하는 Transaction 하나를 남긴다.
    ErrorCode RecordLevel(ObjectHandle object, int64 value) noexcept {
        TransactionScope scope(History(), "Set Level");
        FieldValue field(allocator);
        field.kind = ValueKind::Int32;
        field.signedInteger = value;
        const ObjectHandle objects[] = {object};
        auto edited = EditField(registry, access, objects, levelPath.View(), field,
                                EditChangeKind::Committed, EditOrigin::User);
        return ErrorOf(edited);
    }

    TransactionHistory& History() noexcept {
        return editing.History();
    }

    static Guid LevelId() noexcept {
        for (const FieldSchema& field : GeneratedType<EditTarget>::Schema().fields) {
            if (StringView(field.name.Data(), field.name.Size()) == StringView("level")) {
                return field.id;
            }
        }

        return Guid{};
    }

    Allocator& allocator;
    TypeRegistry types;
    ObjectRegistry registry;
    ObjectAccessContext access = registry.OwnerAccess();
    // 기록부는 Registry보다 먼저 부서진다(선언 순서 — 상자가 ObjectAllocator를 쥔다).
    RegistryEditing editing;
    PropertyPathBuffer levelPath;
};

// 모든 객체를 담는 시험 문서다(Fixture의 RegistryEditing을 빌린다).
class ScopeDocument final : public EditDocument {
public:
    ScopeDocument(Allocator& allocator, RegistryEditing& editing) noexcept
        : EditDocument(allocator, editing) {
    }

    ~ScopeDocument() override {
        Stop();
    }

    bool Contains(ObjectHandle object) const noexcept override {
        return !object.IsNull();
    }

    EditScope TargetScope(ObjectHandle object) const noexcept override {
        (void)object;
        return EditScope::Instance;
    }
};

// 받은 HistoryChanged와 전체 통지 수를 센다.
class ReplaceEventCount final : public TransactionListener {
public:
    void OnTransactionEvent(const TransactionEvent& event) noexcept override {
        ++events;
        if (event.kind == TransactionEventKind::HistoryChanged) {
            ++historyChanged;
        }
    }

    usize events = 0;
    usize historyChanged = 0;
};

} // namespace

// 열린 동안: 진입 검사·Begin·Undo·Reset·장벽·DetachSelection이 Busy, 겹쳐 열기 Busy, 통지 없음,
// RequestReset은 예약만. 닫으면 예약된 비우기가 돌고 HistoryChanged가 한 번 나간다.
TEST(ObjectReplaceScope_BlocksHistoryWhileOpen) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        ScopeDocument document(allocator, fixture.editing);
        REQUIRE(document.Start());
        RootRef<EditTarget> target = fixture.Make(1);
        REQUIRE(target.Handle().IsNull() == false);
        REQUIRE(fixture.RecordLevel(target.Handle(), 2) == ErrorCode::None);
        TransactionHistory& history = fixture.History();
        REQUIRE(history.UndoCount() == 1);
        ReplaceEventCount count;
        REQUIRE(history.AddListener(count));
        {
            ObjectReplaceScope scope(history);
            REQUIRE(scope.IsOpen());
            CHECK(scope.Error() == ErrorCode::None);
            CHECK(history.IsReplacingObjects());
            CHECK(ErrorOf(history.CheckIdle()) == ErrorCode::Busy);
            CHECK(ErrorOf(history.CheckCommandEntry()) == ErrorCode::Busy);
            CHECK(ErrorOf(history.CheckStructuralEntry()) == ErrorCode::Busy);
            CHECK(ErrorOf(history.Begin("Blocked")) == ErrorCode::Busy);
            CHECK(ErrorOf(history.BeginToken("Blocked")) == ErrorCode::Busy);
            CHECK(history.CanUndo().error == ErrorCode::Busy);
            CHECK(ErrorOf(history.Undo()) == ErrorCode::Busy);
            CHECK(ErrorOf(history.Reset()) == ErrorCode::Busy);
            CHECK(ErrorOf(history.PushUndoBarrier()) == ErrorCode::Busy);
            CHECK(ErrorOf(history.PopUndoBarrier()) == ErrorCode::Busy);
            CHECK(ErrorOf(history.DetachSelection(document.Selection())) == ErrorCode::Busy);
            CHECK(ErrorOf(history.BeginObjectReplace()) == ErrorCode::Busy);
            ObjectReplaceScope nested(history);
            CHECK(!nested.IsOpen());
            CHECK(nested.Error() == ErrorCode::Busy);
            history.RequestReset();
            CHECK(history.ResetRequested());
            CHECK(history.UndoCount() == 1);
            CHECK(history.Depth() == 0);
            CHECK(count.events == 0);
        }

        CHECK(!history.IsReplacingObjects());
        CHECK(!history.ResetRequested());
        CHECK(history.UndoCount() == 0);
        CHECK(count.historyChanged == 1);
        CHECK(count.events == 1);
        CHECK(history.CheckIdle());
        history.RemoveListener(count);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 쉬지 않을 때(열린 Transaction) 열기는 Busy이고 아무것도 바꾸지 않는다. 아무것도 바뀌지 않은
// 구간은 닫을 때 통지하지 않는다.
TEST(ObjectReplaceScope_OpenNeedsIdleAndQuietClose) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        TransactionHistory& history = fixture.History();
        ReplaceEventCount count;
        REQUIRE(history.AddListener(count));
        auto open = history.Begin("Open");
        REQUIRE(open);
        {
            ObjectReplaceScope scope(history);
            CHECK(!scope.IsOpen());
            CHECK(scope.Error() == ErrorCode::Busy);
            CHECK(!history.IsReplacingObjects());
        }

        REQUIRE(history.End(open.Value()));
        const usize before = count.events;
        {
            ObjectReplaceScope scope(history);
            REQUIRE(scope.IsOpen());
        }

        CHECK(count.events == before);
        CHECK(!history.IsReplacingObjects());
        history.RemoveListener(count);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 구간 안의 남의 undo 적용(코어 ApplyUndo — Sparks R3의 참조 교체와 같은 통로)은 문서 revision을
// 바로 올리지 않고, 구간을 닫는 HistoryChanged에서 한 번 올린다. 기록부의 기록은 그대로다.
TEST(ObjectReplaceScope_DefersDocumentRevision) {
    SystemAllocator allocator;
    {
        Fixture fixture(allocator);
        REQUIRE(fixture.Start());
        ScopeDocument document(allocator, fixture.editing);
        REQUIRE(document.Start());
        RootRef<EditTarget> target = fixture.Make(4);
        const ObjectHandle handle = target.Handle();
        REQUIRE(!handle.IsNull());
        TransactionHistory& history = fixture.History();
        ReplaceEventCount count;
        REQUIRE(history.AddListener(count));

        const Guid levelField[] = {Fixture::LevelId()};
        REQUIRE(!(levelField[0] == Guid{}));
        DetachedValue box(fixture.registry.ObjectAllocator());
        REQUIRE(CaptureUndoValue(fixture.registry, fixture.access, handle, levelField[0], box));
        fixture.Get(handle)->level = 9;
        DetachedValue* const values[] = {&box};
        const UndoTarget write[] = {{handle, levelField, values, {}, {}}};

        const uint64 revision = document.Revision();
        {
            ObjectReplaceScope scope(history);
            REQUIRE(scope.IsOpen());
            REQUIRE(ApplyUndo(fixture.registry, fixture.access, write));
            CHECK(fixture.Get(handle)->level == 4);
            CHECK(document.Revision() == revision);
            CHECK(count.events == 0);
        }

        CHECK(document.Revision() == revision + 1);
        CHECK(count.historyChanged == 1);
        CHECK(history.UndoCount() == 0);

        // 구간 밖 적용은 바로 올린다.
        REQUIRE(ApplyUndo(fixture.registry, fixture.access, write));
        CHECK(document.Revision() == revision + 2);
        history.RemoveListener(count);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace object_replace_scope_tests_file
