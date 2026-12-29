#include "InspectorTestFixture.h"

#include "../Private/InspectorActorLayout.h"
#include "../Private/InspectorButtonNotice.h"

#include <ReflectionTestFixtures/EditorButtonFixture.generated.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#include <Base/Compiler.h>
#include <EditorBackend/Commands/ButtonPressResult.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/RegistryEditing.h>
#include <EditorFramework/Notifications/EditorNotifications.h>
#include <EditorFramework/Shell/AssetDetailsLayout.h>
#include <Inspector/InspectorClassLayout.h>
#include <Inspector/InspectorValueEditors.h>
#include <Inspector/InspectorView.h>
#include <Localization/MetadataTextId.h>
#include <Localization/TextKeyView.h>
#include <ToolElements/PropertyGrid/PropertyGrid.h>
#include <ToolElements/PropertyGrid/PropertyGridConstants.h>
#include <UiFramework/Application/Application.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/NumericEntryBox.h>
#include <UiFramework/Layout/Overlay.h>
#include <UiFramework/Layout/WrapStack.h>
#include <UiFramework/Notifications/NotificationItem.h>
#include <UiFramework/Notifications/NotificationList.h>
#include <WorldTestFixtures/InspectorButtonFixture.generated.h>

// 세부 패널 버튼 줄 시험이다(Docs/Design/ScriptRuntime/55-EI13.ko.md "EI13b3 상세" — 창 없이): 줄의
// 자리와 순서, 상속과 재정의, 여러 객체, 선언 컴포넌트, 툴팁과 검색, 숨긴 범주, 줄바꿈과 행 높이,
// 읽기 전용, 누르기와 실행 취소, 실패와 거부의 알림, 지난 버튼, 버튼이 없는 대상, 행의 fieldGroup
// 규칙.
#if ROCKS_WITH_EDITOR_DATA

using namespace rocks;

namespace inspector_button_tests_file {

using editor::InspectorClassLayouts;
using editor::InspectorCustomGroup;
using editor::InspectorCustomRow;
using editor::InspectorInstanceLayout;
using editor::InspectorLayoutBuilder;
using editor::InspectorRowFactory;
using editor::InspectorSource;
using editor::InspectorUiContext;
using editor::InspectorValueEditors;
using editor::InspectorView;
using inspector_test_fixture::Describe;
using inspector_test_fixture::Fixture;
using inspector_test_fixture::InspectorTestShaper;
using reflection_fixture::EditorButtonTarget;
using world_fixture::InspectorButtonActor;
using world_fixture::InspectorButtonChildComponent;
using world_fixture::InspectorButtonComponent;

namespace {

constexpr StringView ClearRow = "InspectorButtonComponent/Inspector Button Component/EditorButtons";
constexpr StringView PreviewRow = "InspectorButtonComponent/Preview/EditorButtons";
constexpr StringView BuildRow = "InspectorButtonComponent/Preview/EditorButtons|Build";
constexpr StringView SecretRow = "InspectorButtonComponent/Secret/EditorButtons";
constexpr StringView ShownRow = "InspectorButtonComponent/Secret/EditorButtons|Shown";
constexpr StringView ToolsRow = "InspectorButtonComponent/Tools/EditorButtons";
constexpr StringView ExtraRow = "InspectorButtonComponent/Tools/EditorButtons|Extra";
constexpr StringView BuildGroup = "InspectorButtonComponent/Preview|Build";
constexpr StringView BuildsField = "InspectorButtonComponent/Preview|Build/builds";
constexpr StringView PressesField = "InspectorButtonComponent/Preview/presses";

constexpr Vec2 WideArea{600, 400};
constexpr Vec2 NarrowArea{100, 400};
// 감싼 줄의 높이는 배치 뒤 다시 잰다.
constexpr uint32 SettleFrames = 3;

const ui::TextLabel* FindLabel(const ui::Element* root, StringView text) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (const auto* label = ui::ElementCast<ui::TextLabel>(root);
        label != nullptr && label->GetText() == text) {
        return label;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (const ui::TextLabel* found = FindLabel(root->ChildAt(index), text)) {
            return found;
        }
    }

    return nullptr;
}

// root 아래(자신 포함) 처음 T 요소다(없으면 null).
template <class T>
const T* FindElement(const ui::Element* root) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (const auto* found = ui::ElementCast<T>(root)) {
        return found;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (const T* found = FindElement<T>(root->ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

ui::Button* FindButton(ui::Element* root, StringView text) noexcept {
    if (root == nullptr) {
        return nullptr;
    }

    if (auto* button = ui::ElementCast<ui::Button>(root);
        button != nullptr && FindLabel(button, text) != nullptr) {
        return button;
    }

    for (usize index = 0; index < root->ChildCount(); ++index) {
        if (ui::Button* found = FindButton(root->ChildAt(index), text)) {
            return found;
        }
    }

    return nullptr;
}

// 키보드로 누른 것과 같다.
bool Press(ui::Button* button) noexcept {
    return button != nullptr && button->PerformAccessibleAction(ui::AccessibleAction::Invoke, {});
}

float TopOf(const ui::Element* element) noexcept {
    return element != nullptr ? element->GetGeometry().render.Apply({0, 0}).y : -1.0f;
}

// 셰이퍼가 있는 원본이다(버튼 요소를 만든다).
struct ButtonBench {
    ButtonBench() noexcept : editors(fixture.allocator), source(fixture.allocator) {
        auto made = SharedPtr<InspectorTestShaper>::TryMake(fixture.allocator, fixture.allocator);
        if (!fixture.Start() || !made || !editor::RegisterDefaultValueEditors(editors)) {
            return;
        }

        shaper = made.Value();
        source.SetValueEditors(&editors,
                               InspectorUiContext{.shaper = shaper, .fontSize = ui::SmallFontSize});
        ready = true;
    }

    // 버튼 줄의 요소다(없는 행이면 null).
    SharedPtr<ui::Element> Row(StringView persistId) noexcept {
        const uint64 key = source.FindKey(persistId);
        if (key == 0) {
            return {};
        }

        auto made = source.MakeWholeRowElement(Describe(source, key), fixture.allocator);
        return made ? made.Value() : SharedPtr<ui::Element>{};
    }

    // 줄 persistId의 버튼 text를 누른다.
    bool PressIn(StringView persistId, StringView text) noexcept {
        const SharedPtr<ui::Element> row = Row(persistId);
        return Press(FindButton(row.Get(), text));
    }

    int32 PressesOf(ObjectHandle component) noexcept {
        int32 out = -1;
        (void)fixture.world->With<InspectorButtonComponent>(
            component, [&out](InspectorButtonComponent& value) noexcept {
                out = value.presses;
                return Result<void>::Success();
            });
        return out;
    }

    int32 BuildsOf(ObjectHandle component) noexcept {
        int32 out = -1;
        (void)fixture.world->With<InspectorButtonComponent>(
            component, [&out](InspectorButtonComponent& value) noexcept {
                out = value.builds;
                return Result<void>::Success();
            });
        return out;
    }

    Fixture fixture;
    InspectorValueEditors editors;
    SharedPtr<ui::TextShaper> shaper;
    InspectorSource source;
    bool ready = false;
};

// 버튼 컴포넌트 하나를 보이는 보기와 그 창이다.
struct ViewBench {
    ViewBench() noexcept : app(bench.fixture.allocator) {
        if (!bench.ready) {
            return;
        }

        const ObjectHandle probe = bench.fixture.MakeProbe<InspectorButtonComponent>();
        auto made = SharedPtr<InspectorView>::TryMake(
            bench.fixture.allocator, bench.fixture.allocator, bench.shaper, ui::Platform{});
        if (probe.IsNull() || !made || !made.Value()->Initialize({.editors = &bench.editors})) {
            return;
        }

        view = made.Value();
        const ObjectHandle targets[] = {probe};
        if (!view->SetTargets(bench.fixture.Targets(targets))) {
            return;
        }

        app.SetRoot(view);
        ready = true;
    }

    ~ViewBench() {
        app.Shutdown();
    }

    // 이 크기로 여러 프레임을 놓는다.
    bool Settle(Vec2 area, uint32 frames) noexcept {
        for (uint32 frame = 0; frame < frames; ++frame) {
            app.BeginFrame();
            if (!app.PrepareLayout(ui::Geometry::Root(area, {}), 1)) {
                return false;
            }
        }

        return true;
    }

    ButtonBench bench;
    ui::Application app;
    SharedPtr<InspectorView> view;
    bool ready = false;
};

// 알림 목록을 단 창이다.
struct NoticeWindow {
    NoticeWindow(Allocator& allocator, const SharedPtr<ui::TextShaper>& shaper) noexcept
        : app(allocator) {
        auto overlay = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
        auto made =
            SharedPtr<ui::NotificationList>::TryMake(allocator, allocator, shaper, ui::Platform{});
        if (!overlay || !made || !overlay.Value()->TryAddChild(made.Value())) {
            return;
        }

        list = made.Value();
        app.SetRoot(overlay.Value());
        app.SetNotificationList(list);
        app.BeginFrame();
        notifications.Attach(list, {});
        ready = true;
    }

    ~NoticeWindow() {
        notifications.Detach();
        app.Shutdown();
    }

    // 마지막 알림의 두 줄이 이 글이고 실패 표시인지다. 알림 수도 함께 본다.
    bool LastIs(usize count, StringView text, StringView subText) const noexcept {
        if (list->Count() != count || count == 0) {
            return false;
        }

        const ui::NotificationItem* item = list->Item(count - 1);
        return item->TextElement()->GetText() == text &&
               item->SubTextLabel()->GetText() == subText &&
               item->GetCompletionState() == ui::NotificationCompletionState::Fail;
    }

    ui::Application app;
    editor::EditorNotifications notifications;
    SharedPtr<ui::NotificationList> list;
    bool ready = false;
};

// World 문서가 아닌 문서다(prefab 원본이나 에셋 창의 자리).
class OutsideDocument final : public editor::EditDocument {
public:
    OutsideDocument(Allocator& allocator, editor::RegistryEditing& editing) noexcept
        : EditDocument(allocator, editing) {
    }

    bool Contains(ObjectHandle) const noexcept override {
        return true;
    }

    EditScope TargetScope(ObjectHandle) const noexcept override {
        return EditScope::Instance;
    }
};

Result<SharedPtr<ui::Element>> MakeEmptyCell(Allocator& allocator) noexcept {
    auto made = SharedPtr<ui::Overlay>::TryMake(allocator, allocator);
    return made ? Result<SharedPtr<ui::Element>>::Success(made.Value())
                : Result<SharedPtr<ui::Element>>::Failure(made.Error());
}

InspectorCustomRow EmptyRow(StringView tag) noexcept {
    InspectorCustomRow row;
    row.tag = tag;
    row.name = Text::FromValue(tag);
    row.makeValue = InspectorRowFactory::CreateStatic(&MakeEmptyCell);
    return row;
}

ErrorCode ErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 버튼과 같은 범주에 자기 행을 더하는 배치다.
Result<void> LayoutOwnRows(InspectorLayoutBuilder& layout) noexcept {
    if (auto added = layout.AddCustomRow("Preview", EmptyRow("Own")); !added) {
        return added;
    }

    InspectorCustomRow grouped = EmptyRow("OwnGrouped");
    grouped.fieldGroup = "Build";
    return layout.AddCustomRow("Preview", Move(grouped));
}

Result<void> LayoutHideTools(InspectorLayoutBuilder& layout) noexcept {
    return layout.HideCategory("Tools");
}

// fieldGroup과 categoryName의 규칙이다.
Result<void> LayoutGroupRules(InspectorLayoutBuilder& layout) noexcept {
    const StringView badPaths[] = {"|Build", "Build|", "A||B"};
    for (const StringView path : badPaths) {
        InspectorCustomRow row = EmptyRow("Bad");
        row.fieldGroup = path;
        CHECK(ErrorOf(layout.AddCustomRow("Preview", Move(row))) == ErrorCode::InvalidArgument);
    }

    InspectorCustomRow after = EmptyRow("After");
    after.fieldGroup = "Build";
    after.afterFields = true;
    CHECK(ErrorOf(layout.AddCustomRow("Preview", Move(after))) == ErrorCode::InvalidArgument);

    InspectorCustomRow path;
    path.tag = "Path";
    path.field = "presses";
    path.fieldGroup = "Build";
    CHECK(ErrorOf(layout.AddCustomRow("Preview", Move(path))) == ErrorCode::InvalidArgument);

    InspectorCustomRow children[] = {EmptyRow("Child")};
    children[0].fieldGroup = "Build";
    InspectorCustomGroup group;
    group.tag = "Group";
    group.name = Text::FromValue("Group");
    group.rows = Span<InspectorCustomRow>(children, 1);
    CHECK(ErrorOf(layout.AddCustomGroup("Preview", Move(group))) == ErrorCode::InvalidArgument);

    children[0] = EmptyRow("Child");
    children[0].categoryName = Text::FromValue("Named");
    InspectorCustomGroup named;
    named.tag = "Group";
    named.name = Text::FromValue("Group");
    named.rows = Span<InspectorCustomRow>(children, 1);
    CHECK(ErrorOf(layout.AddCustomGroup("Preview", Move(named))) == ErrorCode::InvalidArgument);

    // 더 깊은 새 묶음은 필드 없이도 생긴다.
    InspectorCustomRow deep = EmptyRow("Deep");
    deep.fieldGroup = "New|Inner";
    return layout.AddCustomRow("Preview", Move(deep));
}

using CustomizeButtons = Delegate<Result<void>(InspectorLayoutBuilder&)>;

} // namespace

// 배치 등록부가 없어도 버튼이 있다. 범주와 하위 묶음의 맨 앞이고, 필드의 묶음 순서는 그대로다.
TEST(InspectorButtons_RowsLeadTheirCategories) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle probe = bench.fixture.MakeProbe<InspectorButtonComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource& source = bench.source;
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(bench.fixture.Targets(targets)).IsOk());

    REQUIRE(source.RootCount() == 4u);
    const uint64 preview = source.RootKey(0);
    REQUIRE(source.ChildCount(preview) == 4u);
    REQUIRE(source.FindKey(PreviewRow) != 0u);
    CHECK(source.ChildKey(preview, 0) == source.FindKey(PreviewRow));
    CHECK(source.ChildKey(preview, 1) == source.FindKey(PressesField));
    CHECK(Describe(source, source.ChildKey(preview, 2)).displayName.text.SourcePattern() ==
          StringView("Limits"));
    CHECK(source.ChildKey(preview, 3) == source.FindKey(BuildGroup));

    const uint64 build = source.FindKey(BuildGroup);
    REQUIRE(build != 0u);
    REQUIRE(source.ChildCount(build) == 2u);
    CHECK(source.ChildKey(build, 0) == source.FindKey(BuildRow));
    CHECK(source.ChildKey(build, 1) == source.FindKey(BuildsField));

    // 버튼만 있는 범주다. 범주를 쓰지 않은 버튼은 타입 이름 범주에 든다.
    CHECK(Describe(source, source.RootKey(1)).displayName.text.SourcePattern() ==
          StringView("Inspector Button Component"));
    CHECK(source.ChildKey(source.RootKey(1), 0) == source.FindKey(ClearRow));

    // 타입이 숨긴 범주의 버튼은 없다. 그 아래 다시 보이게 한 묶음의 버튼은 있다.
    const uint64 secret = source.RootKey(2);
    CHECK(source.FindKey(SecretRow) == 0u);
    REQUIRE(source.ChildCount(secret) == 1u);
    REQUIRE(source.ChildCount(source.ChildKey(secret, 0)) == 1u);
    CHECK(source.FindKey(ShownRow) != 0u);
    CHECK(source.ChildKey(source.ChildKey(secret, 0), 0) == source.FindKey(ShownRow));

    // 버튼만 있는 범주의 제목도 번역되는 범주 문구다.
    const uint64 tools = source.RootKey(3);
    const ui::PropertyGridItem heading = Describe(source, tools);
    TextKeyPartIdentity title;
    REQUIRE(ReadTextKeyPart(heading.displayName.text, title).IsOk());
    CHECK(title.id == CategoryTextId("Tools"));
    CHECK(Describe(source, tools).displayName.text.SourcePattern() == StringView("Tools"));
    REQUIRE(source.ChildCount(tools) == 2u);
    CHECK(source.ChildKey(tools, 0) == source.FindKey(ToolsRow));
    REQUIRE(source.ChildCount(source.ChildKey(tools, 1)) == 1u);
    CHECK(source.ChildKey(source.ChildKey(tools, 1), 0) == source.FindKey(ExtraRow));
}

// 버튼 글과 순서, 툴팁, 검색 글이다.
TEST(InspectorButtons_LabelsOrderAndSearch) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle probe = bench.fixture.MakeProbe<InspectorButtonComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle targets[] = {probe};
    REQUIRE(bench.source.SetTargets(bench.fixture.Targets(targets)).IsOk());

    const SharedPtr<ui::Element> row = bench.Row(PreviewRow);
    REQUIRE(row);
    // 행은 위아래 여백을 주는 Frame이고 버튼은 그 안의 WrapStack에 있다.
    const ui::WrapStack* wrap = FindElement<ui::WrapStack>(row.Get());
    REQUIRE(wrap != nullptr);
    REQUIRE(wrap->ChildCount() == 2u);
    CHECK(FindLabel(wrap->ChildAt(0), "Count Up") != nullptr);
    CHECK(FindLabel(wrap->ChildAt(1), "Count Down") != nullptr);
    CHECK(Describe(bench.source, bench.source.FindKey(PreviewRow)).filterText ==
          StringView("Count Up CountUp Count Down Lower Lowers the count by one."));

    // 도움말이 없으면 툴팁은 버튼 글이다.
    String toolTip(bench.fixture.allocator);
    REQUIRE(wrap->ChildAt(0)->GetToolTipText(toolTip).IsOk());
    CHECK(toolTip.View() == StringView("Count Up"));
    REQUIRE(wrap->ChildAt(1)->GetToolTipText(toolTip).IsOk());
    CHECK(toolTip.View() == StringView("Lowers the count by one."));
}

// 배치 함수가 더한 행보다 앞이고, 배치 함수가 숨긴 범주에는 버튼도 없다.
TEST(InspectorButtons_LeadLayoutRowsAndHideWithThem) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle probe = bench.fixture.MakeProbe<InspectorButtonComponent>();
    REQUIRE(!probe.IsNull());
    InspectorSource& source = bench.source;
    const InspectorInstanceLayout own[] = {
        {.type = GeneratedType<InspectorButtonComponent>::Id(),
         .customize = CustomizeButtons::CreateStatic(&LayoutOwnRows)}};
    source.SetInstanceLayouts(own);
    const ObjectHandle targets[] = {probe};
    REQUIRE(source.SetTargets(bench.fixture.Targets(targets)).IsOk());
    const uint64 preview = source.FindKey("InspectorButtonComponent/Preview");
    REQUIRE(preview != 0u);
    CHECK(source.ChildKey(preview, 0) == source.FindKey(PreviewRow));
    CHECK(source.ChildKey(preview, 1) == source.FindKey("InspectorButtonComponent/Preview/Own"));
    const uint64 build = source.FindKey(BuildGroup);
    REQUIRE(source.ChildCount(build) == 3u);
    CHECK(source.ChildKey(build, 0) == source.FindKey(BuildRow));
    CHECK(source.ChildKey(build, 1) ==
          source.FindKey("InspectorButtonComponent/Preview/OwnGrouped"));
    CHECK(source.ChildKey(build, 2) == source.FindKey(BuildsField));

    const InspectorInstanceLayout hiding[] = {
        {.type = GeneratedType<InspectorButtonComponent>::Id(),
         .customize = CustomizeButtons::CreateStatic(&LayoutHideTools)}};
    source.SetInstanceLayouts(hiding);
    REQUIRE(source.Rebuild().IsOk());
    CHECK(source.FindKey(ToolsRow) == 0u);
    CHECK(source.FindKey(ExtraRow) == 0u);
    CHECK(source.FindKey(PreviewRow) != 0u);
    CHECK(source.FindKey("InspectorButtonComponent/Tools") == 0u);
}

// 누르기는 모든 대상을 부르고 실행 취소 하나로 돌아온다. 파생의 재정의가 돈다.
TEST(InspectorButtons_PressCallsEveryTarget) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    Fixture& fixture = bench.fixture;
    const ObjectHandle first = fixture.MakeProbe<InspectorButtonComponent>();
    const ObjectHandle second = fixture.MakeProbe<InspectorButtonChildComponent>();
    REQUIRE(!first.IsNull());
    REQUIRE(!second.IsNull());
    const ObjectHandle targets[] = {first, second};
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());

    CHECK(bench.PressIn(PreviewRow, "Count Up"));
    CHECK(bench.PressesOf(first) == 1);
    CHECK(bench.PressesOf(second) == 1);
    REQUIRE(fixture.History().Undo().IsOk());
    CHECK(bench.PressesOf(first) == 0);
    CHECK(bench.PressesOf(second) == 0);

    CHECK(bench.PressIn(BuildRow, "Build"));
    CHECK(bench.BuildsOf(first) == 1);
    CHECK(bench.BuildsOf(second) == 10);

    // 섞어 고르면 공통 타입의 버튼만, 파생만 고르면 파생의 버튼도 있다.
    CHECK(bench.source.FindKey("InspectorButtonComponent/Child") == 0u);
    const ObjectHandle child[] = {second};
    REQUIRE(bench.source.SetTargets(fixture.Targets(child)).IsOk());
    CHECK(bench.PressIn("InspectorButtonChildComponent/Child/EditorButtons", "Child Only"));
    CHECK(bench.BuildsOf(second) == 110);
}

// Actor 보기에 나온 선언 컴포넌트의 버튼은 컴포넌트를, Actor의 버튼은 Actor를 부른다.
TEST(InspectorButtons_DeclaredComponentPressesItself) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    Fixture& fixture = bench.fixture;
    auto actor = fixture.world->SpawnActor<InspectorButtonActor>();
    REQUIRE(actor.IsOk());
    ObjectHandle part;
    const auto actorPresses = [&]() noexcept {
        int32 out = -1;
        (void)fixture.world->With<InspectorButtonActor>(actor.Value(),
                                                        [&](InspectorButtonActor& value) noexcept {
                                                            out = value.actorPresses;
                                                            part = value.Part();
                                                            return Result<void>::Success();
                                                        });
        return out;
    };
    REQUIRE(actorPresses() == 0);
    REQUIRE(!part.IsNull());

    InspectorClassLayouts layouts(fixture.allocator);
    REQUIRE(editor::RegisterDefaultClassLayouts(layouts).IsOk());
    bench.source.SetClassLayouts(&layouts);
    const ObjectHandle targets[] = {actor.Value()};
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());

    CHECK(bench.PressIn("InspectorButtonActor/Preview/part/EditorButtons", "Count Up"));
    CHECK(bench.PressesOf(part) == 1);
    CHECK(actorPresses() == 0);
    CHECK(bench.PressIn("InspectorButtonActor/Preview/EditorButtons", "Press Actor"));
    CHECK(actorPresses() == 1);
    CHECK(bench.PressesOf(part) == 1);
    CHECK(bench.PressIn("InspectorButtonActor/Preview/part/EditorButtons|Build", "Build"));
    CHECK(bench.BuildsOf(part) == 1);
}

// 폭이 모자라면 버튼이 다음 줄로 넘어가고 행도 그만큼 높아진다. 한 줄이면 위아래 여백을 더해도 행의
// 최소 높이 그대로이고, 여러 줄이면 첫 줄 위와 끝 줄 아래에 여백이 남는다.
TEST(InspectorButtons_WrapAndGrowTheRow) {
    ViewBench bench;
    REQUIRE(bench.ready);
    InspectorView& view = *bench.view;
    // 첫 프레임부터 한 줄로 잰다(여러 줄로 쟀다 돌아오면 아래 행이 밀린다).
    REQUIRE(bench.Settle(WideArea, 1));
    const float firstField = TopOf(FindLabel(&view, "Presses"));
    REQUIRE(bench.Settle(WideArea, SettleFrames));
    CHECK(FindButton(&view, "Count Up") != nullptr);
    CHECK(TopOf(FindButton(&view, "Count Up")) >= 0);
    CHECK(TopOf(FindButton(&view, "Count Up")) == TopOf(FindButton(&view, "Count Down")));
    REQUIRE(FindLabel(&view, "Presses") != nullptr);
    const float wideField = TopOf(FindLabel(&view, "Presses"));
    CHECK(firstField == wideField);
    const uint64 row = view.FindField(PreviewRow).Key();
    REQUIRE(row != 0u);
    const ui::Element* line = view.Grid()->RowElement(row);
    REQUIRE(line != nullptr);
    CHECK(line->GetGeometry().size.y == ui::PropertyGridRowMinHeight);

    REQUIRE(bench.Settle(NarrowArea, SettleFrames));
    const ui::Button* lower = FindButton(&view, "Count Down");
    REQUIRE(lower != nullptr);
    CHECK(TopOf(lower) > TopOf(FindButton(&view, "Count Up")));
    REQUIRE(FindLabel(&view, "Presses") != nullptr);
    const float narrowField = TopOf(FindLabel(&view, "Presses"));
    CHECK(narrowField > wideField);
    CHECK(narrowField >= TopOf(lower) + lower->GetGeometry().size.y);
    line = view.Grid()->RowElement(row);
    REQUIRE(line != nullptr);
    const float lineTop = TopOf(line);
    const float lineBottom = lineTop + line->GetGeometry().size.y;
    CHECK(TopOf(FindButton(&view, "Count Up")) >= lineTop + 3.0f);
    CHECK(lineBottom >= TopOf(lower) + lower->GetGeometry().size.y + 3.0f);
}

// 누른 뒤와 실행 취소 뒤에 보기의 값 칸이 새 값을 보인다. 검색은 버튼 글과 도움말로 줄을 찾는다.
TEST(InspectorButtons_ViewFollowsPressAndSearch) {
    ViewBench bench;
    REQUIRE(bench.ready);
    InspectorView& view = *bench.view;
    REQUIRE(bench.Settle(WideArea, SettleFrames));
    const uint64 field = view.FindField(PressesField).Key();
    const uint64 row = view.FindField(PreviewRow).Key();
    REQUIRE(field != 0u);
    REQUIRE(row != 0u);
    const auto shown = [&]() noexcept {
        const auto* box = FindElement<ui::NumericEntryBox>(view.Grid()->RowElement(field));
        return box != nullptr && box->Value().HasValue() ? *box->Value() : -1.0;
    };
    CHECK(shown() == 0.0);
    CHECK(Press(FindButton(&view, "Count Up")));
    REQUIRE(bench.Settle(WideArea, SettleFrames));
    CHECK(shown() == 1.0);
    REQUIRE(bench.bench.fixture.commands.Undo({.document = bench.bench.fixture.document->Id()})
                .IsSuccess());
    REQUIRE(bench.Settle(WideArea, SettleFrames));
    CHECK(shown() == 0.0);

    const StringView found[] = {"Count Down", "lowers the"};
    for (const StringView text : found) {
        REQUIRE(view.Grid()->SetSearchText(text).IsOk());
        CHECK(view.Grid()->IsItemVisible(row));
        CHECK(!view.Grid()->IsItemVisible(field));
    }

    REQUIRE(view.Grid()->SetSearchText("Presses").IsOk());
    CHECK(!view.Grid()->IsItemVisible(row));
    CHECK(view.Grid()->IsItemVisible(field));
}

// 읽기 전용 문서의 줄은 꺼진다. 편집 명령이 없는 보기에는 버튼이 없다.
TEST(InspectorButtons_ReadOnlyAndNoCommands) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    Fixture& fixture = bench.fixture;
    const ObjectHandle probe = fixture.MakeProbe<InspectorButtonComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle targets[] = {probe};
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());
    const uint64 row = bench.source.FindKey(PreviewRow);
    REQUIRE(row != 0u);
    CHECK(Describe(bench.source, row).enabled);
    fixture.document->SetReadOnly(true);
    CHECK(!Describe(bench.source, row).enabled);
    fixture.document->SetReadOnly(false);

    REQUIRE(
        bench.source.SetTargets({.document = fixture.document.Get(), .objects = targets}).IsOk());
    CHECK(bench.source.FindKey(PreviewRow) == 0u);
    CHECK(bench.source.FindKey(PressesField) != 0u);
    CHECK(bench.source.RootCount() == 1u);
}

// 실패는 되돌리고 알린다. 다른 편집이 열려 있으면 거부하고 알린다. 성공은 알리지 않는다.
TEST(InspectorButtons_FailureNotifications) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    Fixture& fixture = bench.fixture;
    const ObjectHandle probe = fixture.MakeProbe<InspectorButtonComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle targets[] = {probe};
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());

    // 알림이 없는 보기는 로그만 남긴다.
    CHECK(bench.PressIn(ExtraRow, "Reject"));
    CHECK(bench.PressesOf(probe) == 0);

    NoticeWindow window(fixture.allocator, bench.shaper);
    REQUIRE(window.ready);
    bench.source.SetNotifications(&window.notifications);
    CHECK(bench.PressIn(PreviewRow, "Count Up"));
    CHECK(bench.PressesOf(probe) == 1);
    CHECK(window.list->Count() == 0u);

    CHECK(bench.PressIn(ExtraRow, "Reject"));
    CHECK(bench.PressesOf(probe) == 1);
    CHECK(window.LastIs(1, "Reject failed", "Error: InvalidArgument."));

    auto opened = fixture.History().Begin("Other");
    REQUIRE(opened.IsOk());
    CHECK(bench.PressIn(PreviewRow, "Count Up"));
    CHECK(bench.PressesOf(probe) == 1);
    CHECK(window.LastIs(2, "Count Up failed", "Another edit is still in progress."));
    CHECK(fixture.History().Cancel(opened.Value()).IsOk());
}

// 원인 문구는 오류 코드가 아니라 실패한 단계로 고른다. 되돌리지 못했으면 그 사실을 덧붙인다.
TEST(InspectorButtons_FailureCauses) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    NoticeWindow window(bench.fixture.allocator, bench.shaper);
    REQUIRE(window.ready);
    struct CauseCase {
        editor::ButtonPressFailure failure;
        ErrorCode error;
        StringView text;
    };
    using editor::ButtonPressFailure;
    const CauseCase cases[] = {
        {ButtonPressFailure::OpenEdit, ErrorCode::Busy, "The function left an edit open."},
        {ButtonPressFailure::Returned, ErrorCode::Busy, "Error: Busy."},
        {ButtonPressFailure::Record, ErrorCode::PermissionDenied,
         "An object the button uses or changes cannot be saved."},
        {ButtonPressFailure::Returned, ErrorCode::PermissionDenied, "Error: PermissionDenied."},
        {ButtonPressFailure::Stopped, ErrorCode::Unsupported,
         "The function tried a change that editor buttons do not support."},
        {ButtonPressFailure::Returned, ErrorCode::Unsupported, "Error: Unsupported."},
        {ButtonPressFailure::Stopped, ErrorCode::DependencyFailed,
         "The function stopped with an error."},
        {ButtonPressFailure::Record, ErrorCode::OutOfMemory, "Error: OutOfMemory."},
    };
    editor::ButtonPressResult pressed;
    pressed.command.status = editor::CommandStatus::Failed;
    const Text label = Text::FromValue("Run");
    for (const CauseCase& cause : cases) {
        pressed.failure = cause.failure;
        pressed.command.error = cause.error;
        // 목록이 여는 알림 수에 매이지 않게 하나씩 본다.
        NoticeWindow one(bench.fixture.allocator, bench.shaper);
        REQUIRE(one.ready);
        editor::NotifyFailedButton(bench.fixture.allocator, &one.notifications, label, "Run",
                                   pressed);
        CHECK(one.LastIs(1, "Run failed", cause.text));
    }

    pressed.reverted = false;
    editor::NotifyFailedButton(bench.fixture.allocator, &window.notifications, label, "Run",
                               pressed);
    CHECK(window.LastIs(1, "Run failed",
                        "Error: OutOfMemory. Some changed values could not be restored."));
}

// 원본이 다시 짓거나 사라진 뒤에 남은 버튼은 아무 일도 하지 않는다.
TEST(InspectorButtons_StaleButtonsDoNothing) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    Fixture& fixture = bench.fixture;
    const ObjectHandle probe = fixture.MakeProbe<InspectorButtonComponent>();
    REQUIRE(!probe.IsNull());
    const ObjectHandle targets[] = {probe};
    REQUIRE(bench.source.SetTargets(fixture.Targets(targets)).IsOk());
    const SharedPtr<ui::Element> old = bench.Row(PreviewRow);
    REQUIRE(FindButton(old.Get(), "Count Up") != nullptr);
    REQUIRE(bench.source.Rebuild().IsOk());
    (void)Press(FindButton(old.Get(), "Count Up"));
    CHECK(bench.PressesOf(probe) == 0);
    CHECK(bench.PressIn(PreviewRow, "Count Up"));
    CHECK(bench.PressesOf(probe) == 1);

    SharedPtr<ui::Element> left;
    {
        InspectorSource gone(fixture.allocator);
        gone.SetValueEditors(&bench.editors, InspectorUiContext{.shaper = bench.shaper,
                                                                .fontSize = ui::SmallFontSize});
        REQUIRE(gone.SetTargets(fixture.Targets(targets)).IsOk());
        auto made =
            gone.MakeWholeRowElement(Describe(gone, gone.FindKey(PreviewRow)), fixture.allocator);
        REQUIRE(made.IsOk());
        left = made.Value();
    }

    REQUIRE(FindButton(left.Get(), "Count Up") != nullptr);
    (void)Press(FindButton(left.Get(), "Count Up"));
    CHECK(bench.PressesOf(probe) == 1);
}

// World 문서가 아니면 컴포넌트의 버튼은 없고, 다른 객체(에셋과 설정)의 버튼은 있다.
TEST(InspectorButtons_OutsideAWorld) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    Fixture& fixture = bench.fixture;
    const ObjectHandle probe = fixture.MakeProbe<InspectorButtonComponent>();
    REQUIRE(!probe.IsNull());
    if (!fixture.types.Acquire(TypeIdOf<EditorButtonTarget>())) {
        REQUIRE(generated::ReflectionTestFixtures::RegisterModuleTypes(fixture.modules).IsOk());
    }

    ObjectRegistry& registry = fixture.document->History().Registry();
    const ObjectAccessContext& access = fixture.document->History().Access();
    auto asset =
        registry.NewObject<EditorButtonTarget>(access, TypeIdOf<EditorButtonTarget>(), {}, {});
    REQUIRE(asset.IsOk());
    editor::RegistryEditing editing(fixture.allocator, registry, access);
    OutsideDocument document(fixture.allocator, editing);

    const ObjectHandle component[] = {probe};
    REQUIRE(bench.source
                .SetTargets(
                    {.document = &document, .commands = &fixture.commands, .objects = component})
                .IsOk());
    CHECK(bench.source.FindKey(PreviewRow) == 0u);
    CHECK(bench.source.FindKey(PressesField) != 0u);

    const ObjectHandle object[] = {asset.Value().Handle()};
    REQUIRE(
        bench.source
            .SetTargets({.document = &document, .commands = &fixture.commands, .objects = object})
            .IsOk());
    // 필드가 없는 객체라 버튼만 보인다(범주 없는 버튼과 Preview|Build).
    CHECK(bench.source.RootCount() == 2u);
    CHECK(bench.source.FindKey("EditorButtonTarget/Editor Button Target/EditorButtons") != 0u);
    CHECK(bench.source.FindKey("EditorButtonTarget/Preview/EditorButtons|Build") != 0u);
    bench.source.ClearTargets();
}

// 하위 묶음에 넣는 행의 규칙과, 필드 없는 새 묶음이다.
TEST(InspectorButtons_FieldGroupRules) {
    ButtonBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle probe = bench.fixture.MakeProbe<InspectorButtonComponent>();
    REQUIRE(!probe.IsNull());
    const InspectorInstanceLayout rules[] = {
        {.type = GeneratedType<InspectorButtonComponent>::Id(),
         .customize = CustomizeButtons::CreateStatic(&LayoutGroupRules)}};
    bench.source.SetInstanceLayouts(rules);
    const ObjectHandle targets[] = {probe};
    REQUIRE(bench.source.SetTargets(bench.fixture.Targets(targets)).IsOk());
    const uint64 inner = bench.source.FindKey("InspectorButtonComponent/Preview|New|Inner");
    REQUIRE(inner != 0u);
    REQUIRE(bench.source.ChildCount(inner) == 1u);
    CHECK(bench.source.ChildKey(inner, 0) ==
          bench.source.FindKey("InspectorButtonComponent/Preview/Deep"));
}

} // namespace inspector_button_tests_file

#endif
