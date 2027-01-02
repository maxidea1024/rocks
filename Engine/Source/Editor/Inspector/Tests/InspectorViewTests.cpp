#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Platform/Memory.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridColumns.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Controls/TextComboBox.h>
#include <UiFramework/Layout/Overlay.h>

// Inspector 보기·다시 읽기 시험이다(Docs/Design/RocksStrata 29.5절 ST6b2c — 창 없이): 값 칸 다시
// 보이기(다른 경로의 쓰기·Undo 뒤 새 값, 초점 칸·끌기 칸은 그대로, 격자가 버린 칸은 뺌), 보기의
// 대상 유무·안내 글, revision 통지로 지워진 대상 빼기와 값 다시 읽기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_view_tests_file {

using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::InspectorView;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorActor;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorProbeComponent;
using world_fixture::InspectorProbeMode;

namespace {

constexpr StringView SpeedRow = "InspectorProbeComponent/Behavior/speed";
constexpr StringView VerboseRow = "InspectorProbeComponent/Behavior/verbose";
constexpr StringView ModeRow = "InspectorProbeComponent/Behavior/mode";
constexpr StringView NoteRow = "InspectorProbeComponent/Inspector Probe Component/note";
// 값 열 비율 시험 값이다(World Settings 패널 — Docs/Design/RocksStrata 41.3절 2).
constexpr float EvenValueRatio = 0.5f;
constexpr Vec2 FocusTestViewSize{640, 900};
constexpr uint32 RatioQuietNaNBits = 0x7fc00000u;

FieldValue Int32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

FieldValue StringValue(Allocator& allocator, StringView text) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Utf8String;
    CHECK(value.string.TryAssign(text).IsOk());
    return value;
}

// element와 그 아래에서 처음 만나는 글자 상자다.
ui::EditableTextBox* FindTextBoxUnder(ui::Element* element) noexcept {
    if (element == nullptr) {
        return nullptr;
    }

    if (auto* box = ui::ElementCast<ui::EditableTextBox>(element); box != nullptr) {
        return box;
    }

    for (usize index = 0; index < element->ChildCount(); ++index) {
        if (auto* box = FindTextBoxUnder(element->ChildAt(index)); box != nullptr) {
            return box;
        }
    }

    return nullptr;
}

int32 ProbeSpeed(Fixture& fixture, ObjectHandle probe) noexcept {
    int32 speed = -1;
    fixture.WithProbe(
        probe, [&](InspectorProbeComponent& component) noexcept { speed = component.speed; });
    return speed;
}

// 기본 공장 등록부와 시험 셰이퍼다.
struct Editors {
    explicit Editors(Fixture& fixture) noexcept : registry(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        ready = made.IsOk() && editor::RegisterDefaultValueEditors(registry).IsOk();
        if (made) {
            shaper = made.Value();
        }
    }

    InspectorValueEditors registry;
    SharedPtr<ui::TextShaper> shaper;
    bool ready = false;
};

} // namespace

TEST(InspectorView_CellsShowNewValues) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    Editors editors(fixture);
    REQUIRE(editors.ready);
    InspectorSource source(fixture.allocator);
    source.SetValueEditors(&editors.registry, InspectorUiContext{.shaper = editors.shaper});
    const ObjectHandle one[] = {probe};
    REQUIRE(source.SetTargets(fixture.Targets(one)).IsOk());
    const auto make = [&](StringView row) noexcept {
        auto element =
            source.MakeValueElement(Describe(source, source.FindKey(row)), fixture.allocator);
        CHECK(element.IsOk());
        return element ? element.Value() : SharedPtr<ui::Element>{};
    };
    auto speed = make(SpeedRow);
    auto verbose = make(VerboseRow);
    auto mode = make(ModeRow);
    auto note = make(NoteRow);
    auto* number = ui::ElementCast<ui::NumericEntryBox>(speed.Get());
    auto* check = ui::ElementCast<ui::CheckBox>(verbose.Get());
    auto* combo = ui::ElementCast<ui::TextComboBox>(mode.Get());
    auto* noteBox = ui::ElementCast<ui::EditableTextBox>(note.Get());
    REQUIRE(number != nullptr);
    REQUIRE(check != nullptr);
    REQUIRE(combo != nullptr);
    REQUIRE(noteBox != nullptr);
    CHECK(source.LiveCellCount() == 4u);

    // 다른 보기(다른 원본)의 쓰기는 다시 읽고 다시 보일 때 칸에 나타난다.
    InspectorSource other(fixture.allocator);
    REQUIRE(other.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(other.Handle(other.FindKey(SpeedRow)).Set(Int32Value(fixture.allocator, 8)).IsOk());
    REQUIRE(
        other.Handle(other.FindKey(NoteRow)).Set(StringValue(fixture.allocator, "world")).IsOk());
    FieldValue on(fixture.allocator);
    on.kind = ValueKind::Bool;
    on.boolean = true;
    REQUIRE(other.Handle(other.FindKey(VerboseRow)).Set(on).IsOk());
    FieldValue running(fixture.allocator);
    running.kind = ValueKind::Enum;
    running.type = GeneratedType<InspectorProbeMode>::Id();
    running.signedInteger = static_cast<int64>(InspectorProbeMode::Run);
    REQUIRE(other.Handle(other.FindKey(ModeRow)).Set(running).IsOk());
    CHECK(*number->Value() == 3.0);
    source.ReadValues();
    source.SyncCells(nullptr);
    CHECK(*number->Value() == 8.0);
    CHECK(check->GetState() == ui::CheckState::Checked);
    CHECK(combo->SelectedIndex() == 1);
    CHECK(noteBox->Editor().GetText() == StringView("world"));
    // 다시 보이기는 쓰지 않는다(사용자 편집 사건이 아니다).
    CHECK(fixture.History().UndoCount() == 4);

    // 초점을 가진 칸은 그대로 둔다(편집 중인 글자를 덮지 않는다 — 초점 잎이 칸 안이면 된다).
    // Undo 셋: mode → verbose → note.
    editor::CommandHeader header{.document = fixture.document->Id()};
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    REQUIRE(fixture.commands.Undo(header).IsSuccess());
    source.ReadValues();
    source.SyncCells(&noteBox->Editor());
    CHECK(noteBox->Editor().GetText() == StringView("world"));
    CHECK(check->GetState() == ui::CheckState::Unchecked);
    CHECK(combo->SelectedIndex() == 0);
    CHECK(*number->Value() == 8.0);
    source.SyncCells(nullptr);
    CHECK(noteBox->Editor().GetText().IsEmpty());

    // 끌기 중인 행의 칸은 원본이 바로 읽으므로 다시 보이지 않는다.
    editor::FieldHandle speedHandle = source.Handle(source.FindKey(SpeedRow));
    REQUIRE(speedHandle.BeginDrag().IsOk());
    REQUIRE(speedHandle.UpdateDrag(Int32Value(fixture.allocator, 20)).IsOk());
    REQUIRE(number->SetValue(11.0).IsOk());
    source.SyncCells(nullptr);
    CHECK(*number->Value() == 11.0);
    REQUIRE(speedHandle.CommitDrag(Int32Value(fixture.allocator, 20)).IsOk());
    source.SyncCells(nullptr);
    CHECK(*number->Value() == 20.0);
    CHECK(ProbeSpeed(fixture, probe) == 20);

    // 격자가 버린 칸은 다음 다시 보이기에서 뺀다.
    speed.Reset();
    number = nullptr;
    source.SyncCells(nullptr);
    CHECK(source.LiveCellCount() == 3u);
    // 대상을 바꾸면 칸 목록을 비운다.
    source.ClearTargets();
    CHECK(source.LiveCellCount() == 0u);
}

TEST(InspectorView_TargetsAndMessages) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    Editors editors(fixture);
    REQUIRE(editors.ready);
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  editors.shaper, ui::Platform{});
    REQUIRE(made.IsOk());
    InspectorView& view = *made.Value();
    CHECK(view.SetTargets(fixture.Targets({})).Error() == ErrorCode::NotReady);
    CHECK(view.Initialize({}).Error() == ErrorCode::InvalidArgument);
    REQUIRE(view.Initialize({.editors = &editors.registry}).IsOk());
    CHECK(view.Initialize({.editors = &editors.registry}).Error() == ErrorCode::AlreadyExists);
    // 처음은 대상 없음 안내다.
    CHECK(!view.IsShowingGrid());
    CHECK(view.TargetCount() == 0u);
    REQUIRE(view.Message() != nullptr);
    CHECK(view.Message()->GetVisibility() != ui::Visibility::Collapsed);

    const ObjectHandle one[] = {probe};
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    CHECK(view.IsShowingGrid());
    CHECK(view.TargetCount() == 1u);
    CHECK(view.Message()->GetVisibility() == ui::Visibility::Collapsed);
    editor::FieldHandle speed = view.FindField(SpeedRow);
    REQUIRE(speed.IsValid());
    CHECK(!view.FindField("Missing/Row").IsValid());
    REQUIRE(speed.Set(Int32Value(fixture.allocator, 6)).IsOk());
    CHECK(ProbeSpeed(fixture, probe) == 6);

    // 보통 Actor는 스트리밍 필드를 보인다(WorldSettings는 이 범주를 숨긴다 —
    // WorldSettingsPanel_FollowsLevel).
    auto plain = fixture.world->SpawnActor<InspectorActor>();
    REQUIRE(plain);
    const ObjectHandle actors[] = {plain.Value()};
    REQUIRE(view.SetTargets(fixture.Targets(actors)).IsOk());
    CHECK(view.FindField("InspectorActor/Actor Streaming/spatiallyLoaded").IsValid());

    // 빈 선택은 대상 없음 안내, ShowMessage는 대상을 비우고 그 글이다.
    REQUIRE(view.SetTargets(fixture.Targets({})).IsOk());
    CHECK(!view.IsShowingGrid());
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(view.ShowMessage(Text::FromValue("No level is open")).IsOk());
    CHECK(!view.IsShowingGrid());
    CHECK(view.TargetCount() == 0u);
    CHECK(!view.FindField(SpeedRow).IsValid());

    // 문서를 잊으면 대상이 비고 구독을 풀지 않는다(문서가 이미 사라졌을 때).
    REQUIRE(view.SetTargets(fixture.Targets(one)).IsOk());
    view.ForgetDocument();
    CHECK(view.TargetCount() == 0u);
}

TEST(InspectorView_RevisionDropsDeletedTargets) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle firstActor = fixture.lastActor;
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());

    Editors editors(fixture);
    REQUIRE(editors.ready);
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  editors.shaper, ui::Platform{});
    REQUIRE(made.IsOk());
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize({.editors = &editors.registry}).IsOk());
    const ObjectHandle both[] = {first, second};
    REQUIRE(view.SetTargets(fixture.Targets(both)).IsOk());
    CHECK(view.TargetCount() == 2u);

    // 대상 하나를 지운 뒤 다음 revision(다른 경로의 쓰기)에서 뺀다 — 창 없으면 바로 다시 읽는다.
    REQUIRE(fixture.world->DestroyActor(firstActor).IsOk());
    REQUIRE(fixture.world->Settle().IsOk());
    InspectorSource other(fixture.allocator);
    const ObjectHandle survivor[] = {second};
    REQUIRE(other.SetTargets(fixture.Targets(survivor)).IsOk());
    REQUIRE(other.Handle(other.FindKey(SpeedRow)).Set(Int32Value(fixture.allocator, 5)).IsOk());
    view.FlushPending();
    CHECK(view.TargetCount() == 1u);
    CHECK(view.IsShowingGrid());
    // 남은 대상의 새 값을 읽는다(다름이 아니다).
    FieldValue value(fixture.allocator);
    auto read = view.FindField(SpeedRow).Read(value);
    REQUIRE(read.IsOk());
    CHECK(read.Value() == editor::InspectorValueState::Single);
    CHECK(value.signedInteger == 5);
}

// 초점을 가진 글자 상자는 다른 경로의 쓰기를 보이지 않고, 초점이 떠나면 지금 값을 보인다. 이
// 다시 보이기는 쓰지 않는다.
TEST(InspectorView_FocusedCellCatchesUpAfterFocusLeaves) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    Editors editors(fixture);
    REQUIRE(editors.ready);
    auto made = SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                  editors.shaper, ui::Platform{});
    REQUIRE(made);
    InspectorView& view = *made.Value();
    REQUIRE(view.Initialize({.editors = &editors.registry}));
    const ObjectHandle one[] = {probe};
    REQUIRE(view.SetTargets(fixture.Targets(one)));
    auto overlay = SharedPtr<ui::Overlay>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(overlay && overlay.Value()->TryAddChild(made.Value()));
    ui::Application app(fixture.allocator);
    app.SetRoot(overlay.Value());
    const auto frame = [&app]() noexcept {
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(FocusTestViewSize, {}), 1).IsOk();
    };
    REQUIRE(frame());

    InspectorSource other(fixture.allocator);
    REQUIRE(other.SetTargets(fixture.Targets(one)));
    const auto write = [&](StringView text) noexcept {
        return other.Handle(other.FindKey(NoteRow))
            .Set(StringValue(fixture.allocator, text))
            .IsOk();
    };
    const auto note = [&view]() noexcept {
        return FindTextBoxUnder(view.Grid()->RowElement(view.FindField(NoteRow).Key()));
    };
    REQUIRE(write("first"));
    REQUIRE(frame());
    REQUIRE(frame());
    ui::EditableTextBox* box = note();
    REQUIRE(box != nullptr);
    CHECK(box->Editor().GetText() == StringView("first"));

    REQUIRE(app.SetFocus(0, box->Editor(), ui::FocusCause::Navigation));
    REQUIRE(write("second"));
    REQUIRE(frame());
    REQUIRE(frame());
    REQUIRE(note() == box);
    CHECK(box->Editor().GetText() == StringView("first"));

    const usize undoCount = fixture.History().UndoCount();
    REQUIRE(app.SetFocus(0, SharedPtr<ui::Element>{}));
    REQUIRE(frame());
    REQUIRE(frame());
    REQUIRE(note() == box);
    CHECK(box->Editor().GetText() == StringView("second"));
    CHECK(fixture.History().UndoCount() == undoCount);
    app.Shutdown();
}

// 값 열 비율(41.3절 2): 기본은 격자 기본 비율, 준 값은 격자에 들어가고, 0 이하·1 이상·NaN은
// InvalidArgument다(보기는 그대로 만들 수 있다).
TEST(InspectorView_ValueColumnRatio) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    Editors editors(fixture);
    REQUIRE(editors.ready);
    const auto make = [&]() noexcept {
        return SharedPtr<InspectorView>::TryMake(fixture.allocator, fixture.allocator,
                                                 editors.shaper, ui::Platform{});
    };
    auto plain = make();
    REQUIRE(plain.IsOk());
    REQUIRE(plain.Value()->Initialize({.editors = &editors.registry}).IsOk());
    REQUIRE(plain.Value()->Grid() != nullptr);
    CHECK(plain.Value()->Grid()->Columns().ValueRatio() == ui::PropertyGridValueColumnRatio);

    auto even = make();
    REQUIRE(even.IsOk());
    REQUIRE(even.Value()
                ->Initialize({.editors = &editors.registry, .valueColumnRatio = EvenValueRatio})
                .IsOk());
    REQUIRE(even.Value()->Grid() != nullptr);
    CHECK(even.Value()->Grid()->Columns().ValueRatio() == EvenValueRatio);

    const float invalid[] = {0.0f, -0.25f, 1.0f, 1.5f, platform::BitCast<float>(RatioQuietNaNBits)};
    for (const float ratio : invalid) {
        auto view = make();
        REQUIRE(view.IsOk());
        CHECK(view.Value()
                  ->Initialize({.editors = &editors.registry, .valueColumnRatio = ratio})
                  .Error() == ErrorCode::InvalidArgument);
        CHECK(view.Value()->Grid() == nullptr);
    }
}

} // namespace inspector_view_tests_file

#endif
