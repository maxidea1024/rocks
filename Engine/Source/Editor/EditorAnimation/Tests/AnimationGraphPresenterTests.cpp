#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/AnimationGraphNodeIcons.h"
#include "AnimationGraphMachineTestBench.h"

#include <AnimationGraph/Nodes/AnimationTransitionMode.h>

// 상태 기계 그래프의 노드마다 달라지는 모양과 두 번 누르기의 시험이다
// (Docs/Design/AnimationGraph 25.2절).
namespace animation_graph_presenter_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

// 앞의 것이 이긴다: Custom, 자동, Inertial, 보통 화살표.
TEST(EditorAnimation_TransitionLooks) {
    PresenterScene scene;
    REQUIRE(scene.ready);
    const Guid plain = scene.AddTransition({});
    const Guid inertial = scene.AddTransition({.mode = AnimationTransitionMode::Inertial});
    const Guid automatic =
        scene.AddTransition({.mode = AnimationTransitionMode::Inertial, .automatic = true});
    const Guid custom =
        scene.AddTransition({.mode = AnimationTransitionMode::Custom, .automatic = true});
    const Guid disabled = scene.AddTransition({.priority = -4, .disabled = true});
    AnimationGraphPresenter presenter(scene.allocator, scene.nodes.Documents().Catalog());
    CHECK(presenter.Update(scene.View(), MachineGraph));

    GraphNodePresentation look = scene.Look(presenter, plain);
    CHECK(look.icon == icons::AnimationTransition && look.badge.IsNull());
    CHECK(!look.translucent && look.order == 1);
    look = scene.Look(presenter, inertial);
    CHECK(look.icon == icons::AnimationTransitionInertial && look.badge.IsNull());
    look = scene.Look(presenter, automatic);
    CHECK(look.icon == icons::AnimationTransition);
    CHECK(look.badge == icons::AnimationTransitionAutomaticBadge);
    look = scene.Look(presenter, custom);
    CHECK(look.icon == icons::AnimationTransition);
    CHECK(look.badge == icons::AnimationTransitionGraphBadge);
    look = scene.Look(presenter, disabled);
    CHECK(look.translucent && look.order == -4 && look.badge.IsNull());
}

// 속성을 적지 않은 전이는 기본값이고, 읽을 수 없는 전이는 보통 화살표다.
TEST(EditorAnimation_TransitionLooksWithoutProperties) {
    PresenterScene scene;
    REQUIRE(scene.ready);
    const Guid empty = scene.Add(AnimationStateTransitionNodeKey, Array<uint8>(scene.allocator));
    Array<uint8> bytes(scene.allocator);
    REQUIRE(bytes.TryResize(3));
    const Guid broken = scene.Add(AnimationStateTransitionNodeKey, bytes);
    const Guid after = scene.AddTransition({.priority = 7});
    AnimationGraphPresenter presenter(scene.allocator, scene.nodes.Documents().Catalog());
    CHECK(presenter.Update(scene.View(), MachineGraph));
    CHECK(scene.Look(presenter, empty).order == 1);
    const GraphNodePresentation look = scene.Look(presenter, broken);
    CHECK(look.icon == icons::AnimationTransition && look.badge.IsNull());
    CHECK(!look.translucent && look.order == 0);
    CHECK(scene.Look(presenter, after).order == 7);
}

// 모양이 달라질 때만 노드를 다시 채우게 한다.
TEST(EditorAnimation_TransitionLooksTellChanges) {
    PresenterScene scene;
    REQUIRE(scene.ready);
    AnimationGraphPresenter presenter(scene.allocator, scene.nodes.Documents().Catalog());
    CHECK(!presenter.Update(scene.View(), MachineGraph));
    const Guid transition = scene.AddTransition({});
    CHECK(presenter.Update(scene.View(), MachineGraph));
    CHECK(!presenter.Update(scene.View(), MachineGraph));

    // 모양과 상관없는 노드다.
    (void)scene.Add(AnimationStateEntryNodeKey, Array<uint8>(scene.allocator));
    CHECK(!presenter.Update(scene.View(), MachineGraph));

    scene.document.graphs[0].nodes[0].properties.bytes =
        TransitionRecord(scene.allocator, {.disabled = true});
    CHECK(presenter.Update(scene.View(), MachineGraph));
    CHECK(scene.Look(presenter, transition).translucent);

    // 없는 그래프로 바꾸면 앞의 것을 버린다.
    CHECK(presenter.Update(scene.View(), Guid{9, 9}));
    CHECK(!scene.Look(presenter, transition).translucent);
}

TEST(EditorAnimation_AliasRelatesItsStates) {
    PresenterScene scene;
    REQUIRE(scene.ready);
    const Array<uint8> none(scene.allocator);
    const Guid idle = scene.Add(AnimationStateNodeKey, none);
    (void)scene.Add(AnimationStateNodeKey, none);
    const Guid alias =
        scene.Add(AnimationStateAliasNodeKey, AliasRecord(scene.allocator, {&idle, 1}));
    Array<uint8> bytes(scene.allocator);
    REQUIRE(bytes.TryResize(3));
    const Guid broken = scene.Add(AnimationStateAliasNodeKey, bytes);
    AnimationGraphPresenter presenter(scene.allocator, scene.nodes.Documents().Catalog());
    (void)presenter.Update(scene.View(), MachineGraph);

    Array<Guid> related(scene.allocator);
    REQUIRE(presenter.CollectRelatedNodes(scene.View(), scene.Node(alias), related));
    CHECK(related.Size() == 1 && related[0] == idle);
    related.Clear();
    CHECK(presenter.CollectRelatedNodes(scene.View(), scene.Node(broken), related));
    CHECK(presenter.CollectRelatedNodes(scene.View(), scene.Node(idle), related));
    CHECK(related.IsEmpty());
}

// 창의 캔버스가 전이의 설정을 따라가고 실행 취소하면 돌아간다.
TEST(EditorAnimation_GraphWindowShowsTransitions) {
    MachineWindowBench bench;
    REQUIRE(bench.OpenMachine());
    const Guid idle = bench.Add("State", {200, 0});
    const Guid run = bench.Add("State", {600, 0});
    REQUIRE(!(idle == Guid{}) && !(run == Guid{}) && !(idle == run));
    REQUIRE(bench.Connect(idle, "Out", run, "In"));
    const Guid transition = bench.FindNode(AnimationStateTransitionNodeKey);
    const GraphNodeElement* element = bench.Canvas().FindNodeElement(transition);
    REQUIRE(element != nullptr);
    CHECK(element->Content().form == GraphNodeForm::Link);
    CHECK(element->Content().presentation.icon == icons::AnimationTransition);
    CHECK(bench.Canvas().FindNodeElement(idle)->Content().form == GraphNodeForm::Border);

    REQUIRE(
        bench.SetProperties(transition, TransitionRecord(bench.screen.allocator,
                                                         {.automatic = true, .disabled = true})));
    element = bench.Canvas().FindNodeElement(transition);
    REQUIRE(element != nullptr);
    CHECK(element->Content().presentation.badge == icons::AnimationTransitionAutomaticBadge);
    CHECK(element->Content().presentation.translucent);

    REQUIRE(bench.Canvas().Model()->Undo().IsSuccess() && bench.Frame());
    element = bench.Canvas().FindNodeElement(transition);
    REQUIRE(element != nullptr);
    CHECK(element->Content().presentation.badge.IsNull());
    CHECK(!element->Content().presentation.translucent);

    // 창을 닫으면 캔버스가 노드 등록부를 쓰는 것을 놓는다.
    const SharedPtr<AnimationGraphWindow> window = bench.graphWindow;
    bench.CloseContent();
    CHECK(!window->Canvas()->PinPresenter());
}

TEST(EditorAnimation_GraphWindowOpensMachineNodes) {
    MachineWindowBench bench;
    REQUIRE(bench.OpenMachine());
    const Guid machine = bench.Canvas().Graph();
    const Guid idle = bench.Add("State", {200, 0});
    const Guid run = bench.Add("State", {600, 0});
    const Guid alias = bench.Add("State Alias", {200, 300});
    REQUIRE(!(idle == Guid{}) && !(run == Guid{}) && !(alias == Guid{}));
    REQUIRE(bench.Connect(idle, "Out", run, "In"));

    // 입구와 아무것도 가리키지 않는 별칭은 할 일이 없다.
    REQUIRE(bench.DoubleClick(bench.FindNode(AnimationStateEntryNodeKey)) &&
            bench.DoubleClick(alias));
    CHECK(bench.Canvas().Graph() == machine && bench.Canvas().IsSelected(alias));

    // 상태 하나를 가리키는 별칭은 그 상태를 고르고 보인다.
    REQUIRE(bench.SetProperties(alias, AliasRecord(bench.screen.allocator, {&run, 1})));
    REQUIRE(bench.DoubleClick(alias));
    CHECK(bench.Canvas().Graph() == machine);
    CHECK(bench.Canvas().IsSelected(run) && bench.Canvas().Selection().Count() == 1);
    CHECK(bench.Canvas().IsNodeInView(run));

    const Guid both[] = {idle, run};
    REQUIRE(bench.SetProperties(alias, AliasRecord(bench.screen.allocator, both)));
    REQUIRE(bench.DoubleClick(alias));
    CHECK(bench.Canvas().IsSelected(alias));

    // 상태는 상태 그래프로, 전이는 조건 그래프로 들어간다. 자동 전이도 그렇다.
    REQUIRE(bench.DoubleClick(idle));
    CHECK(!(bench.FindNode(AnimationOutputNodeKey) == Guid{}));
    REQUIRE(bench.graphWindow->Navigator().GoToParent() && bench.Frame());
    const Guid transition = bench.FindNode(AnimationStateTransitionNodeKey);
    REQUIRE(bench.SetProperties(transition,
                                TransitionRecord(bench.screen.allocator, {.automatic = true})));
    REQUIRE(bench.DoubleClick(transition));
    CHECK(!(bench.FindNode(AnimationConditionOutputNodeKey) == Guid{}));
    CHECK(bench.window.notices == 0);
}

} // namespace animation_graph_presenter_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
