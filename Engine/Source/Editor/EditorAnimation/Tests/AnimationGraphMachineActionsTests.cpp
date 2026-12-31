#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphMachineTestBench.h"

#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 상태 기계의 노드 메뉴 명령 시험이다(Docs/Design/AnimationGraph 25.4절). 도구의 시험은
// AnimationStateMachineEditsTests.cpp에 있다.
namespace animation_graph_machine_actions_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;

namespace {

constexpr StringView CreateSelf = "Create Self Transition";
constexpr StringView Reverse = "Reverse Transition";
constexpr StringView Enable = "Enable Transition";
constexpr StringView Disable = "Disable Transition";
constexpr StringView EditBlend = "Edit Blend Graph";

struct MachineActionsBench : MachineWindowBench {
    // 상태 Walk와 Run, 그 사이의 전이가 있는 상태 기계를 연다.
    bool OpenStates() noexcept {
        if (!OpenMachine()) {
            return false;
        }

        machine = Canvas().Graph();
        walk = AddState("Walk", {200, 0});
        run = AddState("Run", {600, 0});
        transition = Go(walk, run);
        return !(walk == Guid{}) && !(run == Guid{}) && !(transition == Guid{});
    }

    ui::CommandList& Commands() noexcept {
        return *content.commands;
    }

    bool Select(Span<const Guid> nodes) noexcept {
        Canvas().CloseContextMenu();
        Canvas().SetSelection(nodes);
        return Frame() && Canvas().Selection().Count() == nodes.Size();
    }

    bool Run(Span<const Guid> nodes, Guid command) noexcept {
        return Select(nodes) && Commands().IsEnabled(command) && Commands().Execute(command) &&
               Settle();
    }

    // nodes를 고르고 첫 노드의 메뉴를 연다.
    bool OpenNode(Span<const Guid> nodes) noexcept {
        return Select(nodes) && Canvas().OpenNodeContextMenu(nodes[0], {}).IsOk() && Frame();
    }

    ui::MenuRow* Row(StringView label) noexcept {
        return BlendWindowBench::FindRow(Canvas().OpenedContextMenu(), label);
    }

    // 열린 메뉴에 있는 상태 기계의 명령이 expected와 같은지다.
    template <class... Labels>
    bool Offers(const Labels&... expected) noexcept {
        const StringView all[] = {CreateSelf, Reverse, Enable, Disable, EditBlend};
        bool same = true;
        for (const StringView label : all) {
            const bool isExpected = (... || (label == StringView(expected)));
            same = same && (Row(label) != nullptr) == isExpected;
        }

        return same;
    }

    bool SetTransition(Guid node, const TransitionValues& values) noexcept {
        return SetProperties(node, TransitionRecord(screen.allocator, values));
    }

    bool IsFaint(Guid node) noexcept {
        const GraphNodeElement* const element = Canvas().FindNodeElement(node);
        return element != nullptr && element->Content().presentation.translucent;
    }

    // node가 from에서 to로 가는지다.
    bool Goes(Guid from, Guid node, Guid to) noexcept {
        bool isFrom = false;
        bool isTo = false;
        CHECK(ReadShown([&](const nodegraph::Graph& graph) noexcept {
            for (const nodegraph::GraphEdge& edge : graph.edges) {
                isFrom = isFrom || (edge.fromNode == from && edge.toNode == node);
                isTo = isTo || (edge.fromNode == node && edge.toNode == to);
            }
        }));
        return isFrom && isTo;
    }

    Guid machine;
    Guid walk;
    Guid run;
    Guid transition;
};

} // namespace

// 메뉴에는 고른 노드로 할 수 있는 것만 있다.
TEST(EditorAnimation_MachineActionsMenu) {
    MachineActionsBench bench;
    REQUIRE(bench.OpenStates());
    REQUIRE(bench.OpenNode({&bench.walk, 1}));
    CHECK(bench.Offers(CreateSelf));
    REQUIRE(bench.OpenNode({&bench.transition, 1}));
    CHECK(bench.Offers(Reverse, Disable));
    const Guid entry = bench.FindNode(AnimationStateEntryNodeKey);
    REQUIRE(bench.OpenNode({&entry, 1}));
    CHECK(bench.Offers());

    const Guid mixed[] = {bench.walk, bench.transition};
    REQUIRE(bench.OpenNode(mixed));
    CHECK(bench.Offers());

    // 켜진 것과 끈 것이 섞이면 둘 다 있다.
    const Guid off = bench.Go(bench.run, bench.walk);
    REQUIRE(bench.SetTransition(off, {.mode = AnimationTransitionMode::Custom, .disabled = true}));
    REQUIRE(bench.OpenNode({&off, 1}));
    CHECK(bench.Offers(Reverse, Enable, EditBlend));
    const Guid both[] = {bench.transition, off};
    REQUIRE(bench.OpenNode(both));
    CHECK(bench.Offers(Reverse, Enable, Disable));

    // 상태 기계가 아닌 그래프의 노드에는 없다.
    REQUIRE(bench.graphWindow->Navigator().GoToParent() && bench.Frame());
    const Guid machine = bench.FindNode(AnimationStateMachineNodeKey);
    REQUIRE(bench.OpenNode({&machine, 1}));
    CHECK(bench.Offers());
}

TEST(EditorAnimation_MachineActionsDisable) {
    MachineActionsBench bench;
    REQUIRE(bench.OpenStates());
    const Guid back = bench.Go(bench.run, bench.walk);
    const Guid both[] = {bench.transition, back};
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Run(both, AnimationGraphEditorDisableTransitionCommand));
    CHECK(bench.UndoCount() == undos + 1);
    CHECK(bench.IsFaint(bench.transition) && bench.IsFaint(back));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorDisableTransitionCommand));

    REQUIRE(bench.Run({&back, 1}, AnimationGraphEditorEnableTransitionCommand));
    CHECK(bench.IsFaint(bench.transition) && !bench.IsFaint(back));
    REQUIRE(bench.Undo() && bench.Undo());
    CHECK(!bench.IsFaint(bench.transition) && !bench.IsFaint(back));
}

TEST(EditorAnimation_MachineActionsSelfTransition) {
    MachineActionsBench bench;
    REQUIRE(bench.OpenStates());
    const usize nodes = bench.NodeCount();
    const usize undos = bench.UndoCount();
    const Guid both[] = {bench.walk, bench.run};
    REQUIRE(bench.Run(both, AnimationGraphEditorCreateSelfTransitionCommand));
    // 상태마다 별칭과 전이다.
    CHECK(bench.NodeCount() == nodes + 4 && bench.UndoCount() == undos + 1);
    CHECK(!(bench.FindNode(AnimationStateAliasNodeKey) == Guid{}));
    REQUIRE(bench.Undo());
    CHECK(bench.NodeCount() == nodes);
    CHECK(bench.window.notices == 0);

    const Guid mixed[] = {bench.walk, bench.transition};
    REQUIRE(bench.Select(mixed));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorCreateSelfTransitionCommand));
}

TEST(EditorAnimation_MachineActionsReverse) {
    MachineActionsBench bench;
    REQUIRE(bench.OpenStates());
    REQUIRE(bench.Goes(bench.walk, bench.transition, bench.run));
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Run({&bench.transition, 1}, AnimationGraphEditorReverseTransitionCommand));
    CHECK(bench.Goes(bench.run, bench.transition, bench.walk));
    CHECK(bench.UndoCount() == undos + 1 && bench.Canvas().IsSelected(bench.transition));
    REQUIRE(bench.Undo());
    CHECK(bench.Goes(bench.walk, bench.transition, bench.run));
}

// 전이 그래프가 없으면 만들고 들어간다. 있으면 문서를 고치지 않고 들어간다.
TEST(EditorAnimation_MachineActionsEditBlendGraph) {
    MachineActionsBench bench;
    REQUIRE(bench.OpenStates());
    REQUIRE(bench.Select({&bench.transition, 1}));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorEditBlendGraphCommand));
    REQUIRE(bench.SetTransition(bench.transition, {.mode = AnimationTransitionMode::Custom}));
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Run({&bench.transition, 1}, AnimationGraphEditorEditBlendGraphCommand));
    const Guid blend = bench.Canvas().Graph();
    CHECK(!(blend == bench.machine) && bench.UndoCount() == undos + 1);
    CHECK(!(bench.FindNode(AnimationTransitionSourceNodeKey) == Guid{}));

    REQUIRE(bench.graphWindow->Navigator().GoBack() && bench.Frame());
    CHECK(bench.Canvas().Graph() == bench.machine);
    REQUIRE(bench.Run({&bench.transition, 1}, AnimationGraphEditorEditBlendGraphCommand));
    CHECK(bench.Canvas().Graph() == blend && bench.UndoCount() == undos + 1);
    CHECK(bench.window.notices == 0);
}

// 읽기 전용이면 고치는 명령은 꺼진다. 이미 있는 전이 그래프는 볼 수 있다.
TEST(EditorAnimation_MachineActionsReadOnly) {
    MachineActionsBench bench;
    REQUIRE(bench.OpenStates());
    const Guid empty = bench.Go(bench.run, bench.walk);
    REQUIRE(bench.SetTransition(bench.transition, {.mode = AnimationTransitionMode::Custom}) &&
            bench.SetTransition(empty, {.mode = AnimationTransitionMode::Custom}));
    REQUIRE(bench.Run({&bench.transition, 1}, AnimationGraphEditorEditBlendGraphCommand));
    REQUIRE(bench.graphWindow->Navigator().GoBack() && bench.Frame());
    AssetDocument* const document = bench.editing.FindDocument(bench.graphAsset);
    REQUIRE(document != nullptr);
    document->SetReadOnly(true);
    REQUIRE(bench.Settle() && bench.OpenNode({&bench.transition, 1}));
    CHECK(bench.Offers(Reverse, Disable, EditBlend));
    REQUIRE(bench.Row(Reverse) != nullptr && bench.Row(EditBlend) != nullptr);
    CHECK(!bench.Row(Reverse)->IsEnabled() && !bench.Row(Disable)->IsEnabled());
    CHECK(bench.Row(EditBlend)->IsEnabled());
    REQUIRE(bench.Select({&empty, 1}));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorEditBlendGraphCommand));
    REQUIRE(bench.Select({&bench.walk, 1}));
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorCreateSelfTransitionCommand));
    document->SetReadOnly(false);
}

} // namespace animation_graph_machine_actions_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
