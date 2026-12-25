#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorValueEditors.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/HorizontalStack.h>
#include <WorldTestFixtures/CommandShapeFixture.generated.h>

// Inspector Optional 행 시험이다(Docs/Design/RocksStrata 29장 ST6b3c 세부 3): 모양 질의(unset·set·
// 대상마다 다름), set 단일 값 행의 읽기·쓰기, Optional<struct> 멤버 자식, handle SetOptional →
// StructureChanged → Rebuild와 제목, 모두 unset인 지우기(기록 없음), 다른 쪽 편집의 모양 바뀜,
// 읽기 전용 행, 값 칸 모양(단추·줄·콤보)과 콤보 고르기의 쓰기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;
using namespace rocks::inspector_test_fixture;

namespace inspector_shape_tests_file {

using editor::CommandStatus;
using editor::FieldHandle;
using editor::InspectorShape;
using editor::InspectorShapeState;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using world_fixture::CommandShapeLevel;
using world_fixture::CommandShapeProbeComponent;

namespace {

constexpr StringView CountRow = "CommandShapeProbeComponent/Shapes/maybeCount";
constexpr StringView LevelRow = "CommandShapeProbeComponent/Shapes/maybeLevel";
constexpr StringView SettingsRow = "CommandShapeProbeComponent/Shapes/maybeSettings";
constexpr StringView ShownOnlyRow = "CommandShapeProbeComponent/Shapes/shownOnly";
// fixture 값 struct의 기본 값이다(CommandShapeSettings::width).
constexpr int32 DefaultWidth = 7;
// 콤보 "Set all to Value"·"Set all to None" 번호다(UE 순서).
constexpr int32 SetAllToValueIndex = 1;
constexpr int32 SetAllToNoneIndex = 2;

FieldValue Int32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

InspectorShape ShapeOf(InspectorSource& source, StringView row) noexcept {
    auto shape = source.Handle(source.FindKey(row)).Shape();
    CHECK(shape.IsOk());
    return shape ? shape.Value() : InspectorShape{};
}

bool CountSet(Fixture& fixture, ObjectHandle probe) noexcept {
    bool set = false;
    (void)fixture.world->With<CommandShapeProbeComponent>(
        probe, [&](CommandShapeProbeComponent& value) noexcept {
            set = value.maybeCount.HasValue();
            return Result<void>::Success();
        });
    return set;
}

void SetCount(Fixture& fixture, ObjectHandle probe, int32 number) noexcept {
    (void)fixture.world->With<CommandShapeProbeComponent>(
        probe, [&](CommandShapeProbeComponent& value) noexcept {
            value.maybeCount.Emplace(number);
            return Result<void>::Success();
        });
}

void RebuildIfChanged(InspectorSource& source) noexcept {
    if (source.StructureChanged()) {
        CHECK(source.Rebuild().IsOk());
    }
}

editor::CommandHeader UndoHeader(Fixture& fixture) noexcept {
    return {.requestId = 1,
            .document = fixture.document->Id(),
            .expectedRevision = editor::AnyRevision,
            .transactionId = 0,
            .origin = editor::CommandOrigin::User};
}

// 값 칸을 만드는 등록부와 시험 셰이퍼다.
struct CellSetup {
    explicit CellSetup(Fixture& fixture, InspectorSource& source) noexcept
        : editors(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = made.Value()});
        }
    }

    InspectorValueEditors editors;
    bool ready = false;
};

SharedPtr<ui::Element> MakeCell(Fixture& fixture, InspectorSource& source,
                                StringView row) noexcept {
    const uint64 key = source.FindKey(row);
    CHECK(key != 0);
    auto element = source.MakeValueElement(Describe(source, key), fixture.allocator);
    CHECK(element.IsOk());
    return element ? element.Value() : SharedPtr<ui::Element>{};
}

// 키(Space) 누름·뗌으로 단추를 누른다(창 없는 시험 — 키 확인은 마우스 누름과 같은 콜백이다).
void Press(ui::Button& button) noexcept {
    (void)button.SendKey(0, input::InputEvent::KeyDown(input::Key::Space));
    (void)button.SendKey(0, input::InputEvent::KeyUp(input::Key::Space));
}

} // namespace

// unset 단일 값 Optional은 값 행이 아니고(읽기·쓰기 Unsupported) set하면 Set Optional 하나 →
// StructureChanged → Rebuild 뒤 내부 값 행이 된다(기본 값, 쓰기 제목은 행 이름). Clear Optional 뒤
// 다시 unset이고, 모두 unset인 지우기는 기록을 남기지 않는다. 값 0 열거자가 없는 enum은 첫
// 열거자로 set된다.
TEST(InspectorOptional_SingleValueRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 count = source.FindKey(CountRow);
    REQUIRE(count != 0);
    const ui::PropertyGridItem item = Describe(source, count);
    CHECK(item.kind == ui::PropertyGridItemKind::Property && !item.readOnly);
    CHECK(source.ChildCount(count) == 0u);
    InspectorShape shape = ShapeOf(source, CountRow);
    CHECK(shape.state == InspectorShapeState::Same && !shape.set);
    const FieldHandle handle = source.Handle(count);
    CHECK(handle.Type().kind == ValueKind::Int32);
    FieldValue read(fixture.allocator);
    CHECK(handle.Read(read).Error() == ErrorCode::Unsupported);
    CHECK(handle.Set(Int32Value(fixture.allocator, 3)).Error() == ErrorCode::Unsupported);
    CHECK(!source.CanWrite(count));
    // 모양 질의는 Optional 행만이다.
    CHECK(source.Handle(source.FindKey("CommandShapeProbeComponent/Shapes/payloads"))
              .Shape()
              .Error() == ErrorCode::Unsupported);

    // 모두 unset이면 지우기는 할 일이 없다(빈 기록 없음).
    const usize before = fixture.History().UndoCount();
    auto cleared = handle.SetOptional(false);
    REQUIRE(cleared.IsOk());
    CHECK(cleared.Value().status == CommandStatus::Success);
    CHECK(fixture.History().UndoCount() == before);
    CHECK(!source.StructureChanged());

    auto set = handle.SetOptional(true);
    REQUIRE(set.IsOk());
    CHECK(set.Value().status == CommandStatus::Success);
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Optional"));
    CHECK(fixture.History().UndoCount() == before + 1);
    CHECK(CountSet(fixture, probe));
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(!source.StructureChanged());
    REQUIRE(source.FindKey(CountRow) == count);
    shape = ShapeOf(source, CountRow);
    CHECK(shape.state == InspectorShapeState::Same && shape.set);
    CHECK(source.CanWrite(count));
    REQUIRE(source.Handle(count).Read(read).IsOk());
    CHECK(read.kind == ValueKind::Int32 && read.present && read.signedInteger == 0);

    REQUIRE(source.Handle(count).Set(Int32Value(fixture.allocator, 5)).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Maybe Count"));
    CHECK(source.Handle(count).Read(read).IsOk() && read.signedInteger == 5);
    CHECK(!source.StructureChanged());

    REQUIRE(source.Handle(count).SetOptional(false).IsOk());
    CHECK(fixture.History().NextUndoTitle() == StringView("Clear Optional"));
    CHECK(!CountSet(fixture, probe));
    RebuildIfChanged(source);
    shape = ShapeOf(source, CountRow);
    CHECK(shape.state == InspectorShapeState::Same && !shape.set);
    CHECK(source.Handle(count).Read(read).Error() == ErrorCode::Unsupported);

    // undo(다른 쪽 편집)도 다시 읽기에서 모양 바뀜으로 보인다.
    REQUIRE(fixture.commands.Undo(UndoHeader(fixture)).IsSuccess());
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(ShapeOf(source, CountRow).set);
    CHECK(source.Handle(count).Read(read).IsOk() && read.signedInteger == 5);

    // 값 0 열거자가 없는 enum은 첫 열거자로 set된다.
    const uint64 level = source.FindKey(LevelRow);
    REQUIRE(level != 0);
    REQUIRE(source.Handle(level).SetOptional(true).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.Handle(level).Read(read).IsOk());
    CHECK(read.kind == ValueKind::Enum &&
          read.signedInteger == static_cast<int64>(CommandShapeLevel::Low));
}

// Optional<값 struct>는 set일 때만 멤버 자식 행이 있고(기본 생성 값), 행 자신은 값 행이 아니다.
// 멤버 쓰기와 지우기 뒤 자식이 사라진다.
TEST(InspectorOptional_StructMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 settings = source.FindKey(SettingsRow);
    REQUIRE(settings != 0);
    CHECK(source.ChildCount(settings) == 0u);
    CHECK(source.Handle(settings).Type().kind == ValueKind::Struct);

    REQUIRE(source.Handle(settings).SetOptional(true).IsOk());
    RebuildIfChanged(source);
    REQUIRE(source.ChildCount(settings) == 1u);
    const uint64 width = source.ChildKey(settings, 0);
    CHECK(Describe(source, width).persistId ==
          StringView("CommandShapeProbeComponent/Shapes/maybeSettings/width"));
    FieldValue read(fixture.allocator);
    CHECK(source.Handle(settings).Read(read).Error() == ErrorCode::Unsupported);
    REQUIRE(source.Handle(width).Read(read).IsOk());
    CHECK(read.signedInteger == DefaultWidth);
    REQUIRE(source.Handle(width).Set(Int32Value(fixture.allocator, 9)).IsOk());
    CHECK(source.Handle(width).Read(read).IsOk() && read.signedInteger == 9);
    CHECK(!source.StructureChanged());

    REQUIRE(source.Handle(settings).SetOptional(false).IsOk());
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.ChildCount(settings) == 0u);
    CHECK(!ShapeOf(source, SettingsRow).set);
}

// 대상마다 set 여부가 다르면 모양은 Different(값 행 아님)이고 SetOptional은 모든 대상에 쓴다.
// 다른 쪽이 직접 바꾼 모양도 다시 읽기에서 StructureChanged다.
TEST(InspectorOptional_DifferentTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<CommandShapeProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    SetCount(fixture, first, 4);
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());

    const uint64 count = source.FindKey(CountRow);
    REQUIRE(count != 0);
    InspectorShape shape = ShapeOf(source, CountRow);
    CHECK(shape.state == InspectorShapeState::Different && !shape.set);
    CHECK(!Describe(source, count).undetermined && !Describe(source, count).readOnly);
    FieldValue read(fixture.allocator);
    CHECK(source.Handle(count).Read(read).Error() == ErrorCode::Unsupported);

    // 다른 쪽이 둘째 대상도 set하면 모양이 Same·set으로 바뀐다.
    SetCount(fixture, second, 4);
    source.ReadValues();
    CHECK(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());
    shape = ShapeOf(source, CountRow);
    CHECK(shape.state == InspectorShapeState::Same && shape.set);
    REQUIRE(source.Handle(count).Read(read).IsOk());
    CHECK(read.signedInteger == 4 && !Describe(source, count).undetermined);

    // 값이 다르면 set 값 행은 미정이다.
    SetCount(fixture, second, 6);
    source.ReadValues();
    CHECK(!source.StructureChanged());
    CHECK(Describe(source, count).undetermined);

    REQUIRE(source.Handle(count).SetOptional(false).IsOk());
    RebuildIfChanged(source);
    CHECK(!CountSet(fixture, first) && !CountSet(fixture, second));
    REQUIRE(source.Handle(count).SetOptional(true).IsOk());
    RebuildIfChanged(source);
    CHECK(CountSet(fixture, first) && CountSet(fixture, second));
}

// DisplayOnly Optional 행은 읽기 전용이다(SetOptional PermissionDenied, 단추 꺼짐). 편집 명령 없는
// 원본도 같다.
TEST(InspectorOptional_ReadOnlyRows) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    CellSetup cells(fixture, source);
    REQUIRE(cells.ready);

    const uint64 shown = source.FindKey(ShownOnlyRow);
    REQUIRE(shown != 0);
    CHECK(Describe(source, shown).readOnly);
    CHECK(source.Handle(shown).SetOptional(true).Error() == ErrorCode::PermissionDenied);
    const SharedPtr<ui::Element> cell = MakeCell(fixture, source, ShownOnlyRow);
    REQUIRE(cell);
    auto* button = ui::ElementCast<ui::Button>(cell.Get());
    REQUIRE(button != nullptr);
    CHECK(!button->IsEnabled());

    InspectorSource plain(fixture.allocator);
    REQUIRE(plain
                .SetTargets({.document = fixture.document.Get(),
                             .commands = nullptr,
                             .objects = Span<const ObjectHandle>(targets)})
                .IsOk());
    CHECK(Describe(plain, plain.FindKey(CountRow)).readOnly);
    CHECK(plain.Handle(plain.FindKey(CountRow)).SetOptional(true).Error() ==
          ErrorCode::PermissionDenied);
    CHECK(!CountSet(fixture, probe));
}

// 값 칸 모양: unset은 "Set to Value" 단추(누르면 set), set 단일 값은 [안쪽 칸 | 지우기 단추] 줄,
// set 값 struct는 지우기 단추만 든 줄, 대상마다 다르면 콤보(코드 고름은 쓰지 않고 "Set all to
// Value"·"Set all to None"은 모든 대상에 쓴다).
TEST(InspectorOptional_ValueCells) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<CommandShapeProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {first};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    CellSetup cells(fixture, source);
    REQUIRE(cells.ready);

    SharedPtr<ui::Element> cell = MakeCell(fixture, source, CountRow);
    REQUIRE(cell);
    auto* button = ui::ElementCast<ui::Button>(cell.Get());
    REQUIRE(button != nullptr);
    CHECK(button->IsEnabled());
    Press(*button);
    CHECK(CountSet(fixture, first));
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Optional"));
    REQUIRE(source.StructureChanged());
    REQUIRE(source.Rebuild().IsOk());

    cell = MakeCell(fixture, source, CountRow);
    REQUIRE(cell);
    auto* row = ui::ElementCast<ui::HorizontalStack>(cell.Get());
    REQUIRE(row != nullptr);
    REQUIRE(row->ChildCount() == 2u);
    CHECK(ui::ElementCast<ui::Button>(row->ChildAt(0)) == nullptr);
    auto* clear = ui::ElementCast<ui::Button>(row->ChildAt(1));
    REQUIRE(clear != nullptr);
    // 다시 보이기는 안쪽 칸 위임으로 된다.
    source.ReadValues();
    source.SyncCells(nullptr);
    Press(*clear);
    CHECK(!CountSet(fixture, first));
    CHECK(fixture.History().NextUndoTitle() == StringView("Clear Optional"));
    RebuildIfChanged(source);

    REQUIRE(source.Handle(source.FindKey(SettingsRow)).SetOptional(true).IsOk());
    RebuildIfChanged(source);
    cell = MakeCell(fixture, source, SettingsRow);
    REQUIRE(cell);
    row = ui::ElementCast<ui::HorizontalStack>(cell.Get());
    REQUIRE(row != nullptr);
    REQUIRE(row->ChildCount() == 1u);
    CHECK(ui::ElementCast<ui::Button>(row->ChildAt(0)) != nullptr);

    // 대상마다 다르면 콤보다.
    SetCount(fixture, first, 2);
    const ObjectHandle both[] = {first, second};
    REQUIRE(source.SetTargets(fixture.Targets(both)).IsOk());
    cell = MakeCell(fixture, source, CountRow);
    REQUIRE(cell);
    auto* combo = ui::ElementCast<ui::TextComboBox>(cell.Get());
    REQUIRE(combo != nullptr);
    CHECK(combo->SelectedIndex() == 0);
    const usize before = fixture.History().UndoCount();
    REQUIRE(combo->Select(SetAllToValueIndex, ui::SelectionCause::Direct).IsOk());
    CHECK(fixture.History().UndoCount() == before);
    CHECK(!CountSet(fixture, second));
    REQUIRE(combo->Select(SetAllToNoneIndex, ui::SelectionCause::Pointer).IsOk());
    CHECK(!CountSet(fixture, first) && !CountSet(fixture, second));
    CHECK(fixture.History().NextUndoTitle() == StringView("Clear Optional"));
    RebuildIfChanged(source);

    SetCount(fixture, second, 2);
    source.ReadValues();
    RebuildIfChanged(source);
    cell = MakeCell(fixture, source, CountRow);
    combo = ui::ElementCast<ui::TextComboBox>(cell.Get());
    REQUIRE(combo != nullptr);
    REQUIRE(combo->Select(SetAllToValueIndex, ui::SelectionCause::Pointer).IsOk());
    CHECK(CountSet(fixture, first) && CountSet(fixture, second));
    CHECK(fixture.History().NextUndoTitle() == StringView("Set Optional"));
}

// 값 칸 폭(UiToolkit 35.17절): 빈 Optional 170, 찬 Optional은 안쪽 형식(숫자 125), InstancedStruct
// 적어도 250, 클래스 200·400, 객체 참조 250·350이다.
TEST(InspectorShape_ValueWidths) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<CommandShapeProbeComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource source(fixture.allocator);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(targets)).IsOk());
    const auto widthOf = [&](StringView row) noexcept {
        const uint64 key = source.FindKey(row);
        CHECK(key != 0);
        return Describe(source, key).valueWidth;
    };

    CHECK(widthOf(CountRow) == ui::PropertyGridContainerValueWidth);
    CHECK(widthOf("CommandShapeProbeComponent/Shapes/payload") ==
          ui::PropertyGridInstancedStructValueWidth);
    CHECK(widthOf("CommandShapeProbeComponent/Kinds/kind") == ui::PropertyGridClassValueWidth);
    CHECK(widthOf("CommandShapeProbeComponent/Links/target") == ui::PropertyGridAssetValueWidth);

    REQUIRE(source.Handle(source.FindKey(CountRow)).SetOptional(true).IsOk());
    RebuildIfChanged(source);
    CHECK(widthOf(CountRow) == ui::PropertyGridNumericValueWidth);
}

} // namespace inspector_shape_tests_file

#endif
