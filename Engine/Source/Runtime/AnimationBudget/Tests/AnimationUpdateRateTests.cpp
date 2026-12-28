// 화면 크기로 정한 간격이 플레이어와 예산을 만나는 시험이다(Docs/Design/AnimationBudget 6장).
#include "AnimationBudgetScene.h"

#include <Core/Math/Color.h>
#include <Gameplay/Pawn.generated.h>
#include <Gameplay/Pawn.h>

namespace rocks::test {
namespace animation_update_rate_tests_file {

using namespace animation_budget_fixture;

constexpr float Far = 0.1f;

struct UpdateRateScene : BudgetScene {
    using BudgetScene::BudgetScene;

    // 화면 크기로 간격을 정하고 보간하지 않는 메시를 actor에 단다.
    ObjectHandle AddRated(ObjectHandle actor) noexcept {
        return AddTo(actor, InView, [](BudgetedSkeletalMeshComponent& mesh) noexcept {
            PoseUpdateRateParameters parameters;
            parameters.maxInterpolatedInterval = 1;
            mesh.SetEnableUpdateRateOptimizations(true);
            CHECK(mesh.SetPoseUpdateRateParameters(parameters));
        });
    }

    ObjectHandle SpawnEmpty() noexcept {
        auto spawned = Current().SpawnActor<mesh_fixture::EmptyActor>(SpawnParams{});
        return spawned ? spawned.Value() : ObjectHandle{};
    }

    // 멀리 보이는 것으로 알리고 한 프레임을 진행한다.
    void RunFar(ObjectHandle mesh) noexcept {
        CHECK(Mesh(mesh, [](BudgetedSkeletalMeshComponent& value) noexcept {
            value.SetRenderedScreenSize(Far);
        }));
        Run();
    }

    // 멀리 보이는 동안 새 pose가 보인 프레임의 수다. 처음 몇 프레임은 세지 않는다.
    int CountFar(ObjectHandle mesh, int frames) noexcept {
        constexpr int SettleFrames = 6;
        int fresh = 0;
        for (int frame = -SettleFrames; frame < frames; ++frame) {
            RunFar(mesh);
            fresh += frame >= 0 && IsFresh(mesh) ? 1 : 0;
        }

        return fresh;
    }
};

// 플레이어가 조종하는 Pawn과 그가 만든 Actor의 메시는 늘 계산한다. 놓으면 다시 드물게 계산한다.
TEST(AnimationUpdateRate_PlayerMeshes) {
    UpdateRateScene scene;
    REQUIRE(scene.ready);
    auto pawn = scene.Current().SpawnActor<Pawn>();
    const ObjectHandle weapon = scene.SpawnEmpty();
    const ObjectHandle player = scene.AddPlayer();
    REQUIRE(pawn && !weapon.IsNull() && !player.IsNull());
    REQUIRE(scene.Current().With<Actor>(
        weapon, [&](Actor& actor) noexcept { CHECK(actor.SetInstigator(pawn.Value())); }));
    const ObjectHandle body = scene.AddRated(pawn.Value());
    const ObjectHandle held = scene.AddRated(weapon);
    REQUIRE(!body.IsNull() && !held.IsNull());
    CHECK(scene.CountFar(body, 12) == 4 && scene.CountFar(held, 12) == 4);

    const auto isPlayers = [&]() noexcept {
        auto controlled = scene.Current().With<Actor>(
            pawn.Value(), [](Actor& actor) noexcept { return actor.HasPlayerController(); });
        return controlled && controlled.Value();
    };
    CHECK(!isPlayers());
    REQUIRE(scene.Current().With<PlayerController>(
        player, [&](PlayerController& value) noexcept { CHECK(value.Possess(pawn.Value())); }));
    CHECK(isPlayers());
    CHECK(scene.CountFar(body, 12) == 12 && scene.CountFar(held, 12) == 12);

    REQUIRE(scene.Current().With<PlayerController>(
        player, [](PlayerController& value) noexcept { value.UnPossess(); }));
    CHECK(!isPlayers());
    CHECK(scene.CountFar(body, 12) == 4 && scene.CountFar(held, 12) == 4);
}

// 예산이 배분하는 동안에는 예산의 간격을 쓰고, 끄면 화면 크기로 돌아온다.
TEST(AnimationUpdateRate_BudgetWins) {
    UpdateRateScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.AddRated(scene.SpawnEmpty());
    REQUIRE(!mesh.IsNull());
    CHECK(scene.CountFar(mesh, 12) == 4);
    AnimationBudgetParameters plenty;
    plenty.budgetMs = 1000.0f;
    scene.Enable(plenty);
    CHECK(scene.CountFar(mesh, 12) == 12);
    scene.Budget().SetEnabled(false);
    CHECK(scene.CountFar(mesh, 12) == 4);
}

// 간격은 메시가 진행한 Tick으로 센다. 두 프레임에 한 번 진행하는 메시는 여섯 프레임에 한 번
// 계산한다.
TEST(AnimationUpdateRate_CountsTheTicksOfTheMesh) {
    UpdateRateScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.AddRated(scene.SpawnEmpty());
    REQUIRE(!mesh.IsNull());
    uint32 evaluated = 0;
    REQUIRE(scene.CountFinalized(evaluated));
    REQUIRE(scene.Current().SetTickInterval(mesh, 2.0 * FrameSeconds));
    for (int frame = 0; frame < 12; ++frame) {
        scene.RunFar(mesh);
    }

    evaluated = 0;
    for (int frame = 0; frame < 36; ++frame) {
        scene.RunFar(mesh);
    }

    CHECK(evaluated == 6);
}

// 전용 서버는 그리지 않으므로 숨긴 메시와 같다. 본을 계산하라고 한 메시만 네 Tick에 한 번 한다.
TEST(AnimationUpdateRate_DedicatedServer) {
    UpdateRateScene scene(true);
    REQUIRE(scene.ready);
    const ObjectHandle mesh = scene.AddRated(scene.SpawnEmpty());
    REQUIRE(!mesh.IsNull());
    REQUIRE(scene.Mesh(mesh, [](BudgetedSkeletalMeshComponent& value) noexcept {
        value.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
    }));
    CHECK(scene.CountFar(mesh, 12) == 3);
}

#if ROCKS_DEBUG_DRAWING
// CVar나 컴포넌트의 필드로 켠다. 이 기능을 쓰지 않는 메시에는 적지 않는다.
TEST(AnimationUpdateRate_DrawsTheInterval) {
    UpdateRateScene scene;
    REQUIRE(scene.ready);
    auto* const texts = scene.Current().GetSubsystem<DebugTextSubsystem>();
    REQUIRE(texts != nullptr);
    const ObjectHandle mesh = scene.AddRated(scene.SpawnEmpty());
    REQUIRE(!mesh.IsNull() && !scene.Add().IsNull());
    const auto isShown = [&](StringView expected, const Color& color) noexcept {
        texts->Clear();
        scene.RunFar(mesh);
        const Span<const DebugTextEntry> entries = texts->Texts();
        return entries.Size() == 1 && entries[0].text.View() == expected &&
               entries[0].color == color;
    };
    scene.RunFar(mesh);
    CHECK(texts->Texts().IsEmpty());
    REQUIRE(scene.settings.Assign("animation_update_rate.debug_draw", "true"));
    CHECK(isShown("1/3 0.10", Color::Blue()));
    REQUIRE(scene.settings.Assign("animation_update_rate.debug_draw", "false"));
    texts->Clear();
    scene.RunFar(mesh);
    CHECK(texts->Texts().IsEmpty());
    // 예산이 정한 step을 쓰는 동안에는 적지 않는다.
    REQUIRE(scene.settings.Assign("animation_update_rate.debug_draw", "true"));
    AnimationBudgetParameters plenty;
    plenty.budgetMs = 1000.0f;
    scene.Enable(plenty);
    scene.Run(2);
    texts->Clear();
    scene.RunFar(mesh);
    CHECK(texts->Texts().IsEmpty());
    scene.Budget().SetEnabled(false);
    REQUIRE(scene.settings.Assign("animation_update_rate.debug_draw", "false"));
    scene.Run(2);
    REQUIRE(scene.Mesh(mesh, [](BudgetedSkeletalMeshComponent& value) noexcept {
        CHECK(value.SetPoseUpdateRateParameters(PoseUpdateRateParameters{}));
        value.SetDisplayDebugUpdateRateOptimizations(true);
    }));
    CHECK(isShown("1/3 I 0.10", Color::Blue()));
}
#endif // ROCKS_DEBUG_DRAWING

} // namespace animation_update_rate_tests_file
} // namespace rocks::test
