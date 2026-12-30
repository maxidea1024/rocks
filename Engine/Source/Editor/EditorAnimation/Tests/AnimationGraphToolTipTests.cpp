#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMachineTestBench.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <Base/InitializerList.h>
#include <Core/Text/StringBuilder.h>
#include <GraphView/GraphNodeToolTip.h>
#include <Localization/TextContext.h>
#include <NodeGraph/GraphOwnership.h>

// 상태 기계 노드의 툴팁 시험이다(Docs/Design/AnimationGraph 21.8절, 25.2절).
namespace animation_graph_tooltip_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

void Print(const Text& text, StringBuilder<>& out) noexcept {
    auto shown = ResolveText(text, TextContextSnapshot::Source());
    CHECK(shown && out.TryAppend(shown ? shown.Value().value.View() : StringView("?")));
}

// 툴팁의 글을 "제목|줄|!경고 줄|[그림의 글]"로 쓴다. 툴팁이 없으면 "None"이다.
String PrintToolTip(const GraphPinPresenter& presenter, const nodegraph::GraphReadView& view,
                    const nodegraph::GraphNode& node, Allocator& allocator,
                    Guid* picture = nullptr) noexcept {
    GraphNodeToolTip tip(allocator);
    StringBuilder<> out(allocator);
    const auto described = presenter.DescribeNodeToolTip(view, node, tip);
    CHECK(described);
    if (!described || !described.Value()) {
        CHECK(out.TryAppend("None"));
    } else {
        Print(tip.title, out);
        for (const GraphNodeToolTipLine& line : tip.lines) {
            CHECK(out.TryAppend(line.isWarning ? "|!" : "|"));
            Print(line.text, out);
        }

        if (!tip.thumbnailLabel.IsEmpty()) {
            CHECK(out.TryAppend("|["));
            Print(tip.thumbnailLabel, out);
            CHECK(out.TryAppend("]"));
        }
    }

    if (picture != nullptr) {
        *picture = tip.thumbnailGraph;
    }

    String text(allocator);
    CHECK(text.TryAppend(out.View()));
    return text;
}

struct ToolTipBench : MachineWindowBench {
    // 보이는 그래프의 노드가 가진 툴팁이다.
    bool Shows(Guid node, StringView expected) noexcept {
        auto read = Canvas().Model()->Read();
        if (!read) {
            return false;
        }

        const nodegraph::GraphReadView view = read.Value().View();
        const nodegraph::Graph* const graph = view.FindGraph(Canvas().Graph());
        const nodegraph::GraphNode* const found =
            graph != nullptr ? view.FindNode(*graph, node) : nullptr;
        if (found == nullptr || !Canvas().PinPresenter()) {
            return false;
        }

        const String text =
            PrintToolTip(*Canvas().PinPresenter(), view, *found, screen.allocator, &picture);
        return text.View() == expected;
    }

    // node가 가진 role 그래프다.
    Guid Owned(Guid node, AnimationGraphRole role) noexcept {
        auto read = Canvas().Model()->Read();
        const nodegraph::Graph* const graph =
            read ? nodegraph::FindOwnedGraph(read.Value().Document(), node,
                                             static_cast<uint32>(role))
                 : nullptr;
        return graph != nullptr ? graph->id : Guid{};
    }

    bool SetTransition(Guid node, const TransitionValues& values) noexcept {
        return SetProperties(node, TransitionRecord(screen.allocator, values));
    }

    // 마지막 Shows의 그림이다.
    Guid picture;
};

} // namespace

TEST(EditorAnimation_TransitionToolTips) {
    ToolTipBench bench;
    REQUIRE(bench.OpenMachine());
    const Guid walk = bench.AddState("Walk", {200, 0});
    const Guid run = bench.AddState("Run", {600, 0});
    REQUIRE(!(walk == Guid{}) && !(run == Guid{}));
    const Guid first = bench.Go(walk, run);
    const Guid second = bench.Go(walk, run);
    const Guid back = bench.Go(run, walk);
    REQUIRE(!(first == Guid{}) && !(second == Guid{}) && !(back == Guid{}));

    // 다른 상태에서 나가는 전이의 우선순위는 상관없다.
    REQUIRE(bench.SetTransition(back, {.priority = 9}));
    CHECK(bench.Shows(first, "Walk to Run|Never (no condition)"));
    CHECK(bench.picture == bench.Owned(first, AnimationGraphRole::Condition));
    CHECK(!(bench.picture == Guid{}));
    CHECK(bench.Shows(back, "Run to Walk|Never (no condition)"));

    REQUIRE(bench.SetTransition(second, {.priority = 2}));
    CHECK(bench.Shows(first, "Walk to Run (Priority 1)|Never (no condition)"));
    CHECK(bench.Shows(second, "Walk to Run (Priority 2)|Never (no condition)"));

    // 자동 전이와 끈 전이에는 그림이 없다.
    REQUIRE(bench.SetTransition(second, {.automatic = true}));
    CHECK(bench.Shows(second, "Walk to Run|Automatic") && bench.picture == Guid{});
    REQUIRE(bench.SetTransition(second, {.automatic = true, .disabled = true}));
    CHECK(bench.Shows(second, "Walk to Run|Disabled") && bench.picture == Guid{});
}

// 자동 전이의 조건 그래프에 이어진 것이 있으면 알린다.
TEST(EditorAnimation_TransitionToolTipIgnoredCondition) {
    ToolTipBench bench;
    REQUIRE(bench.OpenMachine());
    const Guid walk = bench.AddState("Walk", {200, 0});
    const Guid run = bench.AddState("Run", {600, 0});
    const Guid transition = bench.Go(walk, run);
    REQUIRE(!(transition == Guid{}) && bench.DoubleClick(transition));
    REQUIRE(bench.AddFromMenu("Not", {-300, 0}));
    REQUIRE(bench.Connect(bench.FindNode("Animation.Not"), "Result",
                          bench.FindNode(AnimationConditionOutputNodeKey), "Result"));
    REQUIRE(bench.graphWindow->Navigator().GoToParent() && bench.Frame());
    CHECK(bench.Shows(transition, "Walk to Run|not false"));
    REQUIRE(bench.SetTransition(transition, {.automatic = true}));
    CHECK(bench.Shows(transition, "Walk to Run|Automatic|!The condition graph is ignored"));
}

TEST(EditorAnimation_StateToolTips) {
    ToolTipBench bench;
    REQUIRE(bench.OpenMachine());
    const Guid machineGraph = bench.Canvas().Graph();
    const Guid walk = bench.AddState("Walk", {200, 0});
    const Guid fork = bench.Add("Junction", {600, 0});
    REQUIRE(!(walk == Guid{}) && !(fork == Guid{}));
    REQUIRE(bench.SetName(fork, AnimationStateJunctionNodeKey, "Fork"));
    CHECK(bench.Shows(walk, "Walk|[Walk state]"));
    CHECK(bench.picture == bench.Owned(walk, AnimationGraphRole::State));
    CHECK(!(bench.picture == Guid{}));
    CHECK(bench.Shows(fork, "Fork|[Fork junction]"));
    CHECK(bench.picture == bench.Owned(fork, AnimationGraphRole::Condition));
    CHECK(bench.Shows(bench.FindNode(AnimationStateEntryNodeKey), "None"));

    REQUIRE(bench.graphWindow->Navigator().GoToParent() && bench.Frame());
    const Guid machine = bench.FindNode(AnimationStateMachineNodeKey);
    REQUIRE(bench.SetName(machine, AnimationStateMachineNodeKey, "Moves"));
    CHECK(bench.Shows(machine, "Moves") && bench.picture == machineGraph);
    CHECK(bench.Shows(bench.FindNode(AnimationOutputNodeKey), "None"));
}

TEST(EditorAnimation_AliasToolTips) {
    PresenterScene scene;
    REQUIRE(scene.ready);
    constexpr usize StateCount = 12;
    Array<Guid> states(scene.allocator);
    for (usize index = 0; index < StateCount; ++index) {
        StringBuilder<> name(scene.allocator);
        REQUIRE(name.TryAppendFormat("S{}", index));
        const Guid state =
            scene.Add(AnimationStateNodeKey,
                      NameRecord(scene.nodes, scene.allocator, AnimationStateNodeKey, name.View()));
        REQUIRE(states.TryPushBack(Guid(state)));
    }

    // 이름이 없는 별칭은 종류의 이름으로 보인다.
    const auto alias = [&](usize count) noexcept {
        return scene.Add(AnimationStateAliasNodeKey,
                         AliasRecord(scene.allocator, states.View().Left(count)));
    };
    const Guid none = alias(0);
    const Guid two = alias(2);
    const Guid ten = alias(10);
    const Guid eleven = alias(11);
    const Guid all = alias(StateCount);
    AnimationGraphPresenter presenter(scene.allocator, scene.nodes.Documents().Catalog());
    (void)presenter.Update(scene.View(), MachineGraph);
    const auto shows = [&](Guid node, StringView expected) noexcept {
        return PrintToolTip(presenter, scene.View(), scene.Node(node), scene.allocator).View() ==
               expected;
    };
    CHECK(shows(none, "State Alias"));
    CHECK(shows(two, "State Alias|S0|S1"));
    CHECK(shows(ten, "State Alias|S0|S1|S2|S3|S4|S5|S6|S7|S8|S9"));
    CHECK(shows(eleven, "State Alias|S0|S1|S2|S3|S4|S5|S6|S7|S8|S9|and 1 more state"));
    CHECK(shows(all, "State Alias|S0|S1|S2|S3|S4|S5|S6|S7|S8|S9|and 2 more states"));
}

// 이어지지 않은 전이와 읽을 수 없는 전이도 툴팁이 뜬다.
TEST(EditorAnimation_BrokenTransitionToolTips) {
    PresenterScene scene;
    REQUIRE(scene.ready);
    const Guid loose = scene.AddTransition({});
    Array<uint8> bytes(scene.allocator);
    REQUIRE(bytes.TryResize(3));
    const Guid broken = scene.Add(AnimationStateTransitionNodeKey, bytes);
    AnimationGraphPresenter presenter(scene.allocator, scene.nodes.Documents().Catalog());
    (void)presenter.Update(scene.View(), MachineGraph);
    for (const Guid& node : {loose, broken}) {
        GraphNodeToolTip tip(scene.allocator);
        const auto described = presenter.DescribeNodeToolTip(scene.View(), scene.Node(node), tip);
        CHECK(described && described.Value() && !tip.title.IsEmpty());
        // 조건 그래프가 없다.
        CHECK(tip.thumbnailGraph == Guid{});
    }
}

// 작은 그림의 캔버스는 자기 처리기를 쓴다.
TEST(EditorAnimation_PresenterSiblings) {
    PresenterScene scene;
    REQUIRE(scene.ready);
    (void)scene.AddTransition({.disabled = true});
    AnimationGraphPresenter presenter(scene.allocator, scene.nodes.Documents().Catalog());
    CHECK(presenter.HasNodeToolTips() && presenter.Update(scene.View(), MachineGraph));
    const auto sibling = presenter.MakeSibling(scene.allocator);
    REQUIRE(sibling && sibling.Value());
    CHECK(sibling.Value().Get() != &presenter);
    // 앞의 것이 읽은 것을 물려받지 않는다.
    CHECK(sibling.Value()->Update(scene.View(), MachineGraph));
}

} // namespace animation_graph_tooltip_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
