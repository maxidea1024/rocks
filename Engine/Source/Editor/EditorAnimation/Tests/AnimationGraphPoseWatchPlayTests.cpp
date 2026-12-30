#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphOuterTestBench.h"
#include "AnimationGraphPoseWatchTestBench.h"

#include <Core/Math/Transform.h>
#include <TestSupport/Test.h>

// 지켜보는 노드의 자세를 캐릭터에서 옮겨 적기다(Docs/Design/AnimationGraph 28.3절): 미리 보기,
// 멈춘 미리 보기, 후처리, 끼운 그래프, 게임, 다른 창, 새 판과 앞의 판.
namespace animation_graph_pose_watch_play_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Command = AnimationPreviewCommand;
using Kind = AnimationGraphLiveTargetKind;
using State = AnimationGraphPoseWatchState;

namespace {

// 부탁이 스스로 끝나는 평가의 수보다 길다.
constexpr int32 LongFrames = 90;

double ArmOf(const AnimationGraphWatchedPose& pose) noexcept {
    return pose.component.Size() > ArmBone ? pose.component[ArmBone].translation.x : -1.0;
}

bool ToggleIn(AnimationGraphWindow& window, GraphEditorBench& bench, Guid node) noexcept {
    window.Canvas()->SetSelection(Span<const Guid>(&node, 1));
    if (!bench.Frame() || !window.Watching()->CanToggleSelected()) {
        return false;
    }

    window.Watching()->ToggleSelected();
    return bench.Frame();
}

} // namespace

// --- 미리 보기 ---

TEST(EditorAnimation_PoseWatchTakesThePreview) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.Toggle(bench.clip));
    CHECK(bench.StateOf(bench.clip) == State::Waiting);
    // 켠 다음의 진행이 바로 자세를 낸다.
    REQUIRE(bench.Step() && bench.StateOf(bench.clip) == State::Captured);
    const AnimationGraphWatchedPose& pose = *bench.PoseOf(bench.clip);
    REQUIRE(!pose.bones.IsEmpty() && pose.component.Size() > ArmBone);
    CHECK(IsNear(ArmOf(pose), bench.Arm()));
    CHECK(pose.key.program == bench.Checker().Map().program);
    CHECK(bench.With([&pose](SkeletalMeshComponent& mesh) noexcept {
        return pose.mesh == mesh.GetSkinnedAsset().asset &&
               pose.meshGeneration == mesh.LoadedSkinnedMesh()->generation;
    }));
    // 커브의 이름은 문서의 pool에 있다. 캐릭터의 pool은 다르다.
    CHECK(bench.CurveOf(bench.clip, "m0") == PoseWatchBench::ClipWeight);

    // 부탁을 이어 가므로 끝나지 않는다.
    REQUIRE(bench.Run(LongFrames) && bench.StateOf(bench.clip) == State::Captured);
    CHECK(IsNear(ArmOf(*bench.PoseOf(bench.clip)), bench.Arm()));

    REQUIRE(bench.Toggle(bench.clip) && bench.Step());
    CHECK(bench.PoseOf(bench.clip) == nullptr);
}

// 멈춘 미리 보기에서 켜면 한 번 더 그려 자세를 내고, 그 뒤에는 그리기를 부탁하지 않는다.
TEST(EditorAnimation_PoseWatchWhilePaused) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenPaused() && bench.Select(bench.clip));
    REQUIRE(bench.Step() && bench.Step() && bench.Step());
    const uint64 idle = bench.View().RedrawChanges();
    REQUIRE(bench.Step() && bench.Step());
    REQUIRE(bench.View().RedrawChanges() == idle);

    REQUIRE(bench.ToggleSelected());
    CHECK(bench.View().RedrawChanges() > idle);
    REQUIRE(bench.Step() && bench.StateOf(bench.clip) == State::Captured);
    CHECK(IsNear(ArmOf(*bench.PoseOf(bench.clip)), bench.Arm()));

    REQUIRE(bench.Step() && bench.Step());
    const uint64 settled = bench.View().RedrawChanges();
    REQUIRE(bench.Run(LongFrames));
    CHECK(bench.View().RedrawChanges() == settled && !bench.Watching().NeedsUpdate());
    CHECK(bench.StateOf(bench.clip) == State::Captured);
}

TEST(EditorAnimation_PoseWatchWithoutATarget) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip() && bench.Toggle(bench.clip) && bench.Step());
    REQUIRE(bench.StateOf(bench.clip) == State::Captured);
    bench.Control().ChooseTarget(Kind::None);
    CHECK(bench.StateOf(bench.clip) == State::NoTarget);
    const Guid second = bench.AddClipNode(PoseWatchBench::SecondSpot);
    REQUIRE(second != Guid{} && bench.Toggle(second) && bench.Step());
    CHECK(bench.StateOf(second) == State::NoTarget && bench.StateOf(bench.clip) == State::NoTarget);

    bench.Control().ChooseTarget(Kind::Preview);
    CHECK(bench.StateOf(bench.clip) == State::Waiting);
    REQUIRE(bench.Step() && bench.Step());
    CHECK(bench.StateOf(bench.clip) == State::Captured &&
          bench.StateOf(second) == State::NotEvaluated);
}

TEST(EditorAnimation_PoseWatchOfThePostProcess) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenPlayable() && bench.MixInputPose(bench.clip) && bench.Save() &&
            bench.Settle() && bench.LoadMesh(bench.graphAsset) && bench.Preview().IsPostProcess());
    REQUIRE(bench.Load(bench.MakeCompiled()) && bench.Step() && bench.Toggle(bench.clip) &&
            bench.Step());
    CHECK(bench.StateOf(bench.clip) == State::Captured);
}

// Preview In으로 끼운 그래프면 끼운 자리의 노드다. 끼운 채 두 창이 한 캐릭터를 함께 볼 수 있다.
TEST(EditorAnimation_PoseWatchInsideAnotherGraph) {
    OuterBench bench;
    REQUIRE(bench.OpenAim() && bench.AddOwnLayer() && bench.PlayInside("Upper"));
    const SharedPtr<AnimationGraphWindow> aim = bench.graphWindow;
    REQUIRE(ToggleIn(*aim, bench, bench.layer) && bench.Step());
    CHECK(aim->Watching()->StateOf(bench.layer) == State::Captured);
    CHECK(!aim->Watching()->Poses().Find(bench.layer)->key.graph.IsNone());

    const AssetId idle = bench.idle;
    bench.SwapWindow();
    bench.graphAsset = idle;
    REQUIRE(bench.Open() && bench.Attach() && bench.Watch() && bench.Frame());
    REQUIRE(bench.Choose("Aim (in HeroGraph) / Upper / In") && bench.Step());
    const Guid inner = bench.FindNode(AnimationClipNodeKey);
    AnimationGraphPoseWatching& watching = *bench.graphWindow->Watching();
    REQUIRE(ToggleIn(*bench.graphWindow, bench, inner) && bench.Step() && bench.Step());
    CHECK(watching.StateOf(inner) == State::Captured);
    CHECK(aim->Watching()->StateOf(bench.layer) == State::Captured);

    // 한쪽을 꺼도 다른 쪽은 이어진다.
    REQUIRE(ToggleIn(*aim, bench, bench.layer) && bench.Run(LongFrames));
    CHECK(aim->Watching()->Poses().Find(bench.layer) == nullptr);
    CHECK(watching.StateOf(inner) == State::Captured);
}

// --- 판 ---

// 고친 것을 적용하기 전에는 앞의 판이 돈다. 그 판에 있는 노드의 자세는 온다.
TEST(EditorAnimation_PoseWatchAcrossVersions) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenClip());
    const ContentHash first = bench.Checker().Map().program;
    REQUIRE(bench.SetClip(bench.clip, FixedId(RunId)) && bench.Settle());
    REQUIRE(bench.Toggle(bench.clip) && bench.Step());
    REQUIRE(bench.StateOf(bench.clip) == State::Captured);
    CHECK(bench.PoseOf(bench.clip)->key.program == first);

    // 새 판을 적용하면 이어서 그 판의 자세가 온다.
    REQUIRE(bench.Play() && bench.Step() && bench.Step());
    REQUIRE(bench.StateOf(bench.clip) == State::Captured);
    CHECK(!(bench.PoseOf(bench.clip)->key.program == first) &&
          bench.PoseOf(bench.clip)->key.program == bench.Checker().Map().program);
}

// --- 게임 ---

TEST(EditorAnimation_PoseWatchOfAGame) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(2) &&
            bench.Choose("Hero / Body") && bench.RunGames(1));
    // 멈춘 게임은 다시 진행할 때까지 새로 켠 것의 자세가 없다.
    bench.games.At(0).isPaused = true;
    REQUIRE(bench.Toggle(bench.clip) && bench.Settle());
    CHECK(bench.StateOf(bench.clip) == State::Waiting && !bench.Watching().NeedsUpdate());
    bench.games.At(0).isPaused = false;
    REQUIRE(bench.RunGames(1));
    REQUIRE(bench.StateOf(bench.clip) == State::Captured);
    CHECK(bench.PoseOf(bench.clip)->mesh == FixedId(TargetBench::HeroMeshId));
    CHECK(bench.CurveOf(bench.clip, "m0") == PoseWatchBench::ClipWeight);

    // 켜 둔 것은 멈춘 동안 숨겼다 보여도 그대로다.
    bench.games.At(0).isPaused = true;
    bench.Watching().SetVisible(bench.clip, false);
    REQUIRE(bench.Settle());
    bench.Watching().SetVisible(bench.clip, true);
    REQUIRE(bench.Settle());
    CHECK(bench.StateOf(bench.clip) == State::Captured);

    // 게임이 끝나면 그 자세를 버리고 미리 보기의 것을 보인다.
    REQUIRE(bench.games.Stop() && bench.Frame() && bench.Kind() == Kind::Preview);
    CHECK(bench.StateOf(bench.clip) == State::Waiting);
    REQUIRE(bench.Step() && bench.Step());
    REQUIRE(bench.StateOf(bench.clip) == State::Captured);
    CHECK(!(bench.PoseOf(bench.clip)->mesh == FixedId(TargetBench::HeroMeshId)));
}

TEST(EditorAnimation_PoseWatchOfAnotherWindow) {
    PoseWatchBench bench;
    REQUIRE(bench.ready && bench.OpenPaused() && bench.OpenOuter() &&
            bench.Choose("Outer / Upper") && bench.Step());
    REQUIRE(bench.Toggle(bench.clip) && bench.Step() && bench.Step());
    REQUIRE(bench.StateOf(bench.clip) == State::Captured);
    CHECK(!bench.PoseOf(bench.clip)->key.graph.IsNone());

    // 그 창이 닫히면 이 창의 미리 보기로 돌아온다.
    bench.SwapWindow();
    bench.CloseContent();
    bench.SwapWindow();
    // 대상이 바뀐 프레임, 자세를 부탁하는 프레임, 다시 그린 자세를 읽는 프레임이다.
    REQUIRE(bench.Step() && bench.Step() && bench.Step() && bench.Kind() == Kind::Preview);
    REQUIRE(bench.StateOf(bench.clip) == State::Captured);
    CHECK(bench.PoseOf(bench.clip)->key.graph.IsNone());
}

} // namespace animation_graph_pose_watch_play_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
