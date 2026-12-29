#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Blend/AnimationBlendGridView.h"
#include "AnimationGraphLivePlayTestBench.h"

#include <Core/Math/MathUtility.h>
#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <EditorBackend/AssetEditing/AssetDocument.h>
#include <GraphView/GraphNavigator.h>
#include <NodeGraph/NodeTypeRegistry.h>
#include <UiFramework/Application/Commands.h>
#include <UiFramework/Controls/Slider.h>
#include <UiFramework/Menus/MenuPanel.h>
#include <UiFramework/Menus/MenuRow.h>

// 그래프 창에서 도는 그래프를 조작하고 값을 보는 시험이다(Docs/Design/AnimationGraph 26.4, 26.5절):
// 재생 위치 막대, 블렌드의 그림, 상태로 들어가기, 핀의 값, 보일 대상, Members의 강조.
namespace animation_graph_live_control_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Command = AnimationPreviewCommand;
using nodegraph::PinDirection;

namespace {

constexpr double PositionTolerance = 1.0e-3;
constexpr StringView SetActiveRow = "Set Active State";

struct ControlBench : LivePlayBench {
    ui::CommandList& Commands() noexcept {
        return *content.commands;
    }

    bool Execute(Guid command) noexcept {
        return Commands().IsEnabled(command) && Commands().Execute(command) && Frame();
    }

    using GraphPreviewBench::Execute;

    // node를 화면에 둔다. 끄는 자리에 떠 있는 것이 없게 고르기도 푼다.
    bool ShowNode(Guid node) noexcept {
        if (!Canvas().JumpToNode(node)) {
            return false;
        }

        Canvas().ClearSelection();
        return Frame() && Frame();
    }

    // 막대에서 ratio의 자리(창 좌표)다.
    Vec2 At(Guid node, float ratio) noexcept {
        const ui::Geometry& area = Slider(node)->Bar()->GetGeometry();
        return area.render.Apply(Vec2(area.size.x * ratio, area.size.y * 0.5f));
    }

    float Value(Guid node) noexcept {
        return Slider(node)->Bar()->GetValue();
    }

    bool CanDrag(Guid node) noexcept {
        const SharedPtr<AnimationGraphPlaybackSlider> slider = Slider(node);
        return slider && slider->Bar()->IsInteractable();
    }

    static bool Same(double value, double expected) noexcept {
        return math::Abs(value - expected) <= PositionTolerance;
    }

    float Height(Guid node) noexcept {
        const Optional<Box2<float>> bounds = Canvas().NodeBounds(node);
        return bounds ? bounds->max.y - bounds->min.y : -1.0f;
    }

    // 클립 둘을 섞는 그래프다. 가중이 0이라 second는 돌지 않는다.
    bool OpenMix() noexcept {
        if (!OpenScene()) {
            return false;
        }

        mix = Add("Blend Two Poses", {-300, 0});
        clip = AddClipNode({-700, -200});
        second = AddClipNode({-700, 200});
        return Connect(mix, "Pose", output, "Result") && Connect(clip, "Pose", mix, "A") &&
               Connect(second, "Pose", mix, "B");
    }

    // 상태 Walk에서 시작하고 Run으로 가는 전이는 늘 거짓인 상태 기계를 재생하며 연다.
    bool OpenStates() noexcept {
        if (!OpenScene()) {
            return false;
        }

        machine = Add("State Machine", {-300, 0});
        if (!Connect(machine, "Pose", output, "Result") || !DoubleClick(machine)) {
            return false;
        }

        machineGraph = Canvas().Graph();
        walk = AddState("Walk", {200, 0});
        run = AddState("Run", {600, 0});
        transition = Go(walk, run);
        return !(transition == Guid{}) &&
               Connect(FindNode(AnimationStateEntryNodeKey), "Out", walk, "In") && Fill(walk) &&
               Fill(run) && Play();
    }

    // 상태의 그래프에 기준 자세를 두고 상태 기계로 돌아온다.
    bool Fill(Guid state) noexcept {
        if (!DoubleClick(state) || Canvas().Graph() == machineGraph) {
            return false;
        }

        const Guid result = FindNode(AnimationOutputNodeKey);
        const Guid pose = Add("Reference Pose", {-300, 0});
        return Connect(pose, "Pose", result, "Result") && Show(machineGraph);
    }

    bool Show(Guid graph) noexcept {
        return graphWindow->Tabs().ActiveTab().Navigator().Open(graph) && Settle() &&
               Canvas().Graph() == graph;
    }

    bool OpenMenu(Guid node) noexcept {
        return Select(node) && Canvas().OpenNodeContextMenu(node, {}).IsOk() && Frame();
    }

    ui::MenuRow* Row(StringView label) noexcept {
        return BlendWindowBench::FindRow(Canvas().OpenedContextMenu(), label);
    }

    // 그래프 줄 가운데 node의 것이다. 빈 id면 주 그래프의 줄이다.
    AnimationGraphMemberRow* GraphRow(Guid node) noexcept {
        for (const AnimationGraphMember& member : Model().Members()) {
            if (member.kind == AnimationGraphMemberKind::Graph && member.place.node == node) {
                return Members().RowFor(member.key);
            }
        }

        return nullptr;
    }

    Guid mix{};
    Guid second{};
    Guid machine{};
    Guid machineGraph{};
    Guid walk{};
    Guid run{};
    Guid transition{};
};

} // namespace

// --- 재생 위치 막대 ---

TEST(EditorAnimation_GraphLiveSliderFollows) {
    ControlBench bench;
    REQUIRE(bench.OpenClip() && bench.CanDrag(bench.clip));
    const double first = bench.PositionOf(bench.clip);
    REQUIRE(bench.Run(8));
    CHECK(ControlBench::Same(bench.PositionOf(bench.clip), first + 8.0 * PlayFrame) &&
          ControlBench::Same(bench.Value(bench.clip), bench.PositionOf(bench.clip)));
}

// 멈춘 채 끌면 캐릭터가 그 자리로 간다.
TEST(EditorAnimation_GraphLiveSliderDragsWhilePaused) {
    ControlBench bench;
    REQUIRE(bench.OpenClip() && bench.Run(Command::PlayPause) && bench.Run(2) &&
            bench.ShowNode(bench.clip));
    REQUIRE(bench.screen.Down(bench.At(bench.clip, 0.5f)));
    const float aimed = bench.Value(bench.clip);
    REQUIRE(ControlBench::Same(aimed, 0.5));
    // 캐릭터가 아직 진행하지 않았다. 손잡이는 되돌아가지 않는다.
    REQUIRE(bench.Frame() && bench.Frame());
    CHECK(bench.Value(bench.clip) == aimed);
    REQUIRE(bench.Step());
    CHECK(ControlBench::Same(bench.PositionOf(bench.clip), 0.5) &&
          ControlBench::Same(bench.Value(bench.clip), 0.5));

    REQUIRE(bench.screen.MoveTo(bench.At(bench.clip, 0.25f)));
    const float moved = bench.Value(bench.clip);
    REQUIRE(bench.Step() && moved < aimed);
    CHECK(ControlBench::Same(bench.PositionOf(bench.clip), moved));
    REQUIRE(bench.screen.Up(bench.At(bench.clip, 0.25f)) && bench.Run(2));
    CHECK(ControlBench::Same(bench.PositionOf(bench.clip), moved) &&
          ControlBench::Same(bench.Value(bench.clip), moved));
    // 문서는 그대로다.
    CHECK(!bench.Canvas().IsSelected(bench.clip));
}

// 재생하는 동안에는 옮긴 자리부터 이어 간다. 누른 채 두었다 놓아도 되감기지 않는다.
TEST(EditorAnimation_GraphLiveSliderDragsWhilePlaying) {
    ControlBench bench;
    REQUIRE(bench.OpenClip() && bench.ShowNode(bench.clip));
    const Vec2 half = bench.At(bench.clip, 0.5f);
    REQUIRE(bench.screen.Down(half) && bench.Step());
    const double entered = bench.PositionOf(bench.clip);
    CHECK(entered >= 0.5 - PositionTolerance && entered <= 0.5 + PlayFrame + PositionTolerance);
    REQUIRE(bench.Run(4));
    const double held = bench.PositionOf(bench.clip);
    CHECK(ControlBench::Same(held, entered + 4.0 * PlayFrame));
    REQUIRE(bench.screen.Up(half) && bench.Step());
    CHECK(ControlBench::Same(bench.PositionOf(bench.clip), held + PlayFrame));
}

// 끄는 동안 문서를 고쳐 노드를 다시 채워도 막대는 그대로다.
TEST(EditorAnimation_GraphLiveSliderSurvivesRefills) {
    ControlBench bench;
    REQUIRE(bench.OpenClip() && bench.Run(Command::PlayPause) && bench.Run(2) &&
            bench.ShowNode(bench.clip));
    REQUIRE(bench.screen.Down(bench.At(bench.clip, 0.5f)) && bench.Step());
    const AnimationGraphPlaybackSlider* const before = bench.Slider(bench.clip).Get();
    REQUIRE(bench.SetClip(bench.clip, FixedId(RunId)) && bench.Settle());
    REQUIRE(bench.Slider(bench.clip).Get() == before);
    REQUIRE(bench.screen.MoveTo(bench.At(bench.clip, 0.25f)));
    const float moved = bench.Value(bench.clip);
    REQUIRE(bench.Step() && moved > 0.0f && moved < 0.5f);
    CHECK(ControlBench::Same(bench.PositionOf(bench.clip), moved));
    REQUIRE(bench.screen.Up(bench.At(bench.clip, 0.25f)));
}

// 끄는 동안 대상을 끄면 막대가 사라진다. 놓을 때까지의 포인터는 아무 일도 하지 않는다.
TEST(EditorAnimation_GraphLiveSliderGoesWhileDragging) {
    ControlBench bench;
    REQUIRE(bench.OpenClip() && bench.Run(Command::PlayPause) && bench.Run(2) &&
            bench.ShowNode(bench.clip));
    const Vec2 half = bench.At(bench.clip, 0.5f);
    const Vec2 quarter = bench.At(bench.clip, 0.25f);
    REQUIRE(bench.screen.Down(half) && bench.Step());
    REQUIRE(bench.Execute(AnimationGraphEditorDebugNoneCommand) && !bench.Slider(bench.clip));
    REQUIRE(bench.screen.MoveTo(quarter) && bench.screen.Up(quarter) && bench.Run(2));
    REQUIRE(bench.Execute(AnimationGraphEditorDebugPreviewCommand) && bench.Run(2));
    CHECK(ControlBench::Same(bench.PositionOf(bench.clip), 0.5) &&
          ControlBench::Same(bench.Value(bench.clip), 0.5) && bench.CanDrag(bench.clip));
}

// 돌지 않는 클립은 옮길 수 없다.
TEST(EditorAnimation_GraphLiveSliderNeedsARunningNode) {
    ControlBench bench;
    REQUIRE(bench.OpenMix() && bench.Play());
    REQUIRE(bench.IsRunning(bench.clip) && !bench.IsRunning(bench.second));
    CHECK(bench.CanDrag(bench.clip));
    REQUIRE(bench.Slider(bench.second));
    CHECK(!bench.CanDrag(bench.second) && bench.Value(bench.second) == 0.0f);

    AnimationGraphLiveControl& control = bench.Control();
    CHECK(!control.MovePlayback(bench.second, 0.5f) && !control.MovePlayback(bench.mix, 0.5f) &&
          !control.MovePlayback(Guid{9, 9}, 0.5f));
    REQUIRE(bench.Run(Command::PlayPause) && bench.Run(2));
    REQUIRE(control.MovePlayback(bench.clip, 0.5f) && bench.Step());
    CHECK(ControlBench::Same(bench.PositionOf(bench.clip), 0.5));
}

// --- 노드 안에 두는 것 ---

TEST(EditorAnimation_GraphLiveContentKinds) {
    ControlBench bench;
    REQUIRE(bench.OpenClip());
    const Guid sample = bench.Add("Sample Clip", {-300, 300});
    const Guid random = bench.Add("Play Random Clip", {-300, 600});
    const Guid blend = bench.Add("Play Blend", {-300, 900});
    const Guid blendSample = bench.Add("Sample Blend", {-300, 1200});
    REQUIRE(bench.Settle());
    // 시각을 핀이 정하는 노드에는 막대가 없다.
    CHECK(!bench.Slider(sample) && !bench.Picture(sample));
    CHECK(bench.Slider(random) && !bench.CanDrag(random) && !bench.Picture(random));
    CHECK(bench.Picture(blend) && !bench.Slider(blend));
    CHECK(bench.Picture(blendSample) && !bench.Slider(blendSample));
    CHECK(!bench.Slider(bench.output) && !bench.Picture(bench.output));
    // 도는 프로그램에 없는 블렌드는 빈 그림이다.
    REQUIRE(bench.Picture(blend));
    CHECK(bench.Picture(blend)->Grid()->Source() == nullptr);
}

TEST(EditorAnimation_GraphLiveBlendPicture) {
    ControlBench bench;
    REQUIRE(bench.OpenScene());
    const Guid blend = bench.AddBlendNode({-300, 0});
    const Guid speed = bench.AddParameterNode("Speed", {-700, 0});
    REQUIRE(!(blend == Guid{}) && !(speed == Guid{}));
    REQUIRE(bench.Connect(blend, "Pose", bench.output, "Result") &&
            bench.Connect(speed, "Value", blend, "X") && bench.Play());
    REQUIRE(bench.Give("Speed", 0.25f) && bench.Run(2));
    const SharedPtr<AnimationGraphBlendPicture> picture = bench.Picture(blend);
    REQUIRE(picture && picture->Grid()->Source() != nullptr);
    const AnimationBlendGridView& grid = *picture->Grid();
    CHECK(grid.Source()->Samples().Size() == 2 && grid.Source()->Axes().Size() == 1);
    REQUIRE(grid.Preview());
    CHECK(ControlBench::Same(grid.Preview()->x, 0.25) &&
          ControlBench::Same(grid.SampleWeight(1), 0.25));

    // 같은 프로그램이어도 블렌드의 자료가 바뀌면 그림도 바뀐다.
    bench.secondSample = 0.5f;
    REQUIRE(bench.Play() && bench.Run(2) && grid.Source() != nullptr);
    REQUIRE(grid.Source()->Samples().Size() == 2);
    CHECK(grid.Source()->Samples()[1].position.x == 0.5f &&
          ControlBench::Same(grid.SampleWeight(1), 0.5));
}

// 돌지 않는 블렌드는 그림만 있고 점이 없다.
TEST(EditorAnimation_GraphLiveBlendPictureAtRest) {
    ControlBench bench;
    REQUIRE(bench.OpenScene());
    const Guid mix = bench.Add("Blend Two Poses", {-300, 0});
    const Guid clip = bench.AddClipNode({-700, -200});
    const Guid blend = bench.AddBlendNode({-700, 200});
    REQUIRE(bench.Connect(mix, "Pose", bench.output, "Result") &&
            bench.Connect(clip, "Pose", mix, "A") && bench.Connect(blend, "Pose", mix, "B") &&
            bench.Play());
    REQUIRE(bench.IsRunning(clip) && !bench.IsRunning(blend));
    const SharedPtr<AnimationGraphBlendPicture> picture = bench.Picture(blend);
    REQUIRE(picture && picture->Grid()->Source() != nullptr);
    CHECK(!picture->Grid()->Preview());
}

// --- 상태로 들어가기 ---

TEST(EditorAnimation_GraphLiveSetActiveState) {
    ControlBench bench;
    REQUIRE(bench.OpenStates());
    REQUIRE(bench.IsRunning(bench.walk) && !bench.IsRunning(bench.run));
    REQUIRE(bench.OpenMenu(bench.run));
    ui::MenuRow* const row = bench.Row(SetActiveRow);
    REQUIRE(row != nullptr && row->IsEnabled());
    const usize undo = bench.UndoCount();
    row->Invoke();
    REQUIRE(bench.Frame() && bench.Run(2));
    CHECK(bench.IsRunning(bench.run) && !bench.IsRunning(bench.walk) && bench.UndoCount() == undo);

    // 멈춰 있어도 들어간다.
    REQUIRE(bench.Run(Command::PlayPause) && bench.Run(2) && bench.Select(bench.walk) &&
            bench.Execute(AnimationGraphEditorSetActiveStateCommand) && bench.Run(2));
    CHECK(bench.IsRunning(bench.walk) && !bench.IsRunning(bench.run));
}

TEST(EditorAnimation_GraphLiveSetActiveStateOffers) {
    ControlBench bench;
    REQUIRE(bench.OpenStates());
    // 전이와, 상태를 둘 이상 고른 때에는 없다.
    REQUIRE(bench.OpenMenu(bench.transition));
    CHECK(bench.Row(SetActiveRow) == nullptr);
    bench.Canvas().CloseContextMenu();
    const Guid both[] = {bench.walk, bench.run};
    bench.Canvas().SetSelection(both);
    REQUIRE(bench.Frame());
    CHECK(!bench.Commands().IsEnabled(AnimationGraphEditorSetActiveStateCommand));
    REQUIRE(bench.Canvas().OpenNodeContextMenu(bench.walk, {}) && bench.Frame());
    CHECK(bench.Row(SetActiveRow) == nullptr);
    bench.Canvas().CloseContextMenu();

    // 도는 프로그램에 없는 상태면 꺼진 채 있다.
    const Guid added = bench.AddState("New", {1000, 0});
    REQUIRE(!(added == Guid{}) && bench.Settle() && bench.OpenMenu(added));
    ui::MenuRow* const row = bench.Row(SetActiveRow);
    CHECK(row != nullptr && !row->IsEnabled());
    bench.Canvas().CloseContextMenu();
    CHECK(!bench.Control().CanSetState(added) && !bench.Control().SetState(added) &&
          !bench.Control().CanSetState(bench.machine));

    // 보일 대상이 없으면 둘 까닭이 없다.
    REQUIRE(bench.Execute(AnimationGraphEditorDebugNoneCommand));
    REQUIRE(bench.OpenMenu(bench.run));
    CHECK(bench.Row(SetActiveRow) == nullptr && !bench.Control().CanSetState(bench.run));
}

// 도는 프로그램의 이름으로 들어가므로 문서의 이름을 고친 뒤에도 된다. 읽기 전용이어도 된다.
TEST(EditorAnimation_GraphLiveSetActiveStateAfterRename) {
    ControlBench bench;
    REQUIRE(bench.OpenStates());
    REQUIRE(bench.SetName(bench.run, AnimationStateNodeKey, "Sprint") && bench.Settle());
    AssetDocument* const document = bench.editing.FindDocument(bench.graphAsset);
    REQUIRE(document != nullptr);
    document->SetReadOnly(true);
    REQUIRE(bench.Settle() && bench.Select(bench.run) &&
            bench.Execute(AnimationGraphEditorSetActiveStateCommand) && bench.Run(2));
    CHECK(bench.IsRunning(bench.run) && !bench.IsRunning(bench.walk));
}

// --- 핀의 값 ---

TEST(EditorAnimation_GraphLivePinValues) {
    ControlBench bench;
    REQUIRE(bench.OpenMix());
    const Guid speed = bench.AddParameterNode("Speed", {-1500, 0});
    REQUIRE(!(speed == Guid{}));
    const Guid used = bench.Add("Absolute (Float)", {-1200, -200});
    const Guid unused = bench.Add("Absolute (Float)", {-1200, 200});
    const auto rerouteType = bench.assets.env.names.TryIntern(nodegraph::RerouteNodeTypeName);
    REQUIRE(rerouteType);
    nodegraph::GraphNode reroute(bench.screen.allocator);
    reroute.id = {7, 7};
    reroute.type = rerouteType.Value();
    reroute.typeSchemaVersion = 1;
    nodegraph::NodeLayout place(bench.screen.allocator);
    place.node = reroute.id;
    place.position = {-900, -200};
    nodegraph::GraphCommandList list(bench.screen.allocator);
    REQUIRE(list.AddNode(bench.Canvas().Graph(), reroute, place) &&
            bench.GraphPreviewBench::Execute(list));
    REQUIRE(bench.Connect(speed, "Value", used, "Value") &&
            bench.Connect(speed, "Value", unused, "Value") &&
            bench.Connect(used, "Result", reroute.id, nodegraph::ReroutePinIn) &&
            bench.Connect(reroute.id, nodegraph::ReroutePinOut, bench.clip, "Rate") &&
            bench.Connect(unused, "Result", bench.second, "Rate") && bench.Play());
    REQUIRE(bench.Give("Speed", 0.5f) && bench.Run(2));

    CHECK(bench.PinSays(speed, "Value", PinDirection::Output, "Value: 0.5"));
    CHECK(bench.PinSays(used, "Value", PinDirection::Input, "Value: 0.5"));
    // 재경유 점을 지난다.
    CHECK(bench.PinSays(bench.clip, "Rate", PinDirection::Input, "Value: 0.5"));
    CHECK(bench.PinSays(reroute.id, nodegraph::ReroutePinOut, PinDirection::Output, "Value: 0.5"));
    // 돌지 않는 클립만 쓰는 값이다.
    CHECK(bench.PinSays(bench.second, "Rate", PinDirection::Input, "Not evaluated"));
    // 잇지 않은 입력과 자세에는 더할 것이 없다.
    CHECK(bench.PinSays(bench.clip, "Start", PinDirection::Input, ""));
    CHECK(bench.PinSays(bench.clip, "Pose", PinDirection::Output, ""));

    REQUIRE(bench.Give("Speed", -2.25f) && bench.Run(2));
    CHECK(bench.PinSays(speed, "Value", PinDirection::Output, "Value: -2.25") &&
          bench.PinSays(used, "Result", PinDirection::Output, "Value: 2.25"));
    REQUIRE(bench.Execute(AnimationGraphEditorDebugNoneCommand));
    CHECK(bench.PinSays(speed, "Value", PinDirection::Output, ""));
}

// --- 보일 대상 ---

TEST(EditorAnimation_GraphLiveDebugTarget) {
    ControlBench bench;
    REQUIRE(bench.OpenClip() && bench.Run(Command::PlayPause) && bench.Run(2));
    ui::CommandList& commands = bench.Commands();
    CHECK(commands.IsChecked(AnimationGraphEditorDebugPreviewCommand) &&
          !commands.IsChecked(AnimationGraphEditorDebugNoneCommand));
    CHECK(bench.Control().TargetKind() == AnimationGraphLiveTargetKind::Preview);
    const float shown = bench.Height(bench.clip);
    const auto rebuilds = bench.window.rebuilds;

    REQUIRE(bench.Execute(AnimationGraphEditorDebugNoneCommand) && bench.Run(2));
    CHECK(!commands.IsChecked(AnimationGraphEditorDebugPreviewCommand) &&
          commands.IsChecked(AnimationGraphEditorDebugNoneCommand));
    CHECK(bench.window.rebuilds == rebuilds + 1);
    CHECK(!bench.IsRunning(bench.clip) && !bench.Slider(bench.clip) &&
          bench.Height(bench.clip) < shown);
    CHECK(!bench.Control().MovePlayback(bench.clip, 0.5f));
    // 같은 것을 다시 고르면 할 일이 없다.
    REQUIRE(bench.Execute(AnimationGraphEditorDebugNoneCommand));
    CHECK(bench.window.rebuilds == rebuilds + 1);

    // 멈춘 캐릭터도 다시 모은다.
    REQUIRE(bench.Execute(AnimationGraphEditorDebugPreviewCommand) && bench.Run(2));
    CHECK(bench.window.rebuilds == rebuilds + 2 && bench.IsRunning(bench.clip) &&
          bench.CanDrag(bench.clip) && bench.Height(bench.clip) == shown);
}

// Members는 도는 그래프의 줄을 강조한다.
TEST(EditorAnimation_GraphLiveMembers) {
    ControlBench bench;
    REQUIRE(bench.OpenStates() && bench.Run(1));
    AnimationGraphMemberRow* const main = bench.GraphRow({});
    AnimationGraphMemberRow* const machine = bench.GraphRow(bench.machine);
    REQUIRE(main != nullptr && machine != nullptr);
    CHECK(main->IsRunning() && machine->IsRunning());
    REQUIRE(bench.Execute(AnimationGraphEditorDebugNoneCommand) && bench.Run(1));
    CHECK(!main->IsRunning() && !machine->IsRunning());
}

// 놓은 창의 막대와 조작은 아무 일도 하지 않는다.
TEST(EditorAnimation_GraphLiveControlAfterRelease) {
    ControlBench bench;
    REQUIRE(bench.OpenClip() && bench.Run(2));
    const SharedPtr<AnimationGraphPlaybackSlider> slider = bench.Slider(bench.clip);
    const SharedPtr<AnimationGraphLiveControl> control = bench.graphWindow->LiveControl();
    const SharedPtr<AnimationGraphWindow> window = bench.graphWindow;
    REQUIRE(slider && control && control->IsStarted());
    const Guid clip = bench.clip;
    const float value = slider->Bar()->GetValue();
    bench.CloseContent();
    (void)slider->Bar()->PerformAccessibleAction(ui::AccessibleAction::SetNumber, {.number = 0.75});
    CHECK(slider->Bar()->GetValue() == value);
    control->ChooseTarget(AnimationGraphLiveTargetKind::Preview);
    CHECK(!control->IsStarted() && control->TargetKind() == AnimationGraphLiveTargetKind::None &&
          !control->MovePlayback(clip, 0.5f) && !control->CanSetState(clip) &&
          !control->SetState(clip) && control->DescribeValue({}).IsEmpty());
}

} // namespace animation_graph_live_control_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
