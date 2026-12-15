#include <ReflectionTestFixtures/EditCompanionFixture.generated.h>

#include <Base/Compiler.h>
#include <Core/Memory/SystemAllocator.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorBackend/Transactions/TransactionScope.h>
#include <Object/EditObjects.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <Object/TypeRegistry.h>
#include <TestSupport/Test.h>

// 편집 동반 필드 기록 시험이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.4절 개정 6,
// 40-PeerRequests.ko.md 40.9절 EF1 — ChangeNotification CN-D31). AfterEdit가 함께 쓰는 marker를
// Transaction이 항목 필드와 같은 첫 기록 규칙으로 기록해 undo·redo가 둘 다 되쓰고(AfterUndo 필드
// 포함), drag Commit·Cancel, 한 Transaction의 두 편집, 쓰지 못한 편집의 철회를 본다.
namespace transaction_companion_tests_file {

using namespace rocks;
using namespace rocks::editor;
using EditCompanionTarget = reflection_fixture::EditCompanionTarget;

namespace {

constexpr usize MaxUndoFields = 4;

struct CompanionHistoryFixture {
    explicit CompanionHistoryFixture(Allocator& allocator_) noexcept
        : allocator(allocator_), types(allocator_), registry(allocator_, types, {0x45434852, 1}),
          editing(allocator_, registry, registry.OwnerAccess(), {}) {
    }

    bool Start() noexcept {
        if (!GeneratedType<EditCompanionTarget>::Register(types)) {
            return false;
        }

        auto lease = types.Acquire(TypeIdOf<EditCompanionTarget>());
        if (!lease || !ParsePropertyPath(lease.Value(), StringView("value"), valuePath)) {
            return false;
        }

        for (const FieldSchema& field : lease.Value().Schema().fields) {
            const StringView name(field.name.Data(), field.name.Size());
            value = name == StringView("value") ? field.id : value;
            marker = name == StringView("marker") ? field.id : marker;
        }

        return static_cast<bool>(editing.Start());
    }

    RootRef<EditCompanionTarget> Make() noexcept {
        auto created = registry.NewObject<EditCompanionTarget>(
            access, TypeIdOf<EditCompanionTarget>(), {}, {});
        if (!created) {
            return RootRef<EditCompanionTarget>();
        }

        if (EditCompanionTarget* target = Get(created.Value().Handle())) {
            target->watched = value;
            target->companion = marker;
        }

        return Move(created.Value());
    }

    EditCompanionTarget* Get(ObjectHandle object) noexcept {
        auto borrowed = registry.Resolve<EditCompanionTarget>(access, object);
        if (!borrowed) {
            return nullptr;
        }

        auto target = borrowed.Value().Get();
        return target ? target.Value() : nullptr;
    }

    // value·marker 값이다(없으면 -1).
    int32 Value(ObjectHandle object) noexcept {
        EditCompanionTarget* target = Get(object);
        return target ? target->value : -1;
    }

    int32 Marker(ObjectHandle object) noexcept {
        EditCompanionTarget* target = Get(object);
        return target ? target->marker : -1;
    }

    FieldValue Int(int64 number) noexcept {
        FieldValue out(allocator);
        out.kind = ValueKind::Int32;
        out.signedInteger = number;
        return out;
    }

    Result<EditOutcome> SetValue(Span<const ObjectHandle> objects, int64 number) noexcept {
        return EditField(registry, access, objects, valuePath.View(), Int(number),
                         EditChangeKind::Committed, EditOrigin::User);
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
    PropertyPathBuffer valuePath;
    Guid value{};
    Guid marker{};
};

// value를 number로 경로 쓰기한다. fail이거나 objectIndex가 failIndex면 쓰지 않고 NotWritten이다.
struct CompanionValueWrite {
    CompanionHistoryFixture& fixture;
    int64 number = 0;
    bool fail = false;
    uint32 failIndex = NoTargetIndex;
};

EditWrite WriteCompanionHistoryValue(void* user, ObjectHandle object, uint32 objectIndex) noexcept {
    auto& write = *static_cast<CompanionValueWrite*>(user);
    if (write.fail || objectIndex == write.failIndex) {
        return EditWrite{EditWriteState::NotWritten, false, ErrorCode::InvalidArgument};
    }

    if (auto written = PathWrite(write.fixture.registry, write.fixture.access, object,
                                 write.fixture.valuePath.View(), write.fixture.Int(write.number));
        !written) {
        return EditWrite{EditWriteState::NotWritten, false, written.Error()};
    }

    return EditWrite{EditWriteState::Written, true, ErrorCode::None};
}

// undo 적용의 첫 객체가 되쓴 필드를 모은다.
class UndoFieldProbe final : public EditObserver {
public:
    void OnBeforeEdit(const EditBatch&) noexcept override {
    }

    void OnAfterEdit(const EditBatch&) noexcept override {
    }

    void OnEditCancelled(const EditBatch&) noexcept override {
    }

    void OnUndoApplied(const EditBatch& batch) noexcept override {
        count = 0;
        if (batch.undo.IsEmpty()) {
            return;
        }

        companions = batch.companions.Size();
        for (const Guid& field : batch.undo[0].fields) {
            if (count < MaxUndoFields) {
                fields[count++] = field;
            }
        }
    }

    bool Has(Guid field) const noexcept {
        for (usize index = 0; index < count; ++index) {
            if (fields[index] == field) {
                return true;
            }
        }

        return false;
    }

    Guid fields[MaxUndoFields] = {};
    usize count = 0;
    usize companions = 0;
};

} // namespace

// value 편집의 undo가 AfterEdit가 쓴 marker도 되돌리고(적용 통지 fields에 marker), redo가 둘 다
// 다시 쓴다. 기록 상자는 value·marker 둘이다.
TEST(TransactionCompanion_UndoRestoresCompanionFields) {
    SystemAllocator allocator;
    CompanionHistoryFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto target = fixture.Make();
    REQUIRE(!target.Handle().IsNull());
    const ObjectHandle objects[] = {target.Handle()};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Set Value");
        REQUIRE(scope.IsOpen());
        REQUIRE(fixture.SetValue(objects, 7));
    }

    CHECK(fixture.Value(objects[0]) == 7 && fixture.Marker(objects[0]) == 1);
    CHECK(history.UndoCount() == 1 && history.BoxCount() == 2);
    UndoFieldProbe probe;
    REQUIRE(fixture.editing.Observers().Add(probe));
    const bool undone = static_cast<bool>(history.Undo());
    fixture.editing.Observers().Remove(probe);
    REQUIRE(undone);
    CHECK(fixture.Value(objects[0]) == 0 && fixture.Marker(objects[0]) == 0);
    CHECK(probe.count == 2 && probe.Has(fixture.value) && probe.Has(fixture.marker));
    CHECK(probe.companions == 0);
    REQUIRE(history.Redo());
    CHECK(fixture.Value(objects[0]) == 7 && fixture.Marker(objects[0]) == 1);
}

// 한 Transaction의 두 편집: marker는 첫 기록 하나만 둔다(편집 전 값) — undo가 처음으로 돌아간다.
TEST(TransactionCompanion_FirstRecordKeepsTheOldestValue) {
    SystemAllocator allocator;
    CompanionHistoryFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto target = fixture.Make();
    const ObjectHandle objects[] = {target.Handle()};
    fixture.Get(objects[0])->marker = 5;
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Two Edits");
        REQUIRE(fixture.SetValue(objects, 1));
        REQUIRE(fixture.SetValue(objects, 2));
    }

    CHECK(fixture.Marker(objects[0]) == 7);
    CHECK(history.BoxCount() == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.Value(objects[0]) == 0 && fixture.Marker(objects[0]) == 5);
}

// drag: Commit은 undo 하나가 value·marker를 시작 값으로, Cancel은 둘 다 되쓰고 기록을 남기지
// 않는다.
TEST(TransactionCompanion_DragCommitAndCancel) {
    SystemAllocator allocator;
    CompanionHistoryFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto target = fixture.Make();
    const ObjectHandle objects[] = {target.Handle()};
    const EditItem items[] = {{fixture.valuePath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Drag Value");
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        CompanionValueWrite write{fixture, 1};
        REQUIRE(edit.Update(&WriteCompanionHistoryValue, &write));
        write.number = 2;
        REQUIRE(edit.Update(&WriteCompanionHistoryValue, &write));
        write.number = 3;
        REQUIRE(edit.Commit(&WriteCompanionHistoryValue, &write));
    }

    CHECK(fixture.Value(objects[0]) == 3 && fixture.Marker(objects[0]) == 3);
    CHECK(history.UndoCount() == 1 && history.BoxCount() == 2);
    REQUIRE(history.Undo());
    CHECK(fixture.Value(objects[0]) == 0 && fixture.Marker(objects[0]) == 0);
    REQUIRE(history.Redo());
    CHECK(fixture.Value(objects[0]) == 3 && fixture.Marker(objects[0]) == 3);

    {
        TransactionScope scope(history, "Canceled Drag");
        auto begun = InteractiveEdit::Begin(fixture.registry, fixture.access,
                                            {objects, items, EditOrigin::User});
        REQUIRE(begun);
        InteractiveEdit edit = Move(begun.Value());
        CompanionValueWrite write{fixture, 8};
        REQUIRE(edit.Update(&WriteCompanionHistoryValue, &write));
        CHECK(fixture.Marker(objects[0]) == 4);
        REQUIRE(edit.Cancel());
    }

    CHECK(fixture.Value(objects[0]) == 3 && fixture.Marker(objects[0]) == 3);
    CHECK(history.UndoCount() == 1 && history.RedoCount() == 0);
}

// 쓰지 못한 편집(NotWritten)은 value·marker 잠정 기록을 함께 철회한다(빈 Transaction은 버려진다).
TEST(TransactionCompanion_UnwrittenEditWithdrawsCompanions) {
    SystemAllocator allocator;
    CompanionHistoryFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto target = fixture.Make();
    const ObjectHandle objects[] = {target.Handle()};
    const EditItem items[] = {{fixture.valuePath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Failed Write");
        CompanionValueWrite write{fixture, 5, true};
        auto edited =
            EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteCompanionHistoryValue, &write);
        REQUIRE(edited);
        CHECK(edited.Value().failed == 1);
        CHECK(history.BoxCount() == 0);
    }

    CHECK(fixture.Marker(objects[0]) == 0);
    CHECK(history.UndoCount() == 0);
}

// 두 객체 중 하나만 쓰지 못한 편집: 그 객체의 value·marker 잠정 기록만 철회되고 다른 객체는 undo가
// 둘 다 되돌린다.
TEST(TransactionCompanion_PartialWriteWithdrawsOnlyThatObject) {
    SystemAllocator allocator;
    CompanionHistoryFixture fixture(allocator);
    REQUIRE(fixture.Start());
    auto first = fixture.Make();
    auto second = fixture.Make();
    const ObjectHandle objects[] = {first.Handle(), second.Handle()};
    const EditItem items[] = {{fixture.valuePath.View(), EditChangeKind::Committed}};
    TransactionHistory& history = fixture.History();
    {
        TransactionScope scope(history, "Half Written");
        CompanionValueWrite write{fixture, 6, false, 1};
        auto edited =
            EditObjects(fixture.registry, fixture.access, {objects, items, EditOrigin::User},
                        &WriteCompanionHistoryValue, &write);
        REQUIRE(edited);
        CHECK(edited.Value().written == 1 && edited.Value().failed == 1);
    }

    CHECK(history.UndoCount() == 1 && history.BoxCount() == 2);
    CHECK(fixture.Value(objects[0]) == 6 && fixture.Marker(objects[0]) == 1);
    CHECK(fixture.Value(objects[1]) == 0 && fixture.Marker(objects[1]) == 0);
    REQUIRE(history.Undo());
    CHECK(fixture.Value(objects[0]) == 0 && fixture.Marker(objects[0]) == 0);
}

} // namespace transaction_companion_tests_file
