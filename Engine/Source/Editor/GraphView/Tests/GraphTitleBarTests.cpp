#include "GraphNavigationTestBench.h"

#include <GraphView/GraphTitleBar.h>
#include <TestSupport/Test.h>
#include <ToolElements/Controls/Breadcrumb.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Layout/VerticalStack.h>

// 그래프 이동 줄의 시험이다(Docs/Design/NodeGraph 11.4.20절 GD-V156): 경로, 이름이 바뀜, 단추,
// 지나온 길 목록, 초점, 좁은 폭.

using namespace rocks;

namespace graph_title_bar_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphHistoryDirection;
using editor::GraphTitleBar;
using editor::test::MenuRowAt;
using editor::test::NavigationBench;

namespace {

constexpr StringView DocumentName = "ABP_Hero";
constexpr float NarrowWidth = 150;

struct TitleBarBench {
    TitleBarBench() noexcept {
        ok = Setup();
    }

    ~TitleBarBench() noexcept {
        if (bar) {
            bar->SetNavigator(nullptr);
        }
    }

    bool Setup() noexcept {
        if (!test.ok) {
            return false;
        }

        Allocator& allocator = test.bench.env.allocator;
        auto made = SharedPtr<GraphTitleBar>::TryMake(allocator, allocator,
                                                      SharedPtr<ui::TextShaper>(test.bench.shaper));
        auto column = SharedPtr<ui::VerticalStack>::TryMake(allocator, allocator);
        if (!made || !column || !made.Value()->Initialize() ||
            !test.bench.root->RemoveChild(*test.bench.canvas) ||
            !column.Value()->TryAddSlot(made.Value(), {}) ||
            !column.Value()->TryAddSlot(test.bench.canvas, {.rule = ui::StackSizeRule::Fill}) ||
            !test.bench.root->TryAddChild(column.Value())) {
            return false;
        }

        bar = made.Value();
        bar->SetNavigator(&test.navigator);
        bar->SetDocumentName(Text::FromValue(DocumentName));
        return Paint();
    }

    bool Paint() noexcept {
        bar->Update();
        return test.bench.Paint();
    }

    bool Press(ui::Button* button) noexcept {
        return button->PerformAccessibleAction(ui::AccessibleAction::Invoke, {}) && Paint();
    }

    bool CrumbIs(usize index, StringView text) const noexcept {
        return index < bar->Trail()->CrumbCount() && bar->Trail()->CrumbText(index) == text;
    }

    NavigationBench test;
    SharedPtr<GraphTitleBar> bar;
    bool ok = false;
};

} // namespace

TEST(GraphView_TitleBarShowsTheTrail) {
    TitleBarBench title;
    REQUIRE(title.ok);
    CHECK(title.bar->Initialize().Error() == ErrorCode::AlreadyExists);
    CHECK(title.bar->Trail()->CrumbCount() == 1u && title.CrumbIs(0, DocumentName));
    CHECK(!title.bar->BackButton()->IsEnabled() && !title.bar->ForwardButton()->IsEnabled());

    REQUIRE(title.test.navigator.Open(MachineFold) && title.Paint());
    CHECK(title.bar->Trail()->CrumbCount() == 4u);
    CHECK(title.CrumbIs(1, "Machine") && title.CrumbIs(2, "State") && title.CrumbIs(3, "Fold"));
    CHECK(title.bar->BackButton()->IsEnabled() && !title.bar->ForwardButton()->IsEnabled());

    REQUIRE(title.test.Rename(MachineGraph, "Locomotion") && title.Paint());
    CHECK(title.CrumbIs(1, "Locomotion"));
    title.bar->SetDocumentName({});
    REQUIRE(title.Paint());
    CHECK(title.CrumbIs(0, "Graph") && title.bar->Trail()->CrumbCount() == 4u);

    // 조각을 누르면 그 그래프이고 초점은 캔버스다.
    title.bar->Trail()->ClickCrumb(1);
    REQUIRE(title.Paint());
    CHECK(title.test.IsAt(MachineGraph) && title.bar->Trail()->CrumbCount() == 2u);
    CHECK(title.test.bench.app.GetFocus(0).Get() == title.test.bench.canvas.Get());

    title.bar->SetNavigator(nullptr);
    REQUIRE(title.Paint());
    CHECK(title.bar->Trail()->CrumbCount() == 0u && !title.bar->BackButton()->IsEnabled());
    CHECK(title.bar->OpenHistoryMenu(GraphHistoryDirection::Back).Error() == ErrorCode::NotReady);
}

TEST(GraphView_TitleBarHistory) {
    TitleBarBench title;
    REQUIRE(title.ok);
    CHECK(!title.bar->OpenHistoryMenu(GraphHistoryDirection::Back));
    CHECK(title.bar->OpenedHistoryMenu() == nullptr);
    REQUIRE(title.test.navigator.Open(MachineGraph) && title.test.navigator.Open(MachineFold) &&
            title.Paint());
    REQUIRE(title.Press(title.bar->BackButton()));
    CHECK(title.test.IsAt(MachineGraph) && title.bar->ForwardButton()->IsEnabled());
    REQUIRE(title.Press(title.bar->ForwardButton()));
    CHECK(title.test.IsAt(MachineFold));

    // 오른쪽 버튼으로 연다. 가까운 것이 위다.
    const ui::Geometry& button = title.bar->BackButton()->GetGeometry();
    const Vec2 at = button.render.Apply(button.size * 0.5f);
    REQUIRE(title.test.bench.Pointer(ui::PointerEventType::Down, at, input::MouseButton::Right) &&
            title.test.bench.Pointer(ui::PointerEventType::Up, at, input::MouseButton::Right));
    REQUIRE(title.bar->OpenedHistoryMenu() != nullptr);
    ui::MenuRow* nearest = MenuRowAt(title.bar->OpenedHistoryMenu(), 0);
    ui::MenuRow* farthest = MenuRowAt(title.bar->OpenedHistoryMenu(), 1);
    REQUIRE(nearest != nullptr && farthest != nullptr);
    CHECK(nearest->LabelText() == "Machine" && farthest->LabelText() == DocumentName);
    farthest->Invoke();
    REQUIRE(title.Paint());
    CHECK(title.test.IsAt(SampleMain) && title.bar->OpenedHistoryMenu() == nullptr);

    // 초점을 두고 Shift+F10이다.
    REQUIRE(title.test.bench.app.SetFocus(0, *title.bar->ForwardButton()));
    REQUIRE(title.test.bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::LeftShift)));
    REQUIRE(title.test.bench.app.RouteKey(0, input::InputEvent::KeyDown(input::Key::F10)));
    REQUIRE(title.bar->OpenedHistoryMenu() != nullptr);
    CHECK(MenuRowAt(title.bar->OpenedHistoryMenu(), 1) != nullptr);
    CHECK(MenuRowAt(title.bar->OpenedHistoryMenu(), 2) == nullptr);
}

// 보던 그래프가 사라진 프레임에도 경로가 비지 않는다. 떠난 뒤에 줄어든다.
TEST(GraphView_TitleBarWhenTheGraphIsRemoved) {
    TitleBarBench title;
    REQUIRE(title.ok && title.test.navigator.Open(MachineGraphA) && title.Paint());
    REQUIRE(title.bar->Trail()->CrumbCount() == 3u);
    GraphCommandList commands(title.test.bench.env.allocator);
    REQUIRE(commands.RemoveNodes(SampleMain, Span<const Guid>(&MachineHost, 1)));
    REQUIRE(title.test.bench.model->Execute(commands, Text::FromValue("Remove")).IsSuccess());
    title.bar->Update();
    CHECK(title.bar->Trail()->CrumbCount() == 3u);
    REQUIRE(title.test.bench.Paint());
    title.bar->Update();
    CHECK(title.bar->Trail()->CrumbCount() == 1u && title.CrumbIs(0, DocumentName));
}

// 문서의 이름과 모델을 한 프레임에 바꿔도 앞 문서의 경로가 남지 않는다.
TEST(GraphView_TitleBarDropsTheOldDocument) {
    TitleBarBench title;
    REQUIRE(title.ok && title.test.navigator.Open(MachineGraph) && title.Paint());
    title.bar->SetDocumentName(Text::FromValue("Other"));
    REQUIRE(title.test.bench.canvas->SetModel({}) && title.Paint());
    CHECK(title.bar->Trail()->CrumbCount() == 0u);
    REQUIRE(title.test.bench.canvas->SetModel(title.test.bench.model) && title.Paint());
    CHECK(title.bar->Trail()->CrumbCount() == 1u && title.CrumbIs(0, "Other"));
}

// 주 그래프의 이름을 주면 문서의 이름 다음에 온다. 둘 다 주 그래프로 간다.
TEST(GraphView_TitleBarMainGraphName) {
    TitleBarBench title;
    REQUIRE(title.ok);
    title.bar->SetMainGraphName(Text::FromValue("Material Graph"));
    REQUIRE(title.test.navigator.Open(MachineGraph) && title.Paint());
    CHECK(title.bar->Trail()->CrumbCount() == 3u && title.CrumbIs(0, DocumentName) &&
          title.CrumbIs(1, "Material Graph") && title.CrumbIs(2, "Machine"));
    title.bar->Trail()->ClickCrumb(1);
    REQUIRE(title.Paint());
    CHECK(title.test.IsAt(SampleMain) && title.bar->Trail()->CrumbCount() == 2u);

    title.bar->SetMainGraphName({});
    REQUIRE(title.Paint());
    CHECK(title.bar->Trail()->CrumbCount() == 1u && title.CrumbIs(0, DocumentName));
}

// 크기는 UE의 제목 줄과 같다: 그림 20에 여백을 더한 단추, 그림 24에 위아래 5를 더한 줄.
TEST(GraphView_TitleBarMetrics) {
    TitleBarBench title;
    REQUIRE(title.ok);
    CHECK(title.bar->BackButton()->GetGeometry().size == (Vec2{34, 30}));
    CHECK(title.bar->ForwardButton()->GetGeometry().size == (Vec2{34, 30}));
    CHECK(title.bar->GetGeometry().size.y >= 38.0f);
    // 두 단추는 맞닿는다.
    const auto back = title.bar->BackButton()->GetGeometry().WindowBounds();
    const auto forward = title.bar->ForwardButton()->GetGeometry().WindowBounds();
    REQUIRE(back && forward);
    CHECK(back.Value().max.x == forward.Value().min.x);
}

// 좁으면 경로만 줄고 단추는 그대로다.
TEST(GraphView_TitleBarNarrow) {
    TitleBarBench title;
    REQUIRE(title.ok && title.test.navigator.Open(MachineFold) && title.Paint());
    const Vec2 size = title.bar->GetGeometry().size;
    REQUIRE(title.bar->Arrange(ui::Geometry::Root({NarrowWidth, size.y}, {})));
    CHECK(title.bar->Trail()->CollapsedCount() > 0u);
    CHECK(title.bar->Trail()->GetGeometry().size.x < NarrowWidth);
    CHECK(title.bar->ForwardButton()->GetGeometry().size.x >=
          title.bar->ForwardButton()->GetDesiredSize().x);
}

} // namespace graph_title_bar_tests_file
