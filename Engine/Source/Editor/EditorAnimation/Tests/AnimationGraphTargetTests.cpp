#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphTargetTestBench.h"

#include <EditorAnimation/AnimationGraphEditorIds.h>
#include <ToolElements/Docking/DockManager.h>

// 그래프 창이 다른 캐릭터의 실행 상태를 보는 시험이다(Docs/Design/AnimationGraph 26.6절): 목록,
// 모으기, 조작, 사라짐과 다시 고르기, 볼 수 없는 게임, 다른 창의 미리 보기.
namespace animation_graph_target_tests_file {

using namespace rocks;
using namespace rocks::editor;
using namespace rocks::editor::animation_graph_editor_test_support;
using Command = AnimationPreviewCommand;
using Kind = AnimationGraphLiveTargetKind;

namespace {

// 기억한 캐릭터를 다시 찾는 첫 간격보다 긴 프레임 수다.
constexpr int32 SearchFrames = 40;

} // namespace

// --- 목록 ---

TEST(EditorAnimation_GraphTargetList) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.MixInputPose(bench.clip) && bench.Save() && bench.Settle());
    const auto post = bench.MakeCompiled();
    REQUIRE(post);
    CHECK(bench.List().IsEmpty());
    REQUIRE(bench.games.Start() && bench.List().IsEmpty());
    const AssetId outer = FixedId(TargetBench::GameOuterId);
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() &&
            !bench.AddHero(0, "Caller", bench.MakeCaller(outer)).IsNull() &&
            !bench.AddHero(0, "Late", post, true).IsNull());
    // 다른 그래프를 재생하는 캐릭터다.
    PlayedGraphSpec spec;
    const auto unrelated = bench.MakePlayed(spec);
    REQUIRE(unrelated);
    // 방금 만든 사본이라 아직 아무도 읽지 않는다.
    const_cast<AnimationGraphShared&>(*unrelated).asset = outer;
    REQUIRE(!bench.AddHero(0, "Stranger", unrelated).IsNull() && bench.RunGames(2));

    const auto targets = bench.List();
    REQUIRE(targets.Size() == 3);
    CHECK(bench.Says(targets[0], "Hero / Body") && targets[0].path.IsEmpty() &&
          targets[0].role == SkeletalMeshGraphRole::Main);
    CHECK(bench.Says(targets[1], "Caller / Body / Upper") && targets[1].path.View() == "Upper");
    CHECK(bench.Says(targets[2], "Late / Body / PostProcess") &&
          targets[2].role == SkeletalMeshGraphRole::PostProcess);
    for (const AnimationGraphLiveTarget& target : targets) {
        CHECK(target.kind == Kind::Tryout && target.session == bench.games.At(0).session &&
              target.player == AnimationGraphLiveTarget::OnePlayer);
    }
}

// 플레이어가 여럿이면 번호로 구별한다. 하나라도 볼 수 없으면 목록이 없다.
TEST(EditorAnimation_GraphTargetListPlayers) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start(2));
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() &&
            !bench.AddHero(1, "Hero", bench.inner).IsNull() && bench.RunGames(2));
    const auto targets = bench.List();
    REQUIRE(targets.Size() == 2);
    CHECK(bench.Says(targets[0], "Tryout 0 / Hero / Body") &&
          bench.Says(targets[1], "Tryout 1 / Hero / Body"));
    CHECK(!targets[0].IsSame(targets[1]) && !targets[0].IsNamedLike(targets[1]));

    bench.games.At(1).isBusy = true;
    TargetBench::Targets kept(bench.screen.allocator);
    REQUIRE(kept.TryPushBack(AnimationGraphLiveTarget(bench.screen.allocator)));
    const auto listed = bench.Control().ListTargets(kept);
    CHECK(!listed && listed.Error() == ErrorCode::Busy && kept.Size() == 1);
}

// --- 모으기 ---

TEST(EditorAnimation_GraphTargetFollowsTryout) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(2));
    const double stopped = bench.PositionOf(bench.clip);
    const auto rebuilds = bench.window.rebuilds;
    REQUIRE(bench.Choose("Hero / Body") && bench.Kind() == Kind::Tryout);
    CHECK(bench.window.rebuilds == rebuilds + 1 && bench.graphWindow->NeedsUpdate());

    // 게임이 한 프레임 돌면 같은 프레임에 보인다. 이 창의 미리 보기는 멈춰 있다.
    const double before = bench.PositionOf(bench.clip);
    REQUIRE(bench.RunGames(3));
    CHECK(bench.IsRunning(bench.clip) &&
          IsNear(bench.PositionOf(bench.clip) - before, 3.0 * PlayFrame));

    // 창의 Viewport를 닫아도 보인다.
    REQUIRE(bench.content.docks->CloseTab(AnimationGraphEditorViewportTab) && bench.RunGames(1));
    CHECK(IsNear(bench.PositionOf(bench.clip) - before, 4.0 * PlayFrame));

    // 막대는 게임의 재생을 옮긴다.
    REQUIRE(bench.Control().MovePlayback(bench.clip, 0.75f) && bench.RunGames(1));
    CHECK(IsNear(bench.PositionOf(bench.clip), 0.75 + PlayFrame) ||
          IsNear(bench.PositionOf(bench.clip), 0.75));

    // 미리 보기로 돌아오면 멈춘 자리다.
    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.content.docks->InvokeTab(AnimationGraphEditorViewportTab) && bench.Step(0.0) &&
            bench.Step(0.0));
    CHECK(IsNear(bench.PositionOf(bench.clip), stopped));
}

// 불린 그래프면 그 자리의 것을 보고 조작한다.
TEST(EditorAnimation_GraphTargetFollowsCall) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    const auto caller = bench.MakeCaller(FixedId(TargetBench::GameOuterId));
    const ObjectHandle hero = bench.AddHero(0, "Caller", caller);
    REQUIRE(!hero.IsNull() && bench.RunGames(1) && bench.Choose("Caller / Body / Upper") &&
            bench.RunGames(2));
    CHECK(bench.IsRunning(bench.clip) && bench.IsRunning(bench.output));
    REQUIRE(bench.Control().MovePlayback(bench.clip, 0.5f) && bench.RunGames(1));
    CHECK(bench.PositionOf(bench.clip) >= 0.5 && bench.PositionOf(bench.clip) < 0.6);

    // 같은 자리에 다른 그래프가 들어오면 표시가 없다. 캐릭터는 그대로 있어 대상은 남는다.
    PlayedGraphSpec spec;
    const auto unrelated = bench.MakePlayed(spec);
    REQUIRE(unrelated);
    World& world = *bench.games.At(0).world;
    REQUIRE(world.With<SkeletalMeshComponent>(hero, [&](SkeletalMeshComponent& mesh) noexcept {
        return mesh.ApplyLoadedAnimationGraph(caller->asset, unrelated);
    }));
    REQUIRE(bench.RunGames(2));
    CHECK(!bench.IsRunning(bench.clip) && bench.Kind() == Kind::Tryout);
}

// --- 사라짐 ---

// 지금 볼 수 없는 게임은 사라진 것이 아니다.
TEST(EditorAnimation_GraphTargetBusy) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start(2));
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() &&
            !bench.AddHero(1, "Hero", bench.inner).IsNull() && bench.RunGames(1) &&
            bench.Choose("Tryout 1 / Hero / Body") && bench.RunGames(1));
    const double shown = bench.PositionOf(bench.clip);
    bench.games.At(0).isBusy = true;
    REQUIRE(bench.RunGames(2));
    CHECK(bench.Kind() == Kind::Tryout && bench.IsRunning(bench.clip) &&
          bench.PositionOf(bench.clip) == shown);
    bench.games.At(0).isBusy = false;
    REQUIRE(bench.RunGames(1));
    CHECK(IsNear(bench.PositionOf(bench.clip) - shown, 3.0 * PlayFrame));
}

TEST(EditorAnimation_GraphTargetReturnsAfterRestart) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(1) &&
            bench.Choose("Hero / Body") && bench.RunGames(1));
    REQUIRE(bench.games.Stop() && bench.Frame());
    CHECK(bench.Kind() == Kind::Preview);

    // 새 게임에 캐릭터가 늦게 생긴다.
    REQUIRE(bench.games.Start() && bench.RunGames(2));
    CHECK(bench.Kind() == Kind::Preview);
    REQUIRE(!bench.AddHero(0, "hero", bench.inner).IsNull() && bench.RunGames(SearchFrames));
    CHECK(bench.Kind() == Kind::Tryout && bench.IsRunning(bench.clip) &&
          bench.Control().Target().session == bench.games.At(0).session);

    // 캐릭터만 사라져도 돌아온다. 그 게임에서는 다시 찾지 않는다.
    World& world = *bench.games.At(0).world;
    REQUIRE(world.DestroyActor(world.GetOwningActor(bench.Control().Target().component)) &&
            bench.RunGames(2));
    CHECK(bench.Kind() == Kind::Preview);
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(SearchFrames));
    CHECK(bench.Kind() == Kind::Preview);
}

// 같은 이름이 둘이거나 그 사이에 사용자가 고르면 다시 고르지 않는다.
TEST(EditorAnimation_GraphTargetForgets) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(1) &&
            bench.Choose("Hero / Body") && bench.games.Stop() && bench.Frame());
    REQUIRE(bench.Kind() == Kind::Preview && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() &&
            !bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(SearchFrames));
    CHECK(bench.Kind() == Kind::Preview);

    REQUIRE(bench.games.Stop() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.inner).IsNull() && bench.RunGames(1) &&
            bench.Choose("Hero / Body") && bench.games.Stop() && bench.Frame());
    // 이미 Preview지만 사용자가 고른 것이다.
    bench.Control().ChooseTarget(Kind::Preview);
    REQUIRE(bench.games.Start() && !bench.AddHero(0, "Hero", bench.inner).IsNull() &&
            bench.RunGames(SearchFrames));
    CHECK(bench.Kind() == Kind::Preview);
}

// --- 다른 창 ---

TEST(EditorAnimation_GraphTargetFollowsWindow) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.OpenOuter());
    REQUIRE(bench.List().Size() == 1 && bench.Choose("Outer / Upper"));
    CHECK(bench.Kind() == Kind::Window);
    REQUIRE(bench.Step() && bench.Step());
    const double before = bench.PositionOf(bench.clip);
    REQUIRE(bench.IsRunning(bench.clip) && bench.Step());
    CHECK(IsNear(bench.PositionOf(bench.clip) - before, PlayFrame));

    // 그 창을 멈추면 표시가 남고, 막대는 멈춘 채로도 옮긴다.
    bench.SwapWindow();
    REQUIRE(bench.Run(Command::PlayPause));
    bench.SwapWindow();
    REQUIRE(bench.Step() && bench.Step() && bench.Control().MovePlayback(bench.clip, 0.25f) &&
            bench.Step() && bench.Step());
    CHECK(bench.IsRunning(bench.clip) && IsNear(bench.PositionOf(bench.clip), 0.25));

    // 그 창을 닫으면 돌아온다.
    bench.SwapWindow();
    bench.CloseContent();
    bench.SwapWindow();
    REQUIRE(bench.Step());
    CHECK(bench.Kind() == Kind::Preview && bench.List().IsEmpty());
}

// 다른 창은 이 창의 갱신 뒤에 진행한다. 옮긴 뒤의 첫 자료는 아직 앞의 자리다.
TEST(EditorAnimation_GraphTargetWindowMovesLate) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.OpenOuter() && bench.Choose("Outer / Upper") &&
            bench.Step() && bench.Step());
    const AnimationGraphLive& live = bench.graphWindow->Live();
    const uint64 before = bench.Control().TakesBeforeChange();
    CHECK(before == live.TakeCount() + 1);
    REQUIRE(bench.Control().MovePlayback(bench.clip, 0.75f) && bench.Frame());
    CHECK(live.ShownTake() <= before && bench.PositionOf(bench.clip) < 0.5);
    REQUIRE(bench.Step());
    CHECK(live.ShownTake() > before && (IsNear(bench.PositionOf(bench.clip), 0.75) ||
                                        IsNear(bench.PositionOf(bench.clip), 0.75 + PlayFrame)));

    // 이 창의 미리 보기는 진행한 뒤에 모은다.
    bench.Control().ChooseTarget(Kind::Preview);
    CHECK(bench.Control().TakesBeforeChange() == live.TakeCount());
}

// 대상인 창이 스스로 게임의 캐릭터를 따라 하는 중이어도 그 창의 미리 보기는 이어진다.
TEST(EditorAnimation_GraphTargetWindowFollows) {
    TargetBench bench;
    REQUIRE(bench.OpenPaused() && bench.OpenOuter() && bench.games.Start());
    REQUIRE(!bench.AddHero(0, "Hero", bench.MakeCaller(bench.other.asset)).IsNull() &&
            bench.RunGames(1) && bench.Choose("Outer / Upper"));
    bench.SwapWindow();
    REQUIRE(bench.Choose("Hero / Body") && bench.Preview().IsFollowing());
    bench.SwapWindow();
    REQUIRE(bench.Kind() == Kind::Window && bench.Step() && bench.Step());
    const double before = bench.PositionOf(bench.clip);
    REQUIRE(bench.IsRunning(bench.clip) && bench.Step());
    CHECK(IsNear(bench.PositionOf(bench.clip) - before, PlayFrame));
}

} // namespace animation_graph_target_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
