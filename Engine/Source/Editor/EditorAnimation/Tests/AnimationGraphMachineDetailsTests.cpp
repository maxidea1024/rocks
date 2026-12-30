#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphDetailsTestBench.h"

#include <AnimationGraph/AnimationGraphRole.h>
#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Core/Text/StringBuilder.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <NodeGraph/GraphOwnership.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <UiFramework/Controls/Button.h>
#include <UiFramework/Controls/CheckBox.h>
#include <UiFramework/Controls/CheckState.h>

// 전이와 별칭의 Details 시험이다(Docs/Design/AnimationGraph 25.6절).
namespace animation_graph_machine_details_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_details_test_support;

namespace {

constexpr StringView Transition = "Transition";
constexpr StringView Blend = "Blend Settings";
constexpr StringView Notifications = "Notifications";
constexpr StringView Alias = "State Alias";

// 별칭의 상태 줄 하나다. check는 MachineDetailsBench::Check의 글이다.
struct StateLine {
    StringView name;
    StringView check;
};

struct MachineDetailsBench : DetailsBench {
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

    bool ShowNodes(Span<const Guid> nodes) noexcept {
        Canvas().CloseContextMenu();
        Canvas().SetSelection(nodes);
        return Settle() && ShowsNodes();
    }

    bool SetTransition(Guid node, const TransitionValues& values) noexcept {
        return SetProperties(node, TransitionRecord(screen.allocator, values)) && Settle();
    }

    // node가 가진 role 그래프다. 없으면 0이다.
    Guid Owned(Guid node, AnimationGraphRole role) noexcept {
        auto read = Canvas().Model()->Read();
        const nodegraph::Graph* const graph =
            read ? nodegraph::FindOwnedGraph(read.Value().Document(), node,
                                             static_cast<uint32>(role))
                 : nullptr;
        return graph != nullptr ? graph->id : Guid{};
    }

    bool HasBlendGraph(Guid node) noexcept {
        return !(Owned(node, AnimationGraphRole::Transition) == Guid{});
    }

    // 확인란을 누른다.
    bool Toggle(StringView category, StringView tag) noexcept {
        const SharedPtr<ui::Element> cell = Cell(category, tag);
        return Press(Part<ui::CheckBox>(cell)) && Settle();
    }

    // 확인란이 켜졌으면 "x", 꺼졌으면 "-", 섞였으면 "?"다. 고칠 수 없으면 뒤에 "!"가 붙는다.
    StringView Check(StringView category, StringView tag) noexcept {
        const SharedPtr<ui::Element> cell = Cell(category, tag);
        const ui::CheckBox* const box = Part<ui::CheckBox>(cell);
        if (box == nullptr) {
            return "none";
        }

        const ui::CheckState state = box->GetState();
        const StringView shown = state == ui::CheckState::Checked     ? StringView("x!")
                                 : state == ui::CheckState::Unchecked ? StringView("-!")
                                                                      : StringView("?!");
        return IsUsable(*box) ? shown.SliceBytes(0, 1) : shown;
    }

    // 별칭의 상태 줄이 차례대로 expected인지다.
    template <usize Count>
    bool ListsStates(const StateLine (&expected)[Count]) noexcept {
        StringBuilder<> tag(screen.allocator);
        for (usize index = 0; index <= Count; ++index) {
            tag.Clear();
            CHECK(tag.TryAppendFormat("State{}", index));
            if (index == Count) {
                return !HasRow(Alias, tag.View());
            }

            if (!rows.IsNamed(rows.Row(Alias, tag.View()), expected[index].name) ||
                Check(Alias, tag.View()) != expected[index].check) {
                return false;
            }
        }

        return true;
    }

    // 별칭에 적힌 상태가 expected인지다.
    bool Stores(Guid alias, Span<const Guid> expected) noexcept {
        Array<Guid> states(screen.allocator);
        CHECK(ReadShown([&](const nodegraph::Graph& graph) noexcept {
            for (const nodegraph::GraphNode& each : graph.nodes) {
                if (!(each.id == alias)) {
                    continue;
                }

                auto reader = OpenAnimationNodeProperties(
                    *registration.Nodes().Documents().Catalog().Find(each.type),
                    each.properties.bytes.View(), screen.allocator);
                CHECK(reader && reader.Value().ReadGuidArray("states", states));
            }
        }));
        bool same = states.Size() == expected.Size();
        for (usize index = 0; same && index < expected.Size(); ++index) {
            same = states[index] == expected[index];
        }

        return same;
    }

    Guid machine;
    Guid walk;
    Guid run;
    Guid transition;
};

} // namespace

// 쓰지 않는 값은 방식마다 감춘다.
TEST(EditorAnimation_TransitionDetailsRows) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenStates() && bench.ShowNode(bench.transition));
    CHECK(bench.HasRow(Transition, "priority") && !bench.HasRow(Transition, "disabled"));
    CHECK(bench.rows.IsNamed(bench.rows.Row(Transition, "Enabled"), "Enabled"));
    CHECK(bench.rows.IsNamed(bench.rows.Row(Transition, "mode"), "Blend Logic"));
    CHECK(bench.HasRow(Transition, "automatic") &&
          !bench.HasRow(Transition, "automaticTriggerTime"));
    CHECK(bench.HasRow(Notifications, "startedEvent"));
    CHECK(!bench.HasRow(Transition, "BlendGraph") && !bench.HasRow(Transition, "Junction"));
    const auto shows = [&](bool easing, bool curve, bool profile) noexcept {
        return bench.HasRow(Blend, "duration") && bench.HasRow(Blend, "easing") == easing &&
               bench.HasRow(Blend, "customCurve") == curve &&
               bench.HasRow(Blend, "boneProfile") == profile;
    };
    CHECK(shows(true, false, true));

    REQUIRE(bench.WriteMode(AnimationTransitionMode::Inertial));
    CHECK(shows(false, false, true));
    REQUIRE(bench.WriteMode(AnimationTransitionMode::Custom));
    CHECK(shows(true, false, false) && bench.HasRow(Transition, "BlendGraph"));

    REQUIRE(bench.SetTransition(bench.transition, {.automatic = true}));
    CHECK(bench.HasRow(Transition, "automaticTriggerTime"));
    CHECK(!bench.HasRow(Transition, "BlendGraph") && shows(true, false, true));
    CHECK(bench.window.notices == 0);
}

// 문서에는 끈 것을 적고 화면에는 켠 것을 보인다. 여러 전이면 함께 바꾼다.
TEST(EditorAnimation_TransitionDetailsEnabled) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenStates());
    const Guid back = bench.Go(bench.run, bench.walk);
    REQUIRE(!(back == Guid{}) && bench.ShowNode(bench.transition));
    CHECK(bench.Check(Transition, "Enabled") == "x");
    const usize undos = bench.UndoCount();
    REQUIRE(bench.Toggle(Transition, "Enabled"));
    CHECK(bench.UndoCount() == undos + 1 && bench.Check(Transition, "Enabled") == "-");

    const Guid both[] = {bench.transition, back};
    REQUIRE(bench.ShowNodes(both));
    CHECK(bench.Check(Transition, "Enabled") == "?");
    // 조건과 단추는 하나를 골랐을 때만 있다.
    CHECK(!bench.HasRow(Transition, "Condition") && bench.HasRow(Transition, "priority"));
    REQUIRE(bench.Toggle(Transition, "Enabled"));
    CHECK(bench.UndoCount() == undos + 2 && bench.Check(Transition, "Enabled") == "x");
    REQUIRE(bench.Undo());
    CHECK(bench.Check(Transition, "Enabled") == "?");
}

// 조건을 말로 보이고, 단추는 조건 그래프로 들어간다.
TEST(EditorAnimation_TransitionDetailsCondition) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenStates() && bench.ShowNode(bench.transition));
    SharedPtr<ui::Element> cell = bench.Cell(Transition, "Condition");
    CHECK(HasText(cell.Get(), "Never (no condition)") && HasText(cell.Get(), "Edit Condition"));
    CHECK(bench.Warns(Transition, "Condition", {}));
    const usize undos = bench.UndoCount();
    REQUIRE(Press(Part<ui::Button>(cell)) && bench.Settle());
    const Guid condition = bench.Canvas().Graph();
    CHECK(condition == bench.Owned(bench.transition, AnimationGraphRole::Condition));
    CHECK(bench.UndoCount() == undos);
    REQUIRE(bench.AddFromMenu("Not", {-300, 0}));
    REQUIRE(bench.Connect(bench.FindNode("Animation.Not"), "Result",
                          bench.FindNode(AnimationConditionOutputNodeKey), "Result"));
    REQUIRE(bench.graphWindow->Navigator().GoBack() && bench.Settle());

    REQUIRE(bench.ShowNode(bench.transition));
    cell = bench.Cell(Transition, "Condition");
    CHECK(!HasText(cell.Get(), "Never (no condition)"));
    CHECK(bench.Warns(Transition, "Condition", {}));
    REQUIRE(bench.SetTransition(bench.transition, {.automatic = true}));
    CHECK(HasText(bench.Cell(Transition, "Condition").Get(), "Automatic"));
    CHECK(bench.Warns(Transition, "Condition", "The condition graph is ignored"));
}

// 분기점으로 가면 섞기와 알림은 분기점에서 나가는 전이의 것이다. 값은 남는다.
TEST(EditorAnimation_TransitionDetailsIntoJunction) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenStates());
    const Guid junction = bench.Add("Junction", {600, 400});
    const Guid into = bench.Go(bench.walk, junction);
    const Guid out = bench.Go(junction, bench.run);
    REQUIRE(!(into == Guid{}) && !(out == Guid{}));
    const auto isShort = [&]() noexcept {
        return bench.HasRow(Transition, "Junction") && !bench.HasRow(Transition, "mode") &&
               bench.rows.Category(Blend) == 0 && bench.rows.Category(Notifications) == 0 &&
               !bench.HasRow(Transition, "BlendGraph");
    };
    REQUIRE(bench.ShowNode(into));
    CHECK(isShort() && bench.HasRow(Transition, "Condition"));
    CHECK(HasText(bench.rows.WholeRow(bench.rows.Row(Transition, "Junction")).Get(),
                  "The transition out of the junction sets the blend and the notifications."));
    REQUIRE(bench.ShowNode(out));
    CHECK(!isShort() && bench.HasRow(Transition, "mode") && bench.HasRow(Blend, "duration"));

    const Guid mixed[] = {into, out};
    REQUIRE(bench.ShowNodes(mixed));
    CHECK(isShort() && !bench.HasRow(Transition, "Condition"));
}

// Custom으로 바꾸면 전이 그래프가 같은 실행 취소 단계에서 생긴다.
TEST(EditorAnimation_TransitionDetailsCustomBlend) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenStates());
    const Guid back = bench.Go(bench.run, bench.walk);
    const Guid made = bench.Go(bench.run, bench.walk);
    REQUIRE(!(back == Guid{}) && !(made == Guid{}) && bench.ShowNode(made));
    REQUIRE(bench.WriteMode(AnimationTransitionMode::Custom) && bench.HasBlendGraph(made));
    const Guid kept = bench.Owned(made, AnimationGraphRole::Transition);
    // 다른 방식으로 바꿔도 만든 그래프는 남는다.
    REQUIRE(bench.WriteMode(AnimationTransitionMode::Standard) && bench.HasBlendGraph(made));

    const Guid all[] = {bench.transition, back, made};
    REQUIRE(bench.ShowNodes(all));
    const usize undos = bench.UndoCount();
    REQUIRE(bench.WriteMode(AnimationTransitionMode::Custom));
    CHECK(bench.UndoCount() == undos + 1 && !bench.HasRow(Transition, "BlendGraph"));
    CHECK(bench.HasBlendGraph(bench.transition) && bench.HasBlendGraph(back));
    CHECK(bench.Owned(made, AnimationGraphRole::Transition) == kept);
    REQUIRE(bench.Undo() && bench.Settle());
    CHECK(!bench.HasBlendGraph(bench.transition) && !bench.HasBlendGraph(back));
    CHECK(bench.HasBlendGraph(made));
    REQUIRE(bench.Redo() && bench.Settle());
    CHECK(bench.HasBlendGraph(bench.transition) && bench.HasBlendGraph(back));

    REQUIRE(bench.ShowNode(made));
    const SharedPtr<ui::Element> cell = bench.Cell(Transition, "BlendGraph");
    CHECK(HasText(cell.Get(), "Edit Blend Graph"));
    REQUIRE(Press(Part<ui::Button>(cell)) && bench.Frame());
    CHECK(bench.Canvas().Graph() == kept && bench.window.notices == 0);
}

// 그래프가 없는 Custom 전이의 단추는 만들고 들어간다. 읽기 전용이면 꺼진다.
TEST(EditorAnimation_TransitionDetailsMissingBlendGraph) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenStates());
    REQUIRE(bench.SetTransition(bench.transition, {.mode = AnimationTransitionMode::Custom}));
    REQUIRE(bench.ShowNode(bench.transition) && !bench.HasBlendGraph(bench.transition));
    const SharedPtr<ui::Element> cell = bench.Cell(Transition, "BlendGraph");
    AssetDocument* const document = bench.editing.FindDocument(bench.graphAsset);
    REQUIRE(document != nullptr);
    document->SetReadOnly(true);
    REQUIRE(bench.Settle());
    CHECK(!Press(Part<ui::Button>(cell)) && bench.Check(Transition, "Enabled") == "x!");
    document->SetReadOnly(false);
    REQUIRE(bench.Settle());
    const usize undos = bench.UndoCount();
    REQUIRE(Press(Part<ui::Button>(bench.Cell(Transition, "BlendGraph"))) && bench.Frame());
    CHECK(bench.HasBlendGraph(bench.transition) && bench.UndoCount() == undos + 1);
    CHECK(bench.Canvas().Graph() == bench.Owned(bench.transition, AnimationGraphRole::Transition));
}

// 상태마다 확인란이 있다. 확인란 하나가 실행 취소 하나다.
TEST(EditorAnimation_AliasDetailsStates) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenStates());
    const Guid alias = bench.Add("State Alias", {600, 400});
    REQUIRE(!(alias == Guid{}) && bench.Settle() && bench.ShowsNodes());
    CHECK(bench.HasRow(Alias, "name") && bench.HasRow(Alias, "allStates"));
    CHECK(!bench.HasRow(Alias, "states") && !bench.HasRow(Alias, "NoStates"));
    CHECK(bench.ListsStates({{"Run", "-"}, {"Walk", "-"}}) &&
          bench.Check(Alias, "SelectAll") == "-");

    const usize undos = bench.UndoCount();
    REQUIRE(bench.Toggle(Alias, "State1"));
    CHECK(bench.Stores(alias, {&bench.walk, 1}) && bench.UndoCount() == undos + 1);
    CHECK(bench.ListsStates({{"Run", "-"}, {"Walk", "x"}}) &&
          bench.Check(Alias, "SelectAll") == "?");
    // 섞였으면 모두 켠다.
    REQUIRE(bench.Toggle(Alias, "SelectAll"));
    const Guid both[] = {bench.walk, bench.run};
    CHECK(bench.Stores(alias, both) && bench.UndoCount() == undos + 2);
    CHECK(bench.ListsStates({{"Run", "x"}, {"Walk", "x"}}) &&
          bench.Check(Alias, "SelectAll") == "x");
    REQUIRE(bench.Toggle(Alias, "SelectAll"));
    CHECK(bench.Stores(alias, {}) && bench.ListsStates({{"Run", "-"}, {"Walk", "-"}}));
    REQUIRE(bench.Undo() && bench.Settle());
    CHECK(bench.ListsStates({{"Run", "x"}, {"Walk", "x"}}));

    // 모두 가리키면 꺼지고 값은 남는다.
    const SharedPtr<ui::Element> row = bench.Cell(Alias, "State0");
    REQUIRE(bench.Toggle(Alias, "allStates"));
    CHECK(bench.ListsStates({{"Run", "x!"}, {"Walk", "x!"}}) &&
          bench.Check(Alias, "SelectAll") == "x!");
    CHECK(!Press(Part<ui::CheckBox>(row)) && bench.Stores(alias, both));
    CHECK(bench.window.notices == 0);
}

// 상태가 바뀌면 줄도 바뀐다. 없어진 상태의 id는 다음에 쓸 때 지운다.
TEST(EditorAnimation_AliasDetailsFollowsTheStates) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenStates());
    const Guid junction = bench.Add("Junction", {200, 400});
    const Guid alias = bench.Add("State Alias", {600, 400});
    REQUIRE(!(junction == Guid{}) && !(alias == Guid{}));
    const Guid named[] = {bench.run, junction};
    REQUIRE(bench.SetProperties(alias, AliasRecord(bench.screen.allocator, named)));
    REQUIRE(bench.SetName(junction, AnimationStateJunctionNodeKey, "Fork") && bench.Settle());
    REQUIRE(bench.ShowNode(alias));
    // 분기점은 적힌 것만 있고, 끄면 줄이 없어진다.
    CHECK(bench.ListsStates({{"Fork", "x"}, {"Run", "x"}, {"Walk", "-"}}));
    REQUIRE(bench.Toggle(Alias, "State0"));
    CHECK(bench.ListsStates({{"Run", "x"}, {"Walk", "-"}}) && bench.Stores(alias, {&bench.run, 1}));

    REQUIRE(bench.SetName(bench.walk, AnimationStateNodeKey, "Idle") && bench.Settle());
    CHECK(bench.ListsStates({{"Idle", "-"}, {"Run", "x"}}));
    nodegraph::GraphCommandList remove(bench.screen.allocator);
    REQUIRE(remove.RemoveNodes(bench.machine, {&bench.run, 1}) && bench.Execute(remove) &&
            bench.Settle());
    CHECK(bench.ListsStates({{"Idle", "-"}}) && bench.Stores(alias, {&bench.run, 1}));
    REQUIRE(bench.Toggle(Alias, "State0"));
    CHECK(bench.Stores(alias, {&bench.walk, 1}));
}

TEST(EditorAnimation_AliasDetailsWithoutStates) {
    MachineDetailsBench bench;
    REQUIRE(bench.OpenMachine());
    const Guid first = bench.Add("State Alias", {600, 0});
    REQUIRE(!(first == Guid{}) && bench.Settle() && bench.ShowsNodes());
    const uint64 notice = bench.rows.Row(Alias, "NoStates");
    REQUIRE(notice != 0 && !bench.HasRow(Alias, "SelectAll"));
    CHECK(HasText(bench.rows.WholeRow(notice).Get(), "This state machine has no states"));

    // 여러 별칭이면 모두 가리키는지만 함께 고친다.
    REQUIRE(!(bench.AddState("Walk", {200, 0}) == Guid{}));
    const Guid second = bench.Add("State Alias", {600, 400});
    const Guid both[] = {first, second};
    REQUIRE(!(second == Guid{}) && bench.ShowNodes(both));
    CHECK(bench.HasRow(Alias, "allStates") && !bench.HasRow(Alias, "SelectAll"));
    CHECK(!bench.HasRow(Alias, "State0") && !bench.HasRow(Alias, "NoStates"));
}

} // namespace animation_graph_machine_details_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
