#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../Private/Graph/Curves/AnimationGraphCurveSourceCombo.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatches.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatching.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchName.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchNames.h"
#include "../Private/Graph/Watch/AnimationGraphPoseWatchState.h"
#include "AnimationGraphCurvesTestBench.h"

#include <AnimationGraph/AnimationNodeKeys.h>
#include <Base/Guid.h>
#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Math/Vector2.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphCanvas.h>
#include <NodeGraph/GraphCommand.h>
#include <TestSupport/Test.h>
#include <UiCore/Element.h>
#include <UiFramework/Colors/ColorBlock.h>
#include <UiFramework/Controls/ComboBox.h>
#include <UiFramework/Controls/SearchBox.h>
#include <UiFramework/Controls/SelectionCause.h>
#include <UiFramework/Text/TextLabel.h>

// Curves 탭에서 노드의 커브 보기다(Docs/Design/AnimationGraph 28.7절): 콤보의 목록, 고른 노드의
// 커브와 Active, 낸 적이 있는 커브, 읽기 전용과 덮은 값, 고른 것이 사라짐, 탭, 따라 하는 동안.
namespace animation_graph_curve_source_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Filter = AnimationGraphCurveFilter;

namespace {

constexpr float ClipWeight = CurvesBench::ClipWeight;
constexpr Vec2 SecondSpot{-300, 600};
constexpr LinearColor ChosenColor{0.25f, 0.5f, 0.75f, 1.0f};

template <class T>
T* FindPart(ui::Element& element) noexcept {
    if (T* const found = ui::ElementCast<T>(&element)) {
        return found;
    }

    for (usize index = 0; index < element.ChildCount(); ++index) {
        if (T* const found = FindPart<T>(*element.ChildAt(index))) {
            return found;
        }
    }

    return nullptr;
}

struct SourceBench : CurvesBench {
    // 클립을 지켜보는 창의 Curves 탭을 보인다.
    bool OpenWatched() noexcept {
        return ready && MarkSkeleton() && OpenClip() && Watch(clip) && OpenCurvesTab();
    }

    AnimationGraphPoseWatching& Watching() const noexcept {
        return *graphWindow->Watching();
    }

    // node를 지켜보거나 그만둔다.
    bool Watch(Guid node) noexcept {
        Canvas().SetSelection(Span<const Guid>(&node, 1));
        if (!Frame() || !Watching().CanToggleSelected()) {
            return false;
        }

        Watching().ToggleSelected();
        return Frame() && Step();
    }

    // 재생을 시작한 뒤에 놓아 프로그램에 없는 노드다.
    Guid AddIdle() noexcept {
        const Guid node = AddClipNode(SecondSpot);
        return !(node == Guid{}) && Watch(node) ? node : Guid{};
    }

    AnimationGraphCurveSourceCombo& Source() const noexcept {
        return *Panel().Source();
    }

    // 콤보의 목록이 차례대로 nodes인지다. 맨 앞의 Output Curves는 빈 id다.
    template <usize Count>
    bool Offers(const Guid (&nodes)[Count]) const noexcept {
        bool isSame = Source().OptionCount() == Count;
        for (usize index = 0; isSame && index < Count; ++index) {
            isSame = Source().NodeAt(index) == nodes[index];
        }

        return isSame;
    }

    // 목록에서 node를 누른 것과 같다.
    bool Pick(Guid node) noexcept {
        for (usize index = 0; index < Source().OptionCount(); ++index) {
            if (Source().NodeAt(index) == node) {
                return Source().Combo()->Select(static_cast<int32>(index),
                                                ui::SelectionCause::Pointer) &&
                       Step();
            }
        }

        return false;
    }

    // 콤보가 보이는 것과 목록이 보이는 것이 모두 node인지다.
    bool IsShowing(Guid node) const noexcept {
        const int32 selected = Source().Combo()->SelectedIndex();
        return Panel().State().ShownPose() == node && selected >= 0 &&
               Source().NodeAt(static_cast<usize>(selected)) == node;
    }

    // 닫힌 콤보의 글이다.
    bool Says(StringView text) const noexcept {
        const ui::TextLabel* const label = FindPart<ui::TextLabel>(*Source().Combo());
        return label != nullptr && animation_edits_test_support::ShowsAs(label->BoundText(), text);
    }

    const ui::ColorBlock* Swatch() const noexcept {
        return FindPart<ui::ColorBlock>(*Source().Combo());
    }

    bool ToolTipSays(StringView text) const noexcept {
        const auto tip = Source().Combo()->MakeToolTip();
        const ui::TextLabel* const label =
            tip && tip.Value() ? FindPart<ui::TextLabel>(*tip.Value()) : nullptr;
        return label != nullptr && animation_edits_test_support::ShowsAs(label->BoundText(), text);
    }

    bool RemoveNode(Guid node) noexcept {
        nodegraph::GraphCommandList list(screen.allocator);
        return list.RemoveNodes(Canvas().Graph(), Span<const Guid>(&node, 1)) && Execute(list) &&
               Settle();
    }
};

} // namespace

// --- 콤보 ---

// 지켜보는 것이 켠 차례로 있다. 숨긴 것과 임시인 것도 있다.
TEST(EditorAnimation_CurveSourceListsTheWatches) {
    SourceBench bench;
    REQUIRE(bench.ready && bench.OpenPlaying() && bench.OpenCurvesTab());
    CHECK(bench.Offers({Guid{}}) && bench.IsShowing(Guid{}) && bench.Says("Output Curves"));
    CHECK(bench.Swatch() == nullptr && bench.ToolTipSays("Previewing 'Output Curves'"));

    REQUIRE(bench.Watch(bench.clip));
    const Guid second = bench.AddIdle();
    REQUIRE(second != Guid{} && bench.Step());
    CHECK(bench.Offers({Guid{}, bench.clip, second}) && bench.IsShowing(Guid{}));
    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.Step());
    CHECK(bench.Offers({Guid{}, bench.clip, second}));

    REQUIRE(bench.Watch(second) && bench.Step());
    CHECK(bench.Offers({Guid{}, bench.clip}));
    bench.Watching().SetFollowsSelection(true);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.Offers({Guid{}, bench.clip, second}));
}

// 고른 것의 이름과 색을 보이고, 바뀌면 따라간다.
TEST(EditorAnimation_CurveSourceShowsTheChoice) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched() && bench.Pick(bench.clip) && bench.IsShowing(bench.clip));
    const AnimationGraphPoseWatchName* const name = bench.Watching().Names().Find(bench.clip);
    REQUIRE(name != nullptr && bench.Swatch() != nullptr);
    CHECK(bench.Says(name->name.View()) && !bench.ToolTipSays("Previewing 'Output Curves'"));
    bench.Watching().SetColor(bench.clip, ChosenColor);
    REQUIRE(bench.Step() && bench.Swatch() != nullptr);
    CHECK(bench.Swatch()->GetColor() == ChosenColor && bench.IsShowing(bench.clip));

    // 그대로인 프레임에는 다시 맞추지 않는다.
    REQUIRE(bench.Step());
    CHECK(!bench.Source().NeedsSync());
    REQUIRE(bench.Pick(Guid{}));
    CHECK(bench.Says("Output Curves") && bench.Swatch() == nullptr);
}

// 이름이 길어도 찾기 칸이 남는다.
TEST(EditorAnimation_CurveSourceKeepsTheSearch) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched());
    const Guid saved = bench.Add("Save Pose", SecondSpot);
    REQUIRE(saved != Guid{} &&
            bench.SetName(saved, AnimationSavePoseNodeKey,
                          "A very long name of a saved pose that does not fit in the combo box") &&
            bench.Watch(saved) && bench.Pick(saved));
    REQUIRE(bench.Settle());
    CHECK(bench.Source().GetGeometry().size.x <= 200.0f &&
          bench.Panel().Search()->GetGeometry().size.x > 0.0f);
}

// --- 노드의 커브 ---

// 목록, Active, 값이 그 노드의 것이다. 덮은 값은 결과에만 있다.
TEST(EditorAnimation_CurveSourceShowsTheNode) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched());
    REQUIRE(bench.Watching().StateOf(bench.clip) == AnimationGraphPoseWatchState::Captured);
    REQUIRE(bench.ShowAll() && bench.Enter("m0", 0.25) && bench.Enter("Tint", 1.0) && bench.Step());
    CHECK(bench.ShownWeight("m0") == Optional<double>(0.25));

    REQUIRE(bench.Pick(bench.clip));
    CHECK(bench.ShownWeight("m0") == Optional<double>(ClipWeight) && bench.Curve("m0")->isActive);
    CHECK(bench.ShownWeight("Tint") == Optional<double>(0.0) && !bench.Curve("Tint")->isActive);
    // 스켈레톤과 메시의 커브도 전과 같이 있다.
    CHECK(bench.Curve("Blink") != nullptr && bench.Curve("Smile") != nullptr);
    // 덮은 것도 노드가 내야 Active다.
    REQUIRE(bench.SetFilter(Filter::Active, true));
    CHECK(bench.Lists({"m0"}));

    REQUIRE(bench.Pick(Guid{}));
    CHECK(bench.Lists({"m0", "Tint"}) && bench.ShownWeight("m0") == Optional<double>(0.25) &&
          bench.ShownWeight("Tint") == Optional<double>(1.0));
}

// 돌지 않은 노드는 내는 것이 없다.
TEST(EditorAnimation_CurveSourceWithoutAPose) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched());
    const Guid second = bench.AddIdle();
    REQUIRE(second != Guid{} && bench.Step() && bench.Pick(second));
    REQUIRE(bench.Watching().StateOf(second) == AnimationGraphPoseWatchState::NotEvaluated);
    CHECK(bench.Lines().RootCount() == 0 && bench.Curve("m0") != nullptr &&
          !bench.Curve("m0")->isActive);
    REQUIRE(bench.Pick(bench.clip));
    CHECK(bench.Lists({"m0"}));
}

// 노드가 낸 적이 있는 커브는 그 노드를 보는 동안만 기억한다. 결과의 것은 그대로다.
TEST(EditorAnimation_CurveSourceRemembersItsOwn) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched());
    const Guid second = bench.AddIdle();
    REQUIRE(second != Guid{} && bench.LoadBareMesh() && bench.ShowAll());
    // m0은 클립에만 있다.
    REQUIRE(bench.Lists({"Blink", "m0", "Smile", "Tint"}));
    REQUIRE(bench.Pick(second));
    CHECK(bench.Lists({"Blink", "Smile", "Tint"}));
    REQUIRE(bench.Pick(bench.clip) && bench.Step());
    CHECK(bench.Lists({"Blink", "m0", "Smile", "Tint"}) && bench.Curve("m0")->isEmitted);

    // 자세가 사라져도 줄이 남는다.
    bench.Control().ChooseTarget(AnimationGraphLiveTargetKind::None);
    REQUIRE(bench.Step());
    CHECK(bench.Lists({"Blink", "m0", "Smile", "Tint"}) && !bench.Curve("m0")->isActive &&
          bench.ShownWeight("m0") == Optional<double>(0.0));
    bench.Control().ChooseTarget(AnimationGraphLiveTargetKind::Preview);
    REQUIRE(bench.Step() && bench.Step());
    REQUIRE(bench.Pick(second) && bench.Pick(Guid{}));
    CHECK(bench.Lists({"Blink", "m0", "Smile", "Tint"}));
}

// 노드의 값은 고칠 수 없지만 덮은 것을 모두 풀 수는 있다.
TEST(EditorAnimation_CurveSourceIsReadOnly) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched() && bench.Enter("m0", 0.25) && bench.Pick(bench.clip));
    REQUIRE(bench.Row("m0") != nullptr);
    CHECK(!bench.Lines().CanOverride() && !bench.Row("m0")->Weight()->IsEnabled() &&
          !bench.Row("m0")->Override()->IsEnabled());
    CHECK(!bench.Toggle("m0") && bench.Given("m0") == Optional<float>(0.25f) &&
          bench.IsChecked("m0"));
    REQUIRE(bench.Step());
    CHECK(bench.Worn("m0") == Optional<float>(0.25f));

    REQUIRE(bench.PressClear() && bench.Step() && bench.Step());
    CHECK(bench.Preview().Curves().IsEmpty() && bench.IsShowing(bench.clip) &&
          bench.Worn("m0") == Optional<float>(ClipWeight) && !bench.IsChecked("m0"));
    REQUIRE(bench.Pick(Guid{}));
    CHECK(bench.Lines().CanOverride() && bench.Row("m0")->Weight()->IsEnabled());
}

// 노드의 값은 끄는 범위를 넓히지 않는다. 결과의 값은 넓힌다.
TEST(EditorAnimation_CurveSourceKeepsTheRange) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched());
    const AnimationGraphCurve before = [&bench]() noexcept {
        AnimationGraphCurve copy(bench.screen.allocator);
        copy.low = bench.Curve("m0")->low;
        copy.high = bench.Curve("m0")->high;
        return copy;
    }();
    REQUIRE(bench.Pick(bench.clip) && bench.Step());
    CHECK(bench.Curve("m0")->low == before.low && bench.Curve("m0")->high == before.high);
    REQUIRE(bench.Pick(Guid{}) && bench.Enter("m0", 3.0) && bench.Step());
    CHECK(bench.Curve("m0")->high == 3.0f);
    REQUIRE(bench.Pick(bench.clip));
    CHECK(bench.Curve("m0")->high == 3.0f);
}

// --- 고른 것이 사라질 때 ---

TEST(EditorAnimation_CurveSourceReturnsToTheOutput) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched() && bench.Pick(bench.clip));
    // 숨겨도 고른 채다.
    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.Step());
    CHECK(bench.IsShowing(bench.clip));
    const Guid node = bench.clip;
    bench.Watching().Remove(Span<const Guid>(&node, 1));
    REQUIRE(bench.Step());
    CHECK(bench.IsShowing(Guid{}) && bench.Offers({Guid{}}) && bench.Lines().CanOverride());
}

// 지운 노드를 되살려도 다시 고르지 않는다. 탭이 가려져 있을 때도 같다.
TEST(EditorAnimation_CurveSourceDoesNotReturnWithItsNode) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched() && bench.Pick(bench.clip));
    REQUIRE(bench.RemoveNode(bench.clip) && bench.Step());
    CHECK(bench.IsShowing(Guid{}) && bench.Offers({Guid{}}));
    REQUIRE(bench.Undo() && bench.Step());
    CHECK(bench.IsShowing(Guid{}) && bench.Offers({Guid{}, bench.clip}));

    REQUIRE(bench.Pick(bench.clip));
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.ActivateTab(AnimationGraphEditorMembersTab) && bench.Settle());
    REQUIRE(bench.RemoveNode(bench.clip) && bench.Step() && bench.Undo() && bench.Step());
    REQUIRE(docks.ActivateTab(AnimationGraphEditorCurvesTab) && bench.Settle() && bench.Step());
    CHECK(bench.IsShowing(Guid{}));
}

// 다른 탭에 가려도 고른 채고, 닫으면 돌아온다.
TEST(EditorAnimation_CurveSourceEndsWithTheTab) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched() && bench.Pick(bench.clip));
    ui::DockManager& docks = *bench.content.docks;
    REQUIRE(docks.ActivateTab(AnimationGraphEditorMembersTab) && bench.Settle() && bench.Step());
    REQUIRE(docks.ActivateTab(AnimationGraphEditorCurvesTab) && bench.Settle() && bench.Step());
    CHECK(bench.IsShowing(bench.clip));
    REQUIRE(docks.CloseTab(AnimationGraphEditorCurvesTab) && bench.Settle() && bench.Step());
    REQUIRE(bench.OpenCurvesTab());
    CHECK(bench.IsShowing(Guid{}) && bench.Watching().Watches().Find(bench.clip) != nullptr);
}

TEST(EditorAnimation_CurveSourceEndsWithTheWindow) {
    SourceBench bench;
    REQUIRE(bench.OpenWatched() && bench.Pick(bench.clip));
    const SharedPtr<AnimationGraphWindow> window = bench.graphWindow;
    window->Release();
    AnimationGraphCurvesPanel& panel = *window->Curves();
    CHECK(panel.Source()->OptionCount() == 1 && !panel.NeedsUpdate());
    CHECK(!panel.State().IsShowingPose());
    panel.ShowOutput();
    panel.DropLostPose();
    panel.Update();
    panel.Release();
    CHECK(panel.Source()->OptionCount() == 1);
}

// --- 따라 하기 ---

// 따라 하는 캐릭터에서 도는 노드의 커브다. 덮은 것은 풀 수 없다.
TEST(EditorAnimation_CurveSourceFollowsTheCharacter) {
    SourceBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(2));
    REQUIRE(bench.OpenCurvesTab() && bench.Enter("m0", 0.25) && bench.Watch(bench.clip) &&
            bench.Pick(bench.clip));
    REQUIRE(bench.Choose("Hero / Body") && bench.RunGames(3) && bench.Step());
    REQUIRE(bench.Watching().StateOf(bench.clip) == AnimationGraphPoseWatchState::Captured);
    CHECK(bench.IsShowing(bench.clip) && bench.Lists({"m0"}) &&
          bench.ShownWeight("m0") == Optional<double>(ClipWeight));
    CHECK(!bench.Lines().CanOverride() && !bench.PressClear());

    bench.Control().ChooseTarget(AnimationGraphLiveTargetKind::Preview);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.IsShowing(bench.clip) && !bench.Lines().CanOverride() && bench.PressClear());
}

} // namespace animation_graph_curve_source_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
