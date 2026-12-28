#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Inspector/InspectorValueEditors.h>
#include <Meta/GeneratedType.h>
#include <UiFramework/Layout/Frame.h>

// struct 멤버를 C++ 값으로 읽고 고치는 시험이다(Docs/Design/RocksStrata 29장 ST6d23 — 창 없이):
// 행으로 보이지 않는 멤버의 읽기·쓰기·되돌리기, 대상마다 다른 값, 배열 원소 안의 멤버, 바뀌지 않은
// 편집은 기록 없음, 묶음은 되돌리기 하나, 취소와 실패, 묶는 동안의 Busy, 다시 짓기, 오류, 초점 안의
// 칸도 다시 보이기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_member_edit_tests_file {

using editor::CommandResult;
using editor::CommandStatus;
using editor::FieldHandle;
using editor::InspectorMemberEditor;
using editor::InspectorMemberVisitor;
using editor::InspectorSource;
using editor::InspectorValueArgs;
using editor::InspectorValueCell;
using editor::InspectorValueEditors;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using world_fixture::InspectorHolderComponent;
using world_fixture::InspectorProbeHolder;
using world_fixture::InspectorProbeRange;

namespace {

constexpr StringView HolderRow = "InspectorHolderComponent/Holder/holder";
constexpr StringView HoldersRow = "InspectorHolderComponent/Holder/holders";
constexpr StringView FirstHolderRow = "InspectorHolderComponent/Holder/holders/0";
constexpr StringView FixedRow = "InspectorHolderComponent/Holder/fixedHolder";
constexpr StringView OtherRow = "InspectorHolderComponent/Holder/other";

TypeId RangeType() noexcept {
    return GeneratedType<InspectorProbeRange>::Id();
}

template <class Body>
void WithHolder(Fixture& fixture, ObjectHandle probe, Body&& body) noexcept {
    CHECK(fixture.world
              ->With<InspectorHolderComponent>(probe,
                                               [&](InspectorHolderComponent& value) noexcept {
                                                   body(value);
                                                   return Result<void>::Success();
                                               })
              .IsOk());
}

int32 StoredHigh(Fixture& fixture, ObjectHandle probe) noexcept {
    int32 high = 0;
    WithHolder(fixture, probe,
               [&](InspectorHolderComponent& value) noexcept { high = value.holder.stored.high; });
    return high;
}

// high를 value + 대상 번호로 바꾸는 편집이다(이미 그 값이면 거짓).
Result<CommandResult> WriteHigh(const FieldHandle& handle, int32 value,
                                StringView title = {}) noexcept {
    return handle.EditMember("stored", RangeType(),
                             InspectorMemberEditor::CreateLambda(
                                 [value](void* at, uint32 target) noexcept -> Result<bool> {
                                     auto& range = *static_cast<InspectorProbeRange*>(at);
                                     const int32 next = value + static_cast<int32>(target);
                                     const bool changed = range.high != next;
                                     range.high = next;
                                     return Result<bool>::Success(changed);
                                 }),
                             title);
}

bool Succeeded(const Result<CommandResult>& result) noexcept {
    return result.IsOk() && result.Value().IsSuccess();
}

// 부른 수를 세는 다시 보이기다(초점 시험).
uint32 g_syncCount = 0;

template <bool WhileFocused>
Result<InspectorValueCell> MakeCountingCell(const InspectorValueArgs& args) noexcept {
    auto frame = SharedPtr<ui::Frame>::TryMake(args.allocator, args.allocator);
    if (!frame) {
        return Result<InspectorValueCell>::Failure(frame.Error());
    }

    InspectorValueCell cell{.element = Move(frame.Value()), .syncsWhileFocused = WhileFocused};
    cell.sync = editor::InspectorValueSync::CreateLambda(
        [](ui::Element&, const InspectorValueArgs&) noexcept {
            ++g_syncCount;
            return Result<void>::Success();
        });
    return Result<InspectorValueCell>::Success(Move(cell));
}

} // namespace

TEST(InspectorMemberEdit_ReadsAndWritesHiddenMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorHolderComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    WithHolder(fixture, second,
               [](InspectorHolderComponent& value) noexcept { value.holder.stored.high = 77; });

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const FieldHandle holder = source.Handle(source.FindKey(HolderRow));
    REQUIRE(holder.IsValid());
    // 멤버는 행으로 보이지 않는다.
    CHECK(!holder.Child("stored").IsValid());

    // 대상 차례로 값의 사본을 본다.
    int32 seen[2] = {};
    uint32 visits = 0;
    REQUIRE(holder
                .VisitMember("stored", RangeType(),
                             InspectorMemberVisitor::CreateLambda(
                                 [&](const void* value, uint32 target) noexcept {
                                     ++visits;
                                     if (target < 2) {
                                         seen[target] =
                                             static_cast<const InspectorProbeRange*>(value)->high;
                                     }
                                 }))
                .IsOk());
    CHECK(visits == 2);
    CHECK(seen[0] == 10);
    CHECK(seen[1] == 77);

    // 대상마다 다른 값을 쓰고 되돌리기는 하나다.
    CHECK(Succeeded(WriteHigh(holder, 40)));
    CHECK(StoredHigh(fixture, first) == 40);
    CHECK(StoredHigh(fixture, second) == 41);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Holder"));
    // 이미 그 값이면 기록하지 않는다.
    CHECK(Succeeded(WriteHigh(holder, 40)));
    CHECK(fixture.History().UndoCount() == 1);

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(StoredHigh(fixture, first) == 10);
    CHECK(StoredHigh(fixture, second) == 77);
    REQUIRE(fixture.commands.Redo(header).IsSuccess());
    CHECK(StoredHigh(fixture, first) == 40);
    CHECK(StoredHigh(fixture, second) == 41);

    // 행으로 보이는 멤버와 다른 멤버는 그대로다.
    WithHolder(fixture, first, [](InspectorHolderComponent& value) noexcept {
        CHECK(value.holder.weight == 1);
        CHECK(value.holder.stored.low == 0);
    });
    // 제목을 주면 그 제목이다.
    source.ReadValues();
    CHECK(Succeeded(WriteHigh(holder, 60, "Move Keys")));
    CHECK(fixture.History().NextUndoTitle() == StringView("Move Keys"));
}

TEST(InspectorMemberEdit_ArrayElements) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    for (uint32 index = 0; index < 2; ++index) {
        REQUIRE(Succeeded(
            source.Handle(source.FindKey(HoldersRow)).EditContainer(editor::ContainerOp::Add)));
        REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    }

    const FieldHandle element = source.Handle(source.FindKey(FirstHolderRow));
    REQUIRE(element.IsValid());
    const usize before = fixture.History().UndoCount();
    CHECK(Succeeded(WriteHigh(element, 25)));
    CHECK(fixture.History().UndoCount() == before + 1);
    WithHolder(fixture, probe, [](InspectorHolderComponent& value) noexcept {
        REQUIRE(value.holders.Size() == 2);
        CHECK(value.holders[0].stored.high == 25);
        CHECK(value.holders[1].stored.high == 10);
        CHECK(value.holder.stored.high == 10);
    });

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    WithHolder(fixture, probe, [](InspectorHolderComponent& value) noexcept {
        REQUIRE(value.holders.Size() == 2);
        CHECK(value.holders[0].stored.high == 10);
    });
}

TEST(InspectorMemberEdit_RangeIsOneUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldHandle holder = source.Handle(source.FindKey(HolderRow));
    const FieldHandle other = source.Handle(source.FindKey(OtherRow));

    REQUIRE(Succeeded(holder.BeginEdit("Move Keys")));
    CHECK(holder.IsDragging());
    for (const int32 high : {20, 30, 40}) {
        CHECK(Succeeded(WriteHigh(holder, high)));
        CHECK(StoredHigh(fixture, probe) == high);
    }

    // 묶는 동안 다른 쓰기와 다른 끌기는 Busy다.
    FieldValue number(fixture.allocator);
    number.kind = ValueKind::Int32;
    number.signedInteger = 5;
    CHECK(other.Set(number).Error() == ErrorCode::Busy);
    CHECK(other.BeginDrag().Error() == ErrorCode::Busy);
    CHECK(holder.BeginEdit().Error() == ErrorCode::Busy);
    CHECK(other.EndEdit(true).Error() == ErrorCode::WrongContext);
    CHECK(holder.UpdateDrag(number).Error() == ErrorCode::WrongContext);

    CHECK(Succeeded(holder.EndEdit(true)));
    CHECK(!holder.IsDragging());
    CHECK(StoredHigh(fixture, probe) == 40);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Move Keys"));
    CHECK(holder.EndEdit(true).Error() == ErrorCode::WrongContext);

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(StoredHigh(fixture, probe) == 10);
    source.ReadValues();

    // 버린 묶음, CancelDrag, 쓴 것이 없는 묶음은 기록이 없다.
    REQUIRE(Succeeded(holder.BeginEdit()));
    CHECK(Succeeded(WriteHigh(holder, 50)));
    CHECK(Succeeded(holder.EndEdit(false)));
    CHECK(StoredHigh(fixture, probe) == 10);
    REQUIRE(Succeeded(holder.BeginEdit()));
    CHECK(Succeeded(WriteHigh(holder, 50)));
    CHECK(Succeeded(holder.CancelDrag()));
    CHECK(StoredHigh(fixture, probe) == 10);
    REQUIRE(Succeeded(holder.BeginEdit()));
    CHECK(Succeeded(holder.EndEdit(true)));
    CHECK(fixture.History().UndoCount() == 0);
    CHECK(!fixture.History().IsOpen());
}

// 행으로 보이는 멤버도 같은 묶음에 든다(SetMembers). 그 실패는 묶음 전체를 취소한다.
TEST(InspectorMemberEdit_RangeTakesVisibleMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldHandle holder = source.Handle(source.FindKey(HolderRow));
    const FieldHandle weight = holder.Child("weight");
    REQUIRE(weight.IsValid());
    CHECK(weight.Parent().Key() == holder.Key() && !holder.Parent().IsValid());
    CHECK(holder.TargetCount() == 1 && weight.TargetCount() == 1);
    CHECK(FieldHandle{}.TargetCount() == 0 && !FieldHandle{}.Parent().IsValid());

    const auto stored = [&]() noexcept {
        int32 value = 0;
        WithHolder(fixture, probe,
                   [&](InspectorHolderComponent& at) noexcept { value = at.holder.weight; });
        return value;
    };
    FieldValue number(fixture.allocator);
    number.kind = ValueKind::Int32;
    number.signedInteger = 9;
    const editor::InspectorMemberValue members[] = {{.member = "weight", .value = &number}};
    REQUIRE(Succeeded(holder.BeginEdit("Convert")));
    CHECK(Succeeded(WriteHigh(holder, 60)));
    CHECK(Succeeded(holder.SetMembers(members)));
    CHECK(stored() == 9);
    // 묶는 동안에도 행은 새 값을 읽는다.
    FieldValue read(fixture.allocator);
    CHECK(weight.Read(read).IsOk() && read.signedInteger == 9);
    CHECK(Succeeded(holder.EndEdit(true)));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Convert"));

    const editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(stored() == 1 && StoredHigh(fixture, probe) == 10);
    source.ReadValues();

    // 멤버만 쓴 묶음도 기록이 있고, 버리면 시작 값이다.
    REQUIRE(Succeeded(holder.BeginEdit()));
    CHECK(Succeeded(holder.SetMembers(members)));
    CHECK(Succeeded(holder.EndEdit(false)));
    CHECK(stored() == 1 && fixture.History().UndoCount() == 0);

    // 다른 행의 묶음에는 들지 않는다.
    const FieldHandle first = source.Handle(source.FindKey(FixedRow));
    REQUIRE(Succeeded(holder.BeginEdit()));
    CHECK(!first.SetMembers(members).IsOk());
    CHECK(Succeeded(holder.EndEdit(true)));
    CHECK(fixture.History().UndoCount() == 0);
}

TEST(InspectorMemberEdit_FailedWritesCancelTheRange) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldHandle holder = source.Handle(source.FindKey(HolderRow));

    // 편집 함수의 실패는 대상에 쓰지 않는다(사본만 고쳤다).
    const auto fail = [](void* at, uint32) noexcept -> Result<bool> {
        static_cast<InspectorProbeRange*>(at)->high = 99;
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    };
    auto alone =
        holder.EditMember("stored", RangeType(), InspectorMemberEditor::CreateLambda(fail));
    REQUIRE(alone.IsOk());
    CHECK(alone.Value().status == CommandStatus::Failed);
    CHECK(StoredHigh(fixture, probe) == 10);
    CHECK(fixture.History().UndoCount() == 0);

    // 묶음 안의 실패 하나가 묶음 전체를 되돌린다.
    REQUIRE(Succeeded(holder.BeginEdit()));
    CHECK(Succeeded(WriteHigh(holder, 30)));
    auto failed =
        holder.EditMember("stored", RangeType(), InspectorMemberEditor::CreateLambda(fail));
    REQUIRE(failed.IsOk());
    CHECK(!failed.Value().IsSuccess());
    CHECK(holder.IsDragging());
    CHECK(Succeeded(holder.EndEdit(true)));
    CHECK(StoredHigh(fixture, probe) == 10);
    CHECK(fixture.History().UndoCount() == 0);
    CHECK(!fixture.History().IsOpen());

    // 묶는 중에 대상을 다시 놓으면 묶음을 취소한다.
    REQUIRE(Succeeded(holder.BeginEdit()));
    CHECK(Succeeded(WriteHigh(holder, 30)));
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(StoredHigh(fixture, probe) == 10);
    CHECK(fixture.History().UndoCount() == 0);
    CHECK(!fixture.History().IsOpen());
}

TEST(InspectorMemberEdit_Errors) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldHandle holder = source.Handle(source.FindKey(HolderRow));
    const FieldHandle other = source.Handle(source.FindKey(OtherRow));
    const FieldHandle fixed = source.Handle(source.FindKey(FixedRow));
    REQUIRE(fixed.IsValid());

    const auto ignore = [](const void*, uint32) noexcept {};
    const auto keep = [](void*, uint32) noexcept { return Result<bool>::Success(false); };
    const auto visit = InspectorMemberVisitor::CreateLambda(ignore);
    const auto edit = InspectorMemberEditor::CreateLambda(keep);
    CHECK(holder.VisitMember("missing", RangeType(), visit).Error() == ErrorCode::NotFound);
    CHECK(holder.VisitMember("count", RangeType(), visit).Error() == ErrorCode::TypeMismatch);
    CHECK(holder.VisitMember("stored", GeneratedType<InspectorProbeHolder>::Id(), visit).Error() ==
          ErrorCode::TypeMismatch);
    CHECK(holder.VisitMember("stored", RangeType(), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(other.VisitMember("stored", RangeType(), visit).Error() == ErrorCode::Unsupported);
    CHECK(FieldHandle{}.VisitMember("stored", RangeType(), visit).Error() == ErrorCode::NotFound);
    CHECK(holder.EditMember("missing", RangeType(), edit).Error() == ErrorCode::NotFound);
    CHECK(holder.EditMember("stored", RangeType(), {}).Error() == ErrorCode::InvalidArgument);
    CHECK(other.EditMember("stored", RangeType(), edit).Error() == ErrorCode::Unsupported);
    CHECK(other.BeginEdit().Error() == ErrorCode::Unsupported);
    CHECK(holder.EndEdit(true).Error() == ErrorCode::WrongContext);

    // 읽기 전용 행은 읽기만 된다.
    CHECK(fixed.VisitMember("stored", RangeType(), visit).IsOk());
    CHECK(fixed.EditMember("stored", RangeType(), edit).Error() == ErrorCode::PermissionDenied);
    CHECK(fixed.BeginEdit().Error() == ErrorCode::PermissionDenied);
    REQUIRE(source.SetTargets({.document = fixture.document.Get(), .objects = one}).IsOk());
    const FieldHandle viewed = source.Handle(source.FindKey(HolderRow));
    CHECK(viewed.VisitMember("stored", RangeType(), visit).IsOk());
    CHECK(viewed.EditMember("stored", RangeType(), edit).Error() == ErrorCode::PermissionDenied);
    CHECK(fixture.History().UndoCount() == 0);
}

TEST(InspectorMemberEdit_CellsCanSyncWhileFocused) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorHolderComponent>();
    REQUIRE(!probe.IsNull());

    const TypeId holderType = GeneratedType<InspectorProbeHolder>::Id();
    for (const bool whileFocused : {false, true}) {
        InspectorValueEditors editors(fixture.allocator);
        REQUIRE(
            editors
                .RegisterStruct(holderType, "Tests",
                                whileFocused ? &MakeCountingCell<true> : &MakeCountingCell<false>)
                .IsOk());
        InspectorSource source(fixture.allocator);
        source.SetValueEditors(&editors, {});
        const ObjectHandle one[] = {probe};
        REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
        const uint64 key = source.FindKey(HolderRow);
        auto cell = source.MakeValueElement(Describe(source, key), fixture.allocator);
        REQUIRE(cell.IsOk());
        REQUIRE(cell.Value());

        g_syncCount = 0;
        source.SyncCells(nullptr);
        CHECK(g_syncCount == 1);
        source.SyncCells(cell.Value().Get());
        CHECK(g_syncCount == (whileFocused ? 2u : 1u));

        // 이 행의 편집 묶음이 열린 동안은 부르지 않는다(화면이 이미 그 값이다).
        REQUIRE(Succeeded(source.Handle(key).BeginEdit()));
        source.SyncCells(cell.Value().Get());
        source.SyncCells(nullptr);
        CHECK(g_syncCount == (whileFocused ? 2u : 1u));
        CHECK(Succeeded(source.Handle(key).EndEdit(false)));
    }
}

} // namespace inspector_member_edit_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
