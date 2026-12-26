#include "GraphCanvasTestBench.h"

#include <GraphView/GraphHideUnrelated.h>
#include <GraphView/GraphNodeElement.h>
#include <GraphView/GraphWireLook.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// 관련 없는 노드 흐리게 하기 시험이다(Docs/Design/MaterialEditor 13.3절 MED59–MED61): 양쪽 끝까지
// 가는 순회, 늘 또렷한 종류, Focus Whole Chain, 주석, 연결선 색, 잠금, 관련 노드 고르기, 끌 때.

using namespace rocks;

namespace graph_hide_unrelated_tests_file {

using namespace rocks::nodegraph;
using namespace rocks::nodegraph_test;
using editor::GraphCanvas;
using editor::GraphHideUnrelated;
using editor::GraphWireLook;
using editor::test::CanvasBench;

namespace {

// 표본의 연결: ParamA → Add.A, ParamB → Reroute → Add.B, Add → Toggle, ParamA → Dynamic,
// Sequence → StepA·StepB, Unknown → Defaults.
constexpr Guid SampleNodes[] = {SampleParamA,   SampleParamB,  SampleAdd,     SampleReroute,
                                SampleSequence, SampleStepA,   SampleStepB,   SampleToggle,
                                SampleDefaults, SampleDynamic, SampleUnknown, SampleCollapsedNode};

struct HideBench {
    // clear는 늘 또렷한 노드 종류다.
    explicit HideBench(bool clearsToggle = true) noexcept : hide(bench.env.allocator) {
        // 주석이 ParamA의 왼쪽 위만 감싼다.
        CommentBox& comment = bench.sample.layout.graphs[0].comments[0];
        comment.position = {95, -30};
        comment.size = {10, 20};
        const Name clear[] = {clearsToggle ? bench.env.typeToggle : bench.env.typeAdd};
        ok = bench.Make() && hide.Start(bench.canvas, clear);
    }

    ~HideBench() noexcept {
        hide.Stop();
    }

    void Select(std::initializer_list<Guid> nodes) noexcept {
        Array<Guid> chosen(bench.env.allocator);
        for (const Guid& node : nodes) {
            (void)chosen.TryPushBack(node);
        }

        bench.canvas->SetSelection(chosen.View());
    }

    // 또렷한 노드가 clear와 같은지다.
    bool ShowsOnly(std::initializer_list<Guid> clear) noexcept {
        if (!bench.Paint()) {
            return false;
        }

        for (const Guid& node : SampleNodes) {
            bool isClear = false;
            for (const Guid& candidate : clear) {
                isClear = isClear || candidate == node;
            }

            const auto* element = bench.canvas->FindNodeElement(node);
            const float expected = isClear ? 1.0f : editor::GraphFadedOpacity;
            if (element == nullptr || bench.canvas->IsFaded(node) == isClear ||
                element->GetRenderOpacity() != expected) {
                return false;
            }
        }

        return true;
    }

    bool ShowsAll() noexcept {
        for (const Guid& node : SampleNodes) {
            if (bench.canvas->IsFaded(node)) {
                return false;
            }
        }

        return !bench.canvas->IsFaded(SampleComment);
    }

    bool Selects(std::initializer_list<Guid> nodes) noexcept {
        if (bench.canvas->Selection().Count() != nodes.size()) {
            return false;
        }

        for (const Guid& node : nodes) {
            if (!bench.canvas->IsSelected(node)) {
                return false;
            }
        }

        return true;
    }

    bool Connect(const GraphEdge& edge, bool connects) noexcept {
        GraphCommandList list(bench.env.allocator);
        const Result<void> added =
            connects ? list.Connect(SampleMain, edge) : list.Disconnect(SampleMain, edge);
        return added && bench.model->Execute(list, Text::FromValue("Edge")).IsSuccess();
    }

    CanvasBench bench;
    GraphHideUnrelated hide;
    bool ok = false;
};

} // namespace

TEST(GraphView_HideUnrelatedFollowsBothSides) {
    HideBench test;
    REQUIRE(test.ok);
    test.Select({SampleParamB});
    test.hide.Update();
    CHECK(test.ShowsAll());

    test.hide.SetHiding(true);
    test.hide.Update();
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleAdd, SampleToggle}));
    // ParamA는 관련이 없어 그 주석도 흐리다.
    CHECK(test.bench.canvas->IsFaded(SampleComment));

    test.Select({SampleAdd});
    test.hide.Update();
    CHECK(test.ShowsOnly({SampleParamA, SampleParamB, SampleReroute, SampleAdd, SampleToggle}));
    CHECK(!test.bench.canvas->IsFaded(SampleComment));
}

// 고른 노드가 없거나 늘 또렷한 노드만 고르면 아무것도 흐리지 않는다.
TEST(GraphView_HideUnrelatedNeedsANode) {
    HideBench test;
    REQUIRE(test.ok);
    test.hide.SetHiding(true);
    test.hide.Update();
    CHECK(test.ShowsAll());

    test.Select({SampleParamB});
    test.hide.Update();
    CHECK(!test.ShowsAll());

    const Guid comments[] = {SampleComment};
    test.bench.canvas->SetSelection({}, comments);
    test.hide.Update();
    CHECK(test.ShowsAll());

    test.Select({SampleToggle});
    test.hide.Update();
    CHECK(test.ShowsAll());
}

TEST(GraphView_HideUnrelatedFocusesChain) {
    HideBench test;
    REQUIRE(test.ok);
    test.hide.SetHiding(true);
    test.hide.SetFocusesChain(true);
    test.Select({SampleParamB});
    test.hide.Update();
    // Add의 다른 입력도 관련 있다. ParamA의 다른 출력(Dynamic)은 아니다.
    CHECK(test.ShowsOnly({SampleParamA, SampleParamB, SampleReroute, SampleAdd, SampleToggle}));

    test.hide.SetFocusesChain(false);
    test.hide.Update();
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleAdd, SampleToggle}));
}

// 늘 또렷한 노드는 순회가 지나가지 않는다.
TEST(GraphView_HideUnrelatedStopsAtClearNodes) {
    HideBench test(false);
    REQUIRE(test.ok);
    test.hide.SetHiding(true);
    test.hide.SetFocusesChain(true);
    test.Select({SampleParamB});
    test.hide.Update();
    // Add와 Defaults는 같은 종류라 늘 또렷하다. Add 너머의 ParamA와 Toggle은 흐리다.
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleAdd, SampleDefaults}));
}

TEST(GraphView_HideUnrelatedWires) {
    HideBench test;
    REQUIRE(test.ok);
    const TestEnv& env = test.bench.env;
    const GraphEdge related = MakeEdge(SampleReroute, env.pinOut, SampleAdd, env.pinB);
    const GraphEdge half = MakeEdge(SampleParamA, env.pinValue, SampleAdd, env.pinA);
    GraphCanvas& canvas = *test.bench.canvas;
    const Optional<GraphWireLook> before = canvas.PaintedWireLook(half);
    const Optional<GraphWireLook> relatedBefore = canvas.PaintedWireLook(related);
    REQUIRE(before && relatedBefore);
    REQUIRE(!(before->color == editor::GraphInactiveWireColor));

    test.hide.SetHiding(true);
    test.Select({SampleParamB});
    test.hide.Update();
    REQUIRE(test.bench.Paint());
    CHECK(canvas.PaintedWireLook(half)->color == editor::GraphInactiveWireColor);
    CHECK(canvas.PaintedWireLook(related)->color == relatedBefore->color);

    // 노드를 다시 만들어도 흐림이 남는다.
    canvas.SetPinVisibility(editor::GraphPinVisibility::HideNoConnection);
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleAdd, SampleToggle}));
    CHECK(canvas.PaintedWireLook(half)->color == editor::GraphInactiveWireColor);

    test.hide.SetHiding(false);
    test.hide.Update();
    CHECK(test.ShowsAll());
    REQUIRE(test.bench.Paint());
    CHECK(canvas.PaintedWireLook(half)->color == before->color);
}

// 연결을 바꾸면 다시 계산한다. 잠그면 그대로고, 풀면 따라간다.
TEST(GraphView_HideUnrelatedLocks) {
    HideBench test;
    REQUIRE(test.ok);
    const TestEnv& env = test.bench.env;
    const GraphEdge edge = MakeEdge(SampleReroute, env.pinOut, SampleAdd, env.pinB);
    test.hide.SetHiding(true);
    test.Select({SampleParamB});
    test.hide.Update();
    REQUIRE(test.Connect(edge, false));
    test.hide.Update();
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleToggle}));

    test.hide.SetLocked(true);
    test.Select({SampleSequence});
    test.hide.Update();
    REQUIRE(test.Connect(edge, true));
    test.hide.Update();
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleToggle}));

    test.hide.SetLocked(false);
    test.hide.Update();
    CHECK(test.ShowsOnly({SampleSequence, SampleStepA, SampleStepB, SampleToggle}));
}

// 잠근 채 켜면 그때 고른 노드로 한 번 계산하고 멈춘다.
TEST(GraphView_HideUnrelatedLockedFirst) {
    HideBench test;
    REQUIRE(test.ok);
    test.Select({SampleParamB});
    test.hide.SetLocked(true);
    test.hide.SetHiding(true);
    test.hide.Update();
    CHECK(test.hide.IsLocked());
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleAdd, SampleToggle}));

    test.Select({SampleSequence});
    test.hide.Update();
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleAdd, SampleToggle}));
}

// 캔버스의 모델을 바꾸면 옛 모델의 흐린 노드를 잊는다.
TEST(GraphView_HideUnrelatedForgetsTheOldModel) {
    HideBench test;
    REQUIRE(test.ok);
    test.Select({SampleParamB});
    test.hide.SetHiding(true);
    test.hide.Update();
    CHECK(!test.ShowsAll());
    REQUIRE(test.bench.canvas->SetModel({}));
    CHECK(test.ShowsAll());
}

TEST(GraphView_HideUnrelatedSelectsRelated) {
    HideBench test;
    REQUIRE(test.ok);
    const TestEnv& env = test.bench.env;
    test.hide.SetHiding(true);
    test.hide.SetSelectsRelated(true);
    test.Select({SampleParamB});
    test.hide.Update();
    // Focus Whole Chain이 꺼져 있으면 고르지 않는다.
    CHECK(test.Selects({SampleParamB}));

    test.hide.SetFocusesChain(true);
    test.hide.Update();
    CHECK(test.Selects({SampleParamA, SampleParamB, SampleReroute, SampleAdd}));

    // 넓힌 선택에서 다시 넓히지 않는다. 처음에 고른 것에서 다시 센다.
    REQUIRE(test.Connect(MakeEdge(SampleReroute, env.pinOut, SampleAdd, env.pinB), false));
    test.hide.Update();
    CHECK(test.Selects({SampleParamB, SampleReroute}));
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleToggle}));

    // 잠근 동안에는 선택만 넓어진다.
    test.hide.SetLocked(true);
    test.Select({SampleSequence});
    test.hide.Update();
    CHECK(test.Selects({SampleSequence, SampleStepA, SampleStepB}));
    CHECK(test.ShowsOnly({SampleParamB, SampleReroute, SampleToggle}));
}

// 끄면 옵션도 꺼진다. 멈춘 뒤에는 흐린 것이 없고 다시 시작할 수 있다.
TEST(GraphView_HideUnrelatedStops) {
    HideBench test;
    REQUIRE(test.ok);
    test.hide.SetHiding(true);
    test.hide.SetLocked(true);
    test.hide.SetFocusesChain(true);
    test.hide.SetSelectsRelated(true);
    test.hide.SetHiding(false);
    CHECK(!test.hide.IsLocked());
    CHECK(!test.hide.FocusesChain());
    CHECK(!test.hide.SelectsRelated());

    test.hide.SetHiding(true);
    test.Select({SampleParamB});
    test.hide.Update();
    CHECK(!test.ShowsAll());
    CHECK(test.hide.Start(test.bench.canvas, {}).Error() == ErrorCode::AlreadyExists);
    test.hide.Stop();
    test.hide.Stop();
    CHECK(test.ShowsAll());
    CHECK(test.hide.Start(test.bench.canvas, {}));
}

} // namespace graph_hide_unrelated_tests_file
