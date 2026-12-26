#include "InspectorTestFixture.h"

#include "../Private/Editors/InspectorColorEdit.h"
#include "../Private/Editors/InspectorComponentEdits.h"

#include <Base/Compiler.h>
#include <Core/Math/Quaternion.h>
#include <Inspector/InspectorValueEditors.h>
#include <ToolElements/Colors/ColorPickerButton.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/RotatorInputBox.h>
#include <UiFramework/Controls/VectorInputBox.h>
#include <UiFramework/Layout/Frame.h>
#include <WorldTestFixtures/InspectorMathFixture.generated.h>

// Inspector struct 값 칸 시험이다(Docs/Design/RocksStrata 29장 ST6b3a 세부 6 — 창 없이): 멤버
// handle(Child)과 SetMembers(Transaction 하나·제목·같은 값 생략·멤버 실패 시 취소·오류), 벡터 성분
// 칸(다른 성분만 다름·성분 확정과 끌기는 그 멤버 Transaction 하나), Rotator 칸, Quat Euler 왕복과
// 확정, 색 선택(닫힐 때 한 번·취소는 쓰지 않음·sRGB 바이트·다름), Transform 머리는 빈 칸.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_struct_value_tests_file {

using editor::CommandStatus;
using editor::FieldHandle;
using editor::InspectorColorEdit;
using editor::InspectorComponentEdits;
using editor::InspectorMemberValue;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorMathProbeComponent;

namespace {

constexpr StringView OffsetRow = "InspectorMathProbeComponent/Math/offset";
constexpr StringView OffsetXRow = "InspectorMathProbeComponent/Math/offset/x";
constexpr StringView CellRow = "InspectorMathProbeComponent/Math/cell";
constexpr StringView TurnRow = "InspectorMathProbeComponent/Math/turn";
constexpr StringView SpinRow = "InspectorMathProbeComponent/Math/spin";
constexpr StringView GlowRow = "InspectorMathProbeComponent/Math/glow";
constexpr StringView TintRow = "InspectorMathProbeComponent/Math/tint";
constexpr StringView PlaceRow = "InspectorMathProbeComponent/Math/place";
// Euler ↔ quaternion 왕복 허용 오차(도)다.
constexpr double EulerTolerance = 1e-9;
// 선형 색 허용 오차다.
constexpr float ColorTolerance = 1e-6f;

FieldValue NumberValue(Allocator& allocator, ValueKind kind, double number) noexcept {
    FieldValue value(allocator);
    CHECK(editor::NumberToField(kind, number, value).IsOk());
    return value;
}

bool Near(double left, double right, double tolerance) noexcept {
    const double difference = left - right;
    return difference <= tolerance && -difference <= tolerance;
}

bool NearColor(LinearColor left, LinearColor right) noexcept {
    return Near(left.r, right.r, ColorTolerance) && Near(left.g, right.g, ColorTolerance) &&
           Near(left.b, right.b, ColorTolerance) && Near(left.a, right.a, ColorTolerance);
}

template <class Body>
void WithMath(Fixture& fixture, ObjectHandle probe, Body&& body) noexcept {
    (void)fixture.world->With<InspectorMathProbeComponent>(
        probe, [&](InspectorMathProbeComponent& value) noexcept {
            body(value);
            return Result<void>::Success();
        });
}

// 대상 하나의 값 필드 사본이다.
struct MathValues {
    Vec3d offset;
    Quatd spin;
    LinearColor glow;
    Color tint;
};

MathValues Snapshot(Fixture& fixture, ObjectHandle probe) noexcept {
    MathValues copy;
    WithMath(fixture, probe, [&](InspectorMathProbeComponent& value) noexcept {
        copy.offset = value.offset;
        copy.spin = value.spin;
        copy.glow = value.glow;
        copy.tint = value.tint;
    });
    return copy;
}

// 값 칸을 만드는 원본 준비다(기본 공장 등록부와 시험 셰이퍼).
struct ValueSetup {
    explicit ValueSetup(Fixture& fixture) noexcept
        : editors(fixture.allocator), source(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(editors).IsOk();
        if (made) {
            shaper = made.Value();
            source.SetValueEditors(&editors, InspectorUiContext{.shaper = shaper});
        }
    }

    SharedPtr<ui::Element> Make(Fixture& fixture, StringView row) noexcept {
        const uint64 key = source.FindKey(row);
        CHECK(key != 0);
        auto element = source.MakeValueElement(Describe(source, key), fixture.allocator);
        CHECK(element.IsOk());
        return element ? element.Value() : SharedPtr<ui::Element>{};
    }

    InspectorValueEditors editors;
    InspectorSource source;
    SharedPtr<ui::TextShaper> shaper;
    bool ready = false;
};

} // namespace

TEST(InspectorStructValues_ChildAndSetMembers) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorMathProbeComponent>();
    REQUIRE(!probe.IsNull());

    InspectorSource source(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldHandle offset = source.Handle(source.FindKey(OffsetRow));
    REQUIRE(offset.IsValid());
    // 멤버 handle은 struct 행의 자식 행이다(없는 멤버·값 행의 자식·빈 handle은 무효).
    CHECK(offset.Child("x").Key() == source.FindKey(OffsetXRow));
    CHECK(offset.Child("z").IsValid());
    CHECK(!offset.Child("w").IsValid());
    CHECK(!offset.Child("x").Child("x").IsValid());
    CHECK(!FieldHandle{}.Child("x").IsValid());

    // 여러 멤버를 Transaction 하나로 쓴다(제목은 struct 행 이름).
    const FieldValue one1 = NumberValue(fixture.allocator, ValueKind::Float64, 1.0);
    const FieldValue two = NumberValue(fixture.allocator, ValueKind::Float64, 2.0);
    const InspectorMemberValue xy[] = {{.member = "x", .value = &one1},
                                       {.member = "y", .value = &two}};
    auto set = offset.SetMembers(xy);
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    CHECK(Snapshot(fixture, probe).offset == Vec3d(1.0, 2.0, 0.0));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Offset"));
    // 모든 멤버가 이미 그 값이면 명령 없이 성공이다.
    auto same = offset.SetMembers(xy);
    REQUIRE(same.IsOk());
    CHECK(same.Value().IsSuccess());
    CHECK(fixture.History().UndoCount() == 1);

    // 멤버 쓰기가 거부되면 Transaction을 취소한다(앞서 쓴 멤버도 되돌린다).
    const FieldValue five = NumberValue(fixture.allocator, ValueKind::Float64, 5.0);
    FieldValue text(fixture.allocator);
    text.kind = ValueKind::Utf8String;
    const InspectorMemberValue broken[] = {{.member = "x", .value = &five},
                                           {.member = "y", .value = &text}};
    auto rejected = offset.SetMembers(broken);
    REQUIRE(rejected.IsOk());
    CHECK(rejected.Value().status == CommandStatus::Rejected);
    CHECK(Snapshot(fixture, probe).offset == Vec3d(1.0, 2.0, 0.0));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Offset"));

    // 오류: 값 행 Unsupported, 없는 멤버 NotFound, 값 없음 InvalidArgument, 끌기 중 Busy.
    CHECK(offset.Child("x").SetMembers(xy).Error() == ErrorCode::Unsupported);
    const InspectorMemberValue missing[] = {{.member = "w", .value = &five}};
    CHECK(offset.SetMembers(missing).Error() == ErrorCode::NotFound);
    const InspectorMemberValue empty[] = {{.member = "x", .value = nullptr}};
    CHECK(offset.SetMembers(empty).Error() == ErrorCode::InvalidArgument);
    REQUIRE(offset.Child("z").BeginDrag().IsOk());
    CHECK(offset.SetMembers(xy).Error() == ErrorCode::Busy);
    REQUIRE(offset.Child("z").CancelDrag().IsOk());
    // 편집 명령이 없는 원본은 PermissionDenied다.
    InspectorSource bare(fixture.allocator);
    REQUIRE(
        bare.SetTargets({.document = fixture.document.Get(), .commands = nullptr, .objects = one})
            .IsOk());
    CHECK(bare.Handle(bare.FindKey(OffsetRow)).SetMembers(xy).Error() ==
          ErrorCode::PermissionDenied);
}

// 멤버 하나의 칸이 struct의 값 칸이 된다: 멤버 행의 값, 쓰기, 섞인 값, 다시 보이기를 그대로 따른다.
// 대상의 다른 필드는 행이 없어도 읽는다.
TEST(InspectorStructValues_MemberCellAndTargetRead) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorMathProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorMathProbeComponent>();
    REQUIRE(!first.IsNull() && !second.IsNull());
    WithMath(fixture, second, [](InspectorMathProbeComponent& value) noexcept {
        value.offset = Vec3d(0.0, 5.0, 0.0);
    });

    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle both[] = {first, second};
    REQUIRE(setup.source.SetTargets(fixture.Targets(both)).IsOk());
    const uint64 key = setup.source.FindKey(OffsetRow);
    const FieldHandle handle = setup.source.Handle(key);
    const ui::PropertyGridItem item = Describe(setup.source, key);
    const InspectorUiContext context{.shaper = setup.shaper};
    const editor::InspectorValueArgs args{
        .handle = handle, .item = item, .allocator = fixture.allocator, .ui = context};
    auto cell = editor::MakeMemberCell(args, "x");
    REQUIRE(cell.IsOk());
    const auto* number = ui::ElementCast<ui::NumericEntryBox>(cell.Value().element.Get());
    REQUIRE(number != nullptr);
    CHECK(number->Value() && *number->Value() == 0.0);
    auto mixed = editor::MakeMemberCell(args, "y");
    REQUIRE(mixed.IsOk());
    number = ui::ElementCast<ui::NumericEntryBox>(mixed.Value().element.Get());
    REQUIRE(number != nullptr);
    CHECK(!number->Value());
    CHECK(editor::MakeMemberCell(args, "w").Error() == ErrorCode::NotFound);

    // 멤버를 고치면 원본이 칸을 다시 보인다.
    const FieldValue four = NumberValue(fixture.allocator, ValueKind::Float64, 4.0);
    auto written = handle.Child("x").Set(four);
    REQUIRE(written.IsOk());
    REQUIRE(written.Value().IsSuccess());
    setup.source.SyncCells(nullptr);
    number = ui::ElementCast<ui::NumericEntryBox>(cell.Value().element.Get());
    CHECK(number->Value() && *number->Value() == 4.0);

    // 대상 읽기는 행의 경로가 아니라 객체부터 푼다.
    FieldValue value(fixture.allocator);
    auto read = handle.ReadTarget("offset.x", value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == editor::InspectorValueState::Single && value.float64 == 4.0);
    read = handle.ReadTarget("offset.y", value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == editor::InspectorValueState::Multiple);
    CHECK(handle.ReadTarget("missing", value).Error() == ErrorCode::NotFound);
    CHECK(FieldHandle{}.ReadTarget("offset.x", value).Error() == ErrorCode::NotFound);
    CHECK(FieldHandle{}.MakeCell(fixture.allocator).Error() == ErrorCode::NotFound);
}

TEST(InspectorStructValues_VectorComponents) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorMathProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorMathProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    WithMath(fixture, first, [](InspectorMathProbeComponent& value) noexcept {
        value.offset = Vec3d(1.0, 2.0, 3.0);
        value.cell = IntVec2(4, 5);
        value.turn = Rotator<double>(10.0, 20.0, 30.0);
    });
    WithMath(fixture, second, [](InspectorMathProbeComponent& value) noexcept {
        value.offset = Vec3d(1.0, 9.0, 3.0);
        value.cell = IntVec2(4, 5);
        value.turn = Rotator<double>(10.0, 20.0, 30.0);
    });

    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle both[] = {first, second};
    REQUIRE(setup.source.SetTargets(fixture.Targets(both)).IsOk());
    // 다른 성분만 "Multiple Values"(값 없음)다.
    auto offset = setup.Make(fixture, OffsetRow);
    const auto* vector = ui::ElementCast<ui::VectorInputBox>(offset.Get());
    REQUIRE(vector != nullptr);
    CHECK(vector->ComponentCount() == 3u);
    CHECK(*vector->Component(0) == 1.0);
    CHECK(!vector->Component(1).HasValue());
    CHECK(*vector->Component(2) == 3.0);
    auto cell = setup.Make(fixture, CellRow);
    const auto* cells = ui::ElementCast<ui::VectorInputBox>(cell.Get());
    REQUIRE(cells != nullptr);
    CHECK(cells->ComponentCount() == 2u);
    CHECK(*cells->Component(1) == 5.0);
    // Rotator 칸은 Roll·Pitch·Yaw 순서다.
    auto turn = setup.Make(fixture, TurnRow);
    const auto* rotator = ui::ElementCast<ui::RotatorInputBox>(turn.Get());
    REQUIRE(rotator != nullptr);
    CHECK(*rotator->GetComponent(ui::RotatorRollComponent) == 30.0);
    CHECK(*rotator->GetComponent(ui::RotatorPitchComponent) == 10.0);
    CHECK(*rotator->GetComponent(ui::RotatorYawComponent) == 20.0);
    // Transform 머리는 빈 칸이다(자식 행이 값 칸 — 세부 5).
    auto place = setup.Make(fixture, PlaceRow);
    CHECK(ui::ElementCast<ui::Frame>(place.Get()) != nullptr);

    // 성분 확정은 그 멤버 Set이다(Transaction 하나 — 제목은 멤버 행 이름).
    InspectorComponentEdits edits;
    const StringView members[] = {"x", "y", "z"};
    REQUIRE(
        edits.Bind(setup.source.Handle(setup.source.FindKey(OffsetRow)), members, fixture.allocator)
            .IsOk());
    edits.Committed(1, 6.0);
    CHECK(Snapshot(fixture, first).offset == Vec3d(1.0, 6.0, 3.0));
    CHECK(Snapshot(fixture, second).offset == Vec3d(1.0, 6.0, 3.0));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Y"));
    // 성분 끌기는 그 멤버 끌기 하나다(갱신은 기록 없음).
    edits.BeginDrag(2);
    edits.Changed(2, 7.0);
    CHECK(Snapshot(fixture, first).offset.z == 7.0);
    edits.DragEnd(2, 8.0);
    CHECK(Snapshot(fixture, second).offset.z == 8.0);
    CHECK(fixture.History().UndoCount() == 2);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Z"));
    // 범위 밖 성분은 무시한다.
    edits.Committed(3, 1.0);
    CHECK(fixture.History().UndoCount() == 2);
    // 다시 보이기는 멤버마다 다시 읽는다(같아진 Y가 보인다).
    setup.source.SyncCells(nullptr);
    CHECK(*vector->Component(1) == 6.0);
    CHECK(*vector->Component(2) == 8.0);
}

TEST(InspectorStructValues_QuatEulerRoundTrip) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorMathProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorMathProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    const Rotator<double> aim(10.0, 20.0, 30.0);
    WithMath(fixture, first,
             [&](InspectorMathProbeComponent& value) noexcept { value.spin = aim.ToQuaternion(); });

    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle one[] = {first};
    REQUIRE(setup.source.SetTargets(fixture.Targets(one)).IsOk());
    const FieldHandle spin = setup.source.Handle(setup.source.FindKey(SpinRow));
    constexpr uint32 Roll = static_cast<uint32>(editor::InspectorRotationAxis::Roll);
    constexpr uint32 Pitch = static_cast<uint32>(editor::InspectorRotationAxis::Pitch);
    constexpr uint32 Yaw = static_cast<uint32>(editor::InspectorRotationAxis::Yaw);
    Optional<double> euler[editor::InspectorRotationAxisCount];
    REQUIRE(spin.ReadRotationAxes(euler).IsOk());
    REQUIRE(euler[Roll].HasValue() && euler[Pitch].HasValue() && euler[Yaw].HasValue());
    CHECK(Near(*euler[Pitch], 10.0, EulerTolerance));
    CHECK(Near(*euler[Yaw], 20.0, EulerTolerance));
    CHECK(Near(*euler[Roll], 30.0, EulerTolerance));
    auto cell = setup.Make(fixture, SpinRow);
    const auto* box = ui::ElementCast<ui::RotatorInputBox>(cell.Get());
    REQUIRE(box != nullptr);
    CHECK(Near(*box->GetComponent(ui::RotatorYawComponent), 20.0, EulerTolerance));

    // 축 하나 확정은 그 축만 바꾼 quaternion 네 멤버 Transaction 하나다(제목은 행 이름).
    auto set = spin.SetRotationAxis(editor::InspectorRotationAxis::Yaw, 90.0);
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    const Quatd written = Snapshot(fixture, first).spin;
    const Quatd expected = Rotator<double>(10.0, 90.0, 30.0).ToQuaternion();
    CHECK(Near(written.x, expected.x, EulerTolerance));
    CHECK(Near(written.y, expected.y, EulerTolerance));
    CHECK(Near(written.z, expected.z, EulerTolerance));
    CHECK(Near(written.w, expected.w, EulerTolerance));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Spin"));
    // 보이는 각 그대로의 확정은 쓰지 않는다(왕복 오차로 빈 undo가 쌓이지 않는다).
    Optional<double> shown[editor::InspectorRotationAxisCount];
    REQUIRE(spin.ReadRotationAxes(shown).IsOk());
    REQUIRE(shown[Yaw].HasValue());
    REQUIRE(spin.SetRotationAxis(editor::InspectorRotationAxis::Yaw, *shown[Yaw]).IsOk());
    CHECK(fixture.History().UndoCount() == 1);

    // 대상마다 축별로 본다(UE FComponentTransformDetails): 모두 다르면 세 성분이 비고("Multiple
    // Values"), Yaw만 같으면 Yaw만 보인다. 칸도 같다.
    WithMath(fixture, first, [&](InspectorMathProbeComponent& value) noexcept {
        value.spin = Rotator<double>(10.0, 20.0, 30.0).ToQuaternion();
    });
    const ObjectHandle both[] = {first, second};
    REQUIRE(setup.source.SetTargets(fixture.Targets(both)).IsOk());
    Optional<double> mixed[editor::InspectorRotationAxisCount];
    REQUIRE(setup.source.Handle(setup.source.FindKey(SpinRow)).ReadRotationAxes(mixed).IsOk());
    CHECK(!mixed[Roll].HasValue() && !mixed[Pitch].HasValue() && !mixed[Yaw].HasValue());
    WithMath(fixture, second, [&](InspectorMathProbeComponent& value) noexcept {
        value.spin = Rotator<double>(0.0, 20.0, 0.0).ToQuaternion();
    });
    REQUIRE(setup.source.SetTargets(fixture.Targets(both)).IsOk());
    REQUIRE(setup.source.Handle(setup.source.FindKey(SpinRow)).ReadRotationAxes(mixed).IsOk());
    CHECK(!mixed[Roll].HasValue() && !mixed[Pitch].HasValue());
    REQUIRE(mixed[Yaw].HasValue());
    CHECK(Near(*mixed[Yaw], 20.0, EulerTolerance));
    auto mixedCell = setup.Make(fixture, SpinRow);
    const auto* mixedBox = ui::ElementCast<ui::RotatorInputBox>(mixedCell.Get());
    REQUIRE(mixedBox != nullptr);
    CHECK(!mixedBox->GetComponent(ui::RotatorRollComponent).HasValue());
    REQUIRE(mixedBox->GetComponent(ui::RotatorYawComponent).HasValue());
    CHECK(Near(*mixedBox->GetComponent(ui::RotatorYawComponent), 20.0, EulerTolerance));
}

TEST(InspectorStructValues_ColorPickWritesOnce) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorMathProbeComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorMathProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    WithMath(fixture, second, [](InspectorMathProbeComponent& value) noexcept {
        value.glow = LinearColor(0.5f, 0.25f, 0.0f, 1.0f);
    });

    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle one[] = {first};
    REQUIRE(setup.source.SetTargets(fixture.Targets(one)).IsOk());
    auto glowCell = setup.Make(fixture, GlowRow);
    const auto* swatch = ui::ElementCast<ui::ColorPickerButton>(glowCell.Get());
    REQUIRE(swatch != nullptr);
    CHECK(NearColor(swatch->GetColor(), LinearColor(1.0f, 1.0f, 1.0f, 1.0f)));

    InspectorColorEdit glow;
    glow.handle = setup.source.Handle(setup.source.FindKey(GlowRow));
    glow.kind = ValueKind::Float32;
    glow.allocator = &fixture.allocator;
    // 선택기 실시간 반영은 쓰지 않고 닫힐 때 마지막 색을 한 번 쓴다.
    glow.Picked(LinearColor(1.0f, 0.0f, 0.0f, 1.0f));
    glow.Picked(LinearColor(0.0f, 1.0f, 0.0f, 0.5f));
    CHECK(fixture.History().UndoCount() == 0);
    glow.Closed();
    CHECK(NearColor(Snapshot(fixture, first).glow, LinearColor(0.0f, 1.0f, 0.0f, 0.5f)));
    CHECK(fixture.History().UndoCount() == 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Glow"));
    // 취소는 쓰지 않는다. 같은 색으로 닫으면 명령이 없다.
    glow.Picked(LinearColor(0.0f, 0.0f, 1.0f, 1.0f));
    glow.Cancelled();
    glow.Closed();
    glow.Picked(LinearColor(0.0f, 1.0f, 0.0f, 0.5f));
    glow.Closed();
    CHECK(fixture.History().UndoCount() == 1);

    // 바이트 색은 sRGB로 쓴다.
    InspectorColorEdit tint;
    tint.handle = setup.source.Handle(setup.source.FindKey(TintRow));
    tint.kind = editor::InspectorColorChannelKind(tint.handle);
    tint.allocator = &fixture.allocator;
    CHECK(tint.kind == ValueKind::UInt8);
    tint.Picked(LinearColor::FromSRGB(Color(10, 20, 30, 40)));
    tint.Closed();
    const Color bytes = Snapshot(fixture, first).tint;
    CHECK(bytes.r == 10);
    CHECK(bytes.g == 20);
    CHECK(bytes.b == 30);
    CHECK(bytes.a == 40);
    CHECK(fixture.History().UndoCount() == 2);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Tint"));
    auto shownTint = editor::ReadInspectorColor(tint.handle, tint.kind, fixture.allocator);
    REQUIRE(shownTint.IsOk());
    CHECK(NearColor(shownTint.Value().color, LinearColor::FromSRGB(Color(10, 20, 30, 40))));

    // 대상마다 다르면 첫 대상 색과 다름 표지다.
    const ObjectHandle both[] = {first, second};
    REQUIRE(setup.source.SetTargets(fixture.Targets(both)).IsOk());
    auto mixed = editor::ReadInspectorColor(setup.source.Handle(setup.source.FindKey(GlowRow)),
                                            ValueKind::Float32, fixture.allocator);
    REQUIRE(mixed.IsOk());
    CHECK(mixed.Value().multiple);
    CHECK(NearColor(mixed.Value().color, LinearColor(0.0f, 1.0f, 0.0f, 0.5f)));
}

// struct 값 칸 폭(UiToolkit 35.16절 — UE FMathStructCustomization 125 × 성분 수, 색 125): Vec3d·
// Rotator 375, IntVec2 250, Quatd 500, 색 125, 공장 없는 Transform 머리 0·130이다.
TEST(InspectorStructValues_ValueWidths) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorMathProbeComponent>();
    REQUIRE(!probe.IsNull());
    ValueSetup setup(fixture);
    REQUIRE(setup.ready);
    const ObjectHandle one[] = {probe};
    REQUIRE(setup.source.SetTargets(fixture.Targets(one)).IsOk());
    const auto widthOf = [&](StringView row) noexcept {
        const uint64 key = setup.source.FindKey(row);
        CHECK(key != 0);
        return Describe(setup.source, key).valueWidth;
    };

    CHECK(widthOf(OffsetRow) == ui::PropertyGridVectorValueWidth(3));
    CHECK(widthOf(CellRow) == ui::PropertyGridVectorValueWidth(2));
    CHECK(widthOf(TurnRow) == ui::PropertyGridVectorValueWidth(3));
    CHECK(widthOf(SpinRow) == ui::PropertyGridVectorValueWidth(4));
    CHECK(widthOf(GlowRow) == ui::PropertyGridColorValueWidth);
    CHECK(widthOf(TintRow) == ui::PropertyGridColorValueWidth);
    CHECK(widthOf(PlaceRow) == ui::PropertyGridStructHeaderValueWidth);
    // 벡터 성분 행은 숫자다.
    CHECK(widthOf(OffsetXRow) == ui::PropertyGridNumericValueWidth);
}

} // namespace inspector_struct_value_tests_file

#endif
