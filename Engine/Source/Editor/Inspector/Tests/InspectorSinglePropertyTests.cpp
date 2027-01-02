#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <Inspector/InspectorSinglePropertyView.h>
#include <Inspector/InspectorValueEditors.h>
#include <ToolElements/Controls/ResetToDefaultButton.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/EditableText.h>
#include <UiFramework/Controls/EditableTextBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Text/TextLabel.h>

#include <Base/InitializerList.h>

// Inspector 단일 속성 보기 시험이다(Docs/Design/RocksStrata 29장 ST6d3c — 창 없이): 값 칸 쓰기가
// Transaction 하나(제목 "Edit {Name}")·undo, 받지 못하는 필드(없음·숨김·컨테이너·값 칸 없는
// struct)와 null 객체는 빈 보기, 이름 덮어쓰기·숨김·오른쪽 자리, 되돌리기 화살표 보임·누름, 다른
// 쪽 바뀜 뒤 다시 보이기와 알림(값이 같은 revision은 알리지 않음), 객체 바꾸기·지워진 객체·문서
// 잊기.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_single_property_tests_file {

using editor::InspectorPropertyNamePlacement;
using editor::InspectorSinglePropertyArgs;
using editor::InspectorSinglePropertyView;
using editor::InspectorSource;
using editor::InspectorValueEditors;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using world_fixture::InspectorProbeComponent;

namespace {

constexpr StringView SpeedField = "speed";
constexpr StringView SpeedRow = "InspectorProbeComponent/Behavior/speed";
constexpr StringView AccelerationRow = "InspectorProbeComponent/Behavior/acceleration";
constexpr StringView NoteField = "note";
constexpr StringView NoteRow = "InspectorProbeComponent/Inspector Probe Component/note";
constexpr int32 DefaultSpeed = 3;
constexpr Vec2 SinglePropertyTestSize{300.0f, 40.0f};

// 기본 공장 등록부와 시험 셰이퍼, 보기 하나다.
struct SingleView {
    SingleView(Fixture& fixture, const InspectorSinglePropertyArgs& args) noexcept
        : registry(fixture.allocator) {
        auto shaped = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        if (!shaped || !editor::RegisterDefaultValueEditors(registry).IsOk()) {
            return;
        }

        shaper = shaped.Value();
        auto made = SharedPtr<InspectorSinglePropertyView>::TryMake(
            fixture.allocator, fixture.allocator, shaper, ui::Platform{});
        if (!made) {
            return;
        }

        view = made.Value();
        // 등록부는 이 묶음이 쥔다 — args의 등록부 자리는 무시하고 이것을 쓴다.
        InspectorSinglePropertyArgs bound{.editors = &registry,
                                          .preferences = args.preferences,
                                          .name = args.name.Clone(),
                                          .namePlacement = args.namePlacement,
                                          .showReset = args.showReset};
        ready = view->Initialize(bound).IsOk();
    }

    InspectorValueEditors registry;
    SharedPtr<ui::TextShaper> shaper;
    SharedPtr<InspectorSinglePropertyView> view;
    bool ready = false;
};

FieldValue Int32Value(Allocator& allocator, int32 number) noexcept {
    FieldValue value(allocator);
    value.kind = ValueKind::Int32;
    value.signedInteger = number;
    return value;
}

int32 ReadSpeed(InspectorSinglePropertyView& view, Allocator& allocator) noexcept {
    FieldValue value(allocator);
    return view.Handle().Read(value).IsOk() ? static_cast<int32>(value.signedInteger) : -1;
}

Result<void> Show(InspectorSinglePropertyView& view, Fixture& fixture, ObjectHandle object,
                  StringView field) noexcept {
    return view.SetObject({.document = fixture.document.Get(),
                           .commands = &fixture.commands,
                           .object = object,
                           .field = field});
}

// 다른 쪽 원본이 probe 행에 쓴다(문서 revision이 바뀐다).
void WriteElsewhere(Fixture& fixture, ObjectHandle probe, StringView row, int32 number) noexcept {
    InspectorSource other(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(other.SetTargets(fixture.Targets(one)).IsOk());
    REQUIRE(other.Handle(other.FindKey(row)).Set(Int32Value(fixture.allocator, number)).IsOk());
}

} // namespace

TEST(InspectorSingleProperty_WriteIsOneTransactionAndUndo) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    SingleView single(fixture, {});
    REQUIRE(single.ready);
    InspectorSinglePropertyView& view = *single.view;
    REQUIRE(Show(view, fixture, probe, SpeedField).IsOk());
    REQUIRE(view.HasValidProperty());
    CHECK(view.ValueElement() != nullptr);
    CHECK(ReadSpeed(view, fixture.allocator) == DefaultSpeed);

    const usize before = fixture.History().UndoCount();
    auto set = view.Handle().Set(Int32Value(fixture.allocator, 7));
    REQUIRE(set.IsOk());
    CHECK(set.Value().IsSuccess());
    CHECK(fixture.History().UndoCount() == before + 1);
    CHECK(fixture.History().NextUndoTitle() == StringView("Edit Speed"));
    CHECK(ReadSpeed(view, fixture.allocator) == 7);

    REQUIRE(fixture.commands.Undo({.document = fixture.document->Id()}).IsSuccess());
    view.FlushPending();
    CHECK(ReadSpeed(view, fixture.allocator) == DefaultSpeed);
}

TEST(InspectorSingleProperty_RejectsFieldsWithoutValueCell) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    SingleView single(fixture, {});
    REQUIRE(single.ready);
    InspectorSinglePropertyView& view = *single.view;
    // 없는 필드·숨긴 필드·컨테이너·값 칸 없는 struct는 빈 보기다(성공).
    for (const StringView field : {StringView("missing"), StringView("notShown"),
                                   StringView("values"), StringView("range"), StringView()}) {
        REQUIRE(Show(view, fixture, probe, field).IsOk());
        CHECK(!view.HasValidProperty());
        CHECK(!view.Handle().IsValid());
        CHECK(view.ValueElement() == nullptr);
        CHECK(view.GetDesiredSize().x == 0.0f);
    }

    // null 객체도 빈 보기다.
    REQUIRE(Show(view, fixture, ObjectHandle{}, SpeedField).IsOk());
    CHECK(!view.HasValidProperty());

    // 초기화 전 SetObject는 NotReady다.
    auto unready = SharedPtr<InspectorSinglePropertyView>::TryMake(
        fixture.allocator, fixture.allocator, single.shaper, ui::Platform{});
    REQUIRE(unready.IsOk());
    auto early = Show(*unready.Value(), fixture, probe, SpeedField);
    REQUIRE(!early);
    CHECK(early.Error() == ErrorCode::NotReady);
}

TEST(InspectorSingleProperty_NamePlacement) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    // 덮어쓰기가 없으면 행 표시 이름이 값 앞이다.
    SingleView plain(fixture, {});
    REQUIRE(plain.ready);
    REQUIRE(Show(*plain.view, fixture, probe, SpeedField).IsOk());
    REQUIRE(plain.view->NameLabel() != nullptr);
    CHECK(plain.view->NameLabel()->GetText() == StringView("Speed"));
    const ui::Element* row = plain.view->ValueElement()->Parent();
    REQUIRE(row != nullptr);
    CHECK(row->ChildAt(0) == plain.view->NameLabel());

    // 덮어쓴 이름을 값 뒤에 둔다.
    SingleView right(fixture, {.name = Text::FromValue("Velocity"),
                               .namePlacement = InspectorPropertyNamePlacement::Right});
    REQUIRE(right.ready);
    REQUIRE(Show(*right.view, fixture, probe, SpeedField).IsOk());
    REQUIRE(right.view->NameLabel() != nullptr);
    CHECK(right.view->NameLabel()->GetText() == StringView("Velocity"));
    const ui::Element* rightRow = right.view->ValueElement()->Parent();
    REQUIRE(rightRow != nullptr);
    CHECK(rightRow->ChildAt(0) == right.view->ValueElement());
    CHECK(rightRow->ChildAt(1) == right.view->NameLabel());

    // 숨김은 이름이 없고, 되돌리기를 끄면 화살표도 없다.
    SingleView hidden(
        fixture, {.namePlacement = InspectorPropertyNamePlacement::Hidden, .showReset = false});
    REQUIRE(hidden.ready);
    REQUIRE(Show(*hidden.view, fixture, probe, SpeedField).IsOk());
    CHECK(hidden.view->HasValidProperty());
    CHECK(hidden.view->NameLabel() == nullptr);
    CHECK(hidden.view->ResetButton() == nullptr);
}

TEST(InspectorSingleProperty_ResetArrow) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    SingleView single(fixture, {});
    REQUIRE(single.ready);
    InspectorSinglePropertyView& view = *single.view;
    REQUIRE(Show(view, fixture, probe, SpeedField).IsOk());
    ui::ResetToDefaultButton* reset = view.ResetButton();
    REQUIRE(reset != nullptr);
    CHECK(!reset->Differs());

    REQUIRE(view.Handle().Set(Int32Value(fixture.allocator, 9)).IsOk());
    view.FlushPending();
    CHECK(reset->Differs());

    // 화살표를 누르면 기본값으로 돌아가고 숨는다.
    ui::Application app(fixture.allocator);
    app.SetRoot(single.view);
    REQUIRE(app.UpdatePaintCache(ui::Geometry::Root(SinglePropertyTestSize, {}), 1).IsOk());
    const Vec2 at = reset->GetGeometry().render.Apply(reset->GetGeometry().size * 0.5f);
    REQUIRE(app.RoutePointer({ui::PointerEventType::Down, at}).IsOk());
    REQUIRE(app.RoutePointer({ui::PointerEventType::Up, at}).IsOk());
    view.FlushPending();
    CHECK(ReadSpeed(view, fixture.allocator) == DefaultSpeed);
    CHECK(!reset->Differs());
    CHECK(fixture.History().NextUndoTitle() == StringView("Reset to Default"));
    app.Shutdown();
}

TEST(InspectorSingleProperty_RereadsAndNotifies) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());

    SingleView single(fixture, {});
    REQUIRE(single.ready);
    InspectorSinglePropertyView& view = *single.view;
    int32 changes = 0;
    view.SetOnValueChanged(Delegate<void()>::CreateLambda([&changes]() noexcept { ++changes; }));
    REQUIRE(Show(view, fixture, probe, SpeedField).IsOk());

    // 다른 쪽 쓰기 뒤 다시 읽어 알린다.
    WriteElsewhere(fixture, probe, SpeedRow, 5);
    view.FlushPending();
    CHECK(ReadSpeed(view, fixture.allocator) == 5);
    CHECK(changes == 1);

    // 다른 행만 바뀐 revision은 알리지 않는다.
    WriteElsewhere(fixture, probe, AccelerationRow, 6);
    view.FlushPending();
    CHECK(changes == 1);

    // 자기 쓰기도 알린다.
    REQUIRE(view.Handle().Set(Int32Value(fixture.allocator, 8)).IsOk());
    view.FlushPending();
    CHECK(changes == 2);
}

// 초점을 가진 글자 상자는 다른 쪽 쓰기를 보이지 않고, 초점이 떠난 다음 프레임에 보인다.
TEST(InspectorSingleProperty_FocusedCellCatchesUp) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle probe = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!probe.IsNull());
    SingleView single(fixture, {});
    REQUIRE(single.ready);
    InspectorSinglePropertyView& view = *single.view;
    REQUIRE(Show(view, fixture, probe, NoteField));
    auto* box = ui::ElementCast<ui::EditableTextBox>(view.ValueElement());
    REQUIRE(box != nullptr);
    // 보기는 부모 아래에 있어야 다음 프레임 일을 건다.
    auto overlay = SharedPtr<ui::Overlay>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(overlay && overlay.Value()->TryAddChild(single.view));
    ui::Application app(fixture.allocator);
    app.SetRoot(overlay.Value());
    const auto frame = [&app]() noexcept {
        app.BeginFrame();
        return app.UpdatePaintCache(ui::Geometry::Root(SinglePropertyTestSize, {}), 1).IsOk();
    };
    REQUIRE(frame());
    REQUIRE(app.SetFocus(0, box->Editor(), ui::FocusCause::Navigation));

    InspectorSource other(fixture.allocator);
    const ObjectHandle one[] = {probe};
    REQUIRE(other.SetTargets(fixture.Targets(one)));
    FieldValue text(fixture.allocator);
    text.kind = ValueKind::Utf8String;
    REQUIRE(text.string.TryAssign("elsewhere"));
    REQUIRE(other.Handle(other.FindKey(NoteRow)).Set(text));
    REQUIRE(frame());
    REQUIRE(frame());
    CHECK(box->Editor().GetText() != StringView("elsewhere"));

    REQUIRE(app.SetFocus(0, SharedPtr<ui::Element>{}));
    REQUIRE(frame());
    REQUIRE(frame());
    CHECK(box->Editor().GetText() == StringView("elsewhere"));
    app.Shutdown();
}

TEST(InspectorSingleProperty_ObjectChangesAndForget) {
    Fixture fixture;
    REQUIRE(fixture.Start());
    const ObjectHandle first = fixture.MakeProbe<InspectorProbeComponent>();
    const ObjectHandle firstActor = fixture.lastActor;
    const ObjectHandle second = fixture.MakeProbe<InspectorProbeComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    WriteElsewhere(fixture, second, SpeedRow, 11);

    SingleView single(fixture, {});
    REQUIRE(single.ready);
    InspectorSinglePropertyView& view = *single.view;
    REQUIRE(Show(view, fixture, first, SpeedField).IsOk());
    CHECK(ReadSpeed(view, fixture.allocator) == DefaultSpeed);

    // 객체를 바꾸면 그 값을 보인다.
    REQUIRE(Show(view, fixture, second, SpeedField).IsOk());
    CHECK(ReadSpeed(view, fixture.allocator) == 11);

    // 보던 객체가 지워지면 다음 revision에서 빈 보기다.
    REQUIRE(Show(view, fixture, first, SpeedField).IsOk());
    REQUIRE(fixture.world->DestroyActor(firstActor).IsOk());
    REQUIRE(fixture.world->Settle().IsOk());
    WriteElsewhere(fixture, second, SpeedRow, 12);
    view.FlushPending();
    CHECK(!view.HasValidProperty());

    // 문서를 잊으면(문서가 사라질 때 — 마지막) 빈 보기다.
    REQUIRE(Show(view, fixture, second, SpeedField).IsOk());
    CHECK(view.HasValidProperty());
    view.ForgetDocument();
    CHECK(!view.HasValidProperty());
}

} // namespace inspector_single_property_tests_file

#endif
