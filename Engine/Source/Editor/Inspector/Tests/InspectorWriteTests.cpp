#include "InspectorTestFixture.h"

#include <Base/Compiler.h>

// Inspector 쓰기 시험이다(Docs/Design/RocksStrata 29.5절 ST6b2a — 창 없이 FieldHandle 쓰기): Set이
// 편집 명령 Transaction 하나("Edit {Name}")이고 undo로 돌아감, 여러 대상·struct 멤버 쓰기, 끌기가
// Transaction 하나(갱신은 기록 없음)·취소는 시작 값·대상 바꿈은 끌기 취소, 끌기 중 다른 쓰기 Busy,
// 쓰기 거부(DisplayOnly·ReadOnly·범주·없는 행·편집 명령 없음), 명령 거부(형식)·충돌(다른 쪽이 먼저
// 씀 — 다시 읽음).
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_write_tests_file {

using editor::CommandIssue;
using editor::CommandStatus;
using editor::FieldHandle;
using editor::InspectorSource;
using editor::InspectorValueState;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView SpeedRow = "InspectorProbeComponent/Behavior/speed";

FieldValue Int32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

int32 Speed(Fixture& fixture, ObjectHandle probe) noexcept {
    int32 speed = -1;
    fixture.WithProbe(probe, [&](InspectorProbeComponent& value) noexcept { speed = value.speed; });
    return speed;
}

} // namespace

TEST(InspectorWrite_SetIsOneTransactionTitledByRow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    fixture.WithProbe(second, [](InspectorProbeComponent& probe) noexcept { probe.speed = 9; });

    InspectorSource source(fixture.allocator);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 speed = source.FindKey(SpeedRow);
    REQUIRE(speed != 0);
    CHECK(Describe(source, speed).undetermined);
    const FieldHandle handle = source.Handle(speed);
    CHECK(handle.IsEditable());

    // 두 대상에 한 번에 쓰고 Transaction 하나다(제목은 행 표시 이름 — UE "Edit {0}").
    auto set = handle.Set(Int32Value(fixture.allocator, 12));
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    CHECK(Speed(fixture, first) == 12);
    CHECK(Speed(fixture, second) == 12);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Speed"));
    // 쓴 뒤 다시 읽었다(같은 값 — Multiple이 풀린다, 읽은 revision이 문서와 같다).
    CHECK(!Describe(source, speed).undetermined);
    CHECK(source.ReadRevision() == fixture.document->Revision());
    FieldValue value(fixture.allocator);
    auto read = handle.Read(value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == InspectorValueState::Single);
    CHECK(value.signedInteger == 12);

    // struct 멤버 행도 같다(제목은 멤버 표시 이름).
    const uint64 low = source.FindKey("InspectorProbeComponent/Behavior|Limits/range/low");
    REQUIRE(low != 0);
    REQUIRE(source.Handle(low).Set(Int32Value(fixture.allocator, 4)).IsOk());
    CHECK(fixture.History().UndoCount() == 2);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Low"));

    // undo 두 번이면 처음 값이다.
    editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    CHECK(Speed(fixture, first) == 3);
    CHECK(Speed(fixture, second) == 9);
    source.ReadValues();
    CHECK(Describe(source, speed).undetermined);
}

TEST(InspectorWrite_DragIsOneTransaction) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldHandle speed = source.Handle(source.FindKey(SpeedRow));
    const FieldHandle low =
        source.Handle(source.FindKey("InspectorProbeComponent/Behavior|Limits/range/low"));
    REQUIRE(speed.IsValid());
    REQUIRE(low.IsValid());

    auto begun = speed.BeginDrag();
    REQUIRE(begun.IsOk());
    REQUIRE(begun.Value().IsSuccess());
    CHECK(speed.IsDragging());
    CHECK(source.DragKey() == speed.Key());
    // 끌기는 한 번에 하나다 — 다른 쓰기는 Busy, 남의 끌기 단계는 WrongContext다.
    CHECK(low.BeginDrag().Error() == ErrorCode::Busy);
    CHECK(speed.BeginDrag().Error() == ErrorCode::Busy);
    CHECK(low.Set(Int32Value(fixture.allocator, 1)).Error() == ErrorCode::Busy);
    CHECK(low.UpdateDrag(Int32Value(fixture.allocator, 1)).Error() == ErrorCode::WrongContext);
    CHECK(low.CancelDrag().Error() == ErrorCode::WrongContext);

    // 갱신은 값을 쓰지만 기록은 Commit 때 하나다.
    auto updated = speed.UpdateDrag(Int32Value(fixture.allocator, 20));
    REQUIRE(updated.IsOk());
    CHECK(updated.Value().IsSuccess());
    CHECK(Speed(fixture, probe) == 20);
    CHECK(fixture.History().UndoCount() == 0);
    FieldValue value(fixture.allocator);
    REQUIRE(speed.Read(value).IsOk());
    CHECK(value.signedInteger == 20);
    auto committed = speed.CommitDrag(Int32Value(fixture.allocator, 25));
    REQUIRE(committed.IsOk());
    CHECK(committed.Value().IsSuccess());
    CHECK(!speed.IsDragging());
    CHECK(Speed(fixture, probe) == 25);
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Speed"));

    // 취소는 시작 값으로 돌리고 기록이 없다.
    REQUIRE(speed.BeginDrag().IsOk());
    REQUIRE(speed.UpdateDrag(Int32Value(fixture.allocator, 30)).IsOk());
    CHECK(Speed(fixture, probe) == 30);
    auto canceled = speed.CancelDrag();
    REQUIRE(canceled.IsOk());
    CHECK(canceled.Value().IsSuccess());
    CHECK(!speed.IsDragging());
    CHECK(Speed(fixture, probe) == 25);
    CHECK(fixture.History().UndoCount() == 1);

    // 끌기 중 대상을 바꾸면 원본이 끌기를 취소한다(Warning — 값은 시작 값).
    REQUIRE(speed.BeginDrag().IsOk());
    REQUIRE(speed.UpdateDrag(Int32Value(fixture.allocator, 40)).IsOk());
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(source.DragKey() == 0);
    CHECK(Speed(fixture, probe) == 25);
    CHECK(fixture.History().UndoCount() == 1);
    // 다시 지은 뒤 옛 끌기 단계는 WrongContext다.
    CHECK(speed.CommitDrag(Int32Value(fixture.allocator, 41)).Error() == ErrorCode::WrongContext);
}

// 확정이 거부되면 원본은 끌기를 시작 값으로 되돌리고 지운다(29장 ST6 리뷰 — 끌기에 갇혀 다른 쓰기가
// Busy로 남지 않는다). 문서가 닫히면(명령 쪽이 끌기를 취소한 뒤) ForgetDocument는 명령 없이 끌기를
// 버린다.
TEST(InspectorWrite_FailedCommitAndClosedDocumentEndDrag) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldHandle speed = source.Handle(source.FindKey(SpeedRow));
    REQUIRE(speed.IsValid());
    const int32 start = Speed(fixture, probe);

    REQUIRE(speed.BeginDrag().IsOk());
    REQUIRE(speed.UpdateDrag(Int32Value(fixture.allocator, start + 7)).IsOk());
    FieldValue wrong(fixture.allocator);
    wrong.kind = ValueKind::Float32;
    wrong.float32 = 1.5f;
    auto refused = speed.CommitDrag(wrong);
    REQUIRE(refused.IsOk());
    CHECK(refused.Value().status == CommandStatus::Rejected);
    CHECK(!speed.IsDragging());
    CHECK(source.DragKey() == 0);
    CHECK(Speed(fixture, probe) == start);
    CHECK(fixture.History().UndoCount() == 0);
    // 끌기가 남지 않았으므로 다음 쓰기·끌기가 된다.
    auto set = speed.Set(Int32Value(fixture.allocator, start + 1));
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    REQUIRE(speed.BeginDrag().IsOk());

    // 문서 닫기: 명령 쪽이 끌기를 취소하고(시작 값), 원본은 명령 없이 버린다.
    auto cancelled = fixture.commands.CancelDocumentDrags(fixture.document->Id());
    REQUIRE(cancelled.IsOk());
    CHECK(cancelled.Value() == 1);
    source.ForgetDocument();
    CHECK(source.DragKey() == 0);
    CHECK(source.RootCount() == 0);
    CHECK(Speed(fixture, probe) == start + 1);
}

TEST(InspectorWrite_RejectsReadOnlyRowsAndReportsConflict) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldValue number = Int32Value(fixture.allocator, 5);
    // DisplayOnly·ReadOnly(setter 없음) 행은 명령을 부르지 않고 PermissionDenied다.
    const FieldHandle drawCount =
        source.Handle(source.FindKey("InspectorProbeComponent/Rendering/drawCount"));
    const FieldHandle fixedLimit =
        source.Handle(source.FindKey("InspectorProbeComponent/Behavior/fixedLimit"));
    REQUIRE(drawCount.IsValid());
    REQUIRE(fixedLimit.IsValid());
    CHECK(!drawCount.IsEditable());
    CHECK(drawCount.Set(number).Error() == ErrorCode::PermissionDenied);
    CHECK(fixedLimit.Set(number).Error() == ErrorCode::PermissionDenied);
    CHECK(fixedLimit.BeginDrag().Error() == ErrorCode::PermissionDenied);
    // struct 행은 Unsupported, 없는 행·빈 handle은 NotFound다.
    const FieldHandle range =
        source.Handle(source.FindKey("InspectorProbeComponent/Behavior|Limits/range"));
    CHECK(range.Set(number).Error() == ErrorCode::Unsupported);
    CHECK(source.Handle(1).Set(number).Error() == ErrorCode::NotFound);
    CHECK(FieldHandle().Set(number).Error() == ErrorCode::NotFound);
    CHECK(fixture.History().UndoCount() == 0);

    // 형식이 다른 값은 명령이 거부한다(Rejected — 기록 없음, Warning).
    FieldValue wrong(fixture.allocator);
    wrong.kind = ValueKind::Float32;
    wrong.float32 = 1.5f;
    const FieldHandle speed = source.Handle(source.FindKey(SpeedRow));
    auto rejected = speed.Set(wrong);
    REQUIRE(rejected.IsOk());
    CHECK(rejected.Value().status == CommandStatus::Rejected);
    CHECK(rejected.Value().issue == CommandIssue::TypeMismatch);
    CHECK(fixture.History().UndoCount() == 0);

    // 다른 원본이 먼저 쓰면 이 원본의 revision이 낡아 Conflict다 — 다시 읽어 지금 값을 보인다.
    InspectorSource other(fixture.allocator);
    REQUIRE(other.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(other.Handle(other.FindKey(SpeedRow)).Set(Int32Value(fixture.allocator, 8)).IsOk());
    CHECK(source.ReadRevision() != fixture.document->Revision());
    auto conflict = speed.Set(Int32Value(fixture.allocator, 6));
    REQUIRE(conflict.IsOk());
    CHECK(conflict.Value().status == CommandStatus::Conflict);
    CHECK(Speed(fixture, probe) == 8);
    CHECK(source.ReadRevision() == fixture.document->Revision());
    FieldValue value(fixture.allocator);
    REQUIRE(speed.Read(value).IsOk());
    CHECK(value.signedInteger == 8);
    // 다시 읽은 뒤에는 쓴다.
    auto retried = speed.Set(Int32Value(fixture.allocator, 6));
    REQUIRE(retried.IsOk());
    CHECK(retried.Value().IsSuccess());
    CHECK(Speed(fixture, probe) == 6);

    // 편집 명령 없이 받은 원본은 모든 행이 읽기 전용이다.
    InspectorSource readOnly(fixture.allocator);
    REQUIRE(readOnly.SetTargets({.document = fixture.document.Get(), .objects = one}).IsOk());
    const uint64 readOnlySpeed = readOnly.FindKey(SpeedRow);
    CHECK(Describe(readOnly, readOnlySpeed).readOnly);
    CHECK(readOnly.Handle(readOnlySpeed).Set(number).Error() == ErrorCode::PermissionDenied);
}

// 대상 문서가 읽기 전용이면(쓸 수 없는 콘텐츠의 에셋 창 — Docs/Design/MaterialEditor 5.7절 ME1b4
// 세부 4, 29장 29.4절 4) 모든 행이 읽기 전용이고 쓰기는 명령 없이 PermissionDenied다. 문서가 쓸 수
// 있게 되면 다시 쓴다.
TEST(InspectorWrite_ReadOnlyDocument) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const uint64 speedKey = source.FindKey(SpeedRow);
    REQUIRE(speedKey != 0);
    const FieldHandle speed = source.Handle(speedKey);
    REQUIRE(speed.IsEditable());

    fixture.document->SetReadOnly(true);
    CHECK(!source.CanEdit());
    CHECK(!speed.IsEditable());
    CHECK(Describe(source, speedKey).readOnly);
    CHECK(speed.Set(Int32Value(fixture.allocator, 5)).Error() == ErrorCode::PermissionDenied);
    CHECK(speed.BeginDrag().Error() == ErrorCode::PermissionDenied);
    CHECK(fixture.History().UndoCount() == 0);
    CHECK(Speed(fixture, probe) != 5);

    fixture.document->SetReadOnly(false);
    CHECK(source.CanEdit());
    CHECK(speed.IsEditable());
    auto written = speed.Set(Int32Value(fixture.allocator, 5));
    REQUIRE(written.IsOk());
    CHECK(written.Value().IsSuccess());
    CHECK(Speed(fixture, probe) == 5);
}

} // namespace inspector_write_tests_file

#endif
