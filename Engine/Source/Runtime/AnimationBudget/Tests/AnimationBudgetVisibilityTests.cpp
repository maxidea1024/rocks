// 화면 안팎과 거리로 정하는 중요도의 시험이다(Docs/Design/AnimationBudget 2.3, 3.2절).
#include "AnimationBudgetScene.h"

#include <Platform/PlatformMath.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>

namespace rocks::test {
namespace animation_budget_visibility_tests_file {

using namespace animation_budget_fixture;

struct ViewedScene : BudgetScene {
    ViewedScene() noexcept {
        // 예산은 넉넉해서, 화면에 있으면 매 프레임 계산한다.
        AnimationBudgetParameters parameters;
        parameters.budgetMs = 1000.0f;
        if (ready) {
            Enable(parameters);
            player = AddPlayer();
            ready = !player.IsNull();
        }
    }

    // 화면 밖에서도 시간은 가고 pose만 멈추는 메시다. 그래서 계산하지 않은 프레임이 드러난다.
    template <class Edit>
    ObjectHandle AddWatched(const Vec3d& location, Edit&& edit) noexcept {
        return Add(location, [&](BudgetedSkeletalMeshComponent& mesh) noexcept {
            mesh.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPose);
            edit(mesh);
        });
    }

    ObjectHandle AddWatched(const Vec3d& location) noexcept {
        return AddWatched(location, [](BudgetedSkeletalMeshComponent&) noexcept {});
    }

    bool LookFromOrigin() noexcept {
        return Look(player, Vec3d::Zero());
    }

    bool IsPlanned(uint32 count) noexcept {
        return Budget().Stats().planned == count;
    }

    ObjectHandle player;
};

// 시점을 받기 전에는 모두 화면에 있고, 벗어난 뒤 1초가 지나면 계산하지 않는다. 돌아온 프레임에는
// 바로 계산하고, 그동안의 움직임을 모션 벡터에 넣지 않는다.
TEST(AnimationBudgetVisibility_StopsOffScreenAndReturnsAtOnce) {
    ViewedScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle near = scene.AddWatched(InView);
    const ObjectHandle far = scene.AddWatched(OutOfView);
    REQUIRE(!near.IsNull() && !far.IsNull());
    CHECK(scene.CountFresh(far, 5) == 5);

    REQUIRE(scene.LookFromOrigin());
    // 1초 동안은 화면에 있는 것으로 본다.
    scene.Run(10);
    CHECK(scene.IsFresh(far) && scene.IsPlanned(2));
    scene.Run(FramesUntilUnseen - 10);
    CHECK(scene.CountFresh(far, 6) == 0 && scene.IsPlanned(1));
    CHECK(scene.CountFresh(near, 6) == 6);

    REQUIRE(scene.Look(scene.player, Vec3d(0.0, OutOfView.y, 0.0)));
    scene.Run();
    CHECK(scene.IsFresh(far) && scene.IsStill() && scene.IsPlanned(2));
    scene.Run();
    CHECK(scene.IsFresh(far) && !scene.IsStill());

    // 시점이 사라지면 모두 화면에 있는 것으로 본다.
    scene.Run(FramesUntilUnseen);
    CHECK(scene.IsPlanned(1));
    REQUIRE(scene.Current().With<PlayerController>(
        scene.player, [](PlayerController& value) noexcept { value.SetSceneView(nullptr); }));
    scene.Run();
    CHECK(scene.IsPlanned(2) && scene.IsFresh(near));
}

// 화면에 있던 시간은 시간 배율과 상관없이 센다.
TEST(AnimationBudgetVisibility_SlowMotionDoesNotKeepMeshesOnScreen) {
    ViewedScene scene;
    REQUIRE(scene.ready);
    REQUIRE(!scene.Add(OutOfView).IsNull());
    scene.Run();
    REQUIRE(scene.Current().SetTimeDilation(0.1) && scene.LookFromOrigin());
    scene.Run(10);
    CHECK(scene.IsPlanned(1));
    scene.Run(FramesUntilUnseen - 10);
    CHECK(scene.IsPlanned(0));
}

// 상자를 여유 거리만큼 키워 화면 바로 밖의 것을 멈추지 않는다.
TEST(AnimationBudgetVisibility_MarginKeepsNearbyMeshes) {
    ViewedScene scene;
    REQUIRE(scene.ready && scene.LookFromOrigin());
    // 화면의 끝은 y = 100이고 여유는 500이다.
    const ObjectHandle mesh = scene.AddWatched(Vec3d(500.0, 400.0, 0.0));
    REQUIRE(!mesh.IsNull());
    scene.Run(FramesUntilUnseen);
    CHECK(scene.CountFresh(mesh, 4) == 4);
    REQUIRE(scene.settings.Assign("animation_budget.visibility_margin", "0"));
    scene.Run(FramesUntilUnseen);
    CHECK(scene.CountFresh(mesh, 4) == 0);
}

// 플레이어 가운데 하나라도 보면 화면에 있다.
TEST(AnimationBudgetVisibility_AnyLocalPlayerCounts) {
    ViewedScene scene;
    REQUIRE(scene.ready && scene.LookFromOrigin());
    const ObjectHandle mesh = scene.AddWatched(OutOfView);
    REQUIRE(!mesh.IsNull());
    scene.Run(FramesUntilUnseen);
    CHECK(scene.CountFresh(mesh, 4) == 0);
    REQUIRE(scene.Look(scene.AddPlayer(), Vec3d(0.0, OutOfView.y, 0.0)));
    CHECK(scene.CountFresh(mesh, 4) == 4);
}

// 그리지 않는 메시는 화면 밖이다. 숨긴 채 그림자를 드리우는 것은 아니다.
TEST(AnimationBudgetVisibility_HiddenMeshesAreOffScreen) {
    ViewedScene scene;
    REQUIRE(scene.ready && scene.LookFromOrigin());
    const ObjectHandle mesh = scene.AddWatched(InView);
    REQUIRE(!mesh.IsNull());
    REQUIRE(scene.Mesh(mesh,
                       [](BudgetedSkeletalMeshComponent& c) noexcept { c.SetHiddenInGame(true); }));
    scene.Run(FramesUntilUnseen);
    CHECK(scene.CountFresh(mesh, 4) == 0);
    REQUIRE(scene.Mesh(
        mesh, [](BudgetedSkeletalMeshComponent& c) noexcept { c.SetCastHiddenShadow(true); }));
    CHECK(scene.CountFresh(mesh, 4) == 4);
}

// useOwnerVisibility면 소유 Actor의 다른 부품이 보이는 동안 화면에 있다.
TEST(AnimationBudgetVisibility_OwnerPartsKeepTheMeshOnScreen) {
    ViewedScene scene;
    REQUIRE(scene.ready && scene.LookFromOrigin());
    const ObjectHandle mesh = scene.AddWatched(OutOfView);
    REQUIRE(!mesh.IsNull());
    ObjectHandle owner;
    REQUIRE(
        scene.Mesh(mesh, [&](BudgetedSkeletalMeshComponent& c) noexcept { owner = c.GetOwner(); }));
    auto part = scene.Current().AddComponent<BoxComponent>(owner);
    REQUIRE(part);
    REQUIRE(scene.Current().With<BoxComponent>(part.Value(), [](BoxComponent& box) noexcept {
        box.SetHiddenInGame(false);
        CHECK(box.SetRelativeLocation(InView));
    }));
    scene.Run(FramesUntilUnseen);
    CHECK(scene.CountFresh(mesh, 4) == 0);
    REQUIRE(scene.Mesh(
        mesh, [](BudgetedSkeletalMeshComponent& c) noexcept { c.useOwnerVisibility = true; }));
    CHECK(scene.CountFresh(mesh, 4) == 4);
    REQUIRE(scene.Current().With<BoxComponent>(
        part.Value(), [](BoxComponent& box) noexcept { box.SetHiddenInGame(true); }));
    scene.Run(FramesUntilUnseen);
    CHECK(scene.CountFresh(mesh, 4) == 0);
}

// 화면 밖에서도 pose가 필요하다고 정한 메시는 계속 계산한다. 컴포지션을 재생하는 동안만인 값도
// 있다.
TEST(AnimationBudgetVisibility_TickOptionCanKeepThePose) {
    ViewedScene scene;
    REQUIRE(scene.ready && scene.LookFromOrigin());
    const ObjectHandle mesh = scene.Add(OutOfView);
    REQUIRE(!mesh.IsNull());
    REQUIRE(scene.Mesh(mesh, [](BudgetedSkeletalMeshComponent& c) noexcept {
        CHECK(c.VisibilityBasedPoseTick() ==
              VisibilityBasedPoseTick::OnlyTickAnimationCompositionsWhenNotRendered);
        c.SetVisibilityBasedPoseTick(VisibilityBasedPoseTick::AlwaysTickPoseAndRefreshBones);
    }));
    scene.Run(FramesUntilUnseen);
    CHECK(scene.CountFresh(mesh, 4) == 4 && scene.IsPlanned(1));

    REQUIRE(scene.Mesh(mesh, [](BudgetedSkeletalMeshComponent& c) noexcept {
        c.SetVisibilityBasedPoseTick(
            VisibilityBasedPoseTick::OnlyTickAnimationCompositionsAndRefreshBonesWhenPlaying);
    }));
    scene.Run();
    CHECK(scene.IsPlanned(0));
    REQUIRE(scene.Apply(Attack, scene.Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm)));
    REQUIRE(!scene.Play(Attack).IsNull());
    scene.Run(10);
    CHECK(scene.IsPlanned(1) && scene.IsArm(PlayedRoot + PlayedArm));
}

// updateOffScreen인 것은 중요한 차례로 정한 수만 화면 밖에서 계산한다.
TEST(AnimationBudgetVisibility_OffScreenCandidatesAreLimited) {
    ViewedScene scene;
    REQUIRE(scene.ready && scene.LookFromOrigin());
    AnimationBudgetParameters parameters;
    parameters.budgetMs = 1000.0f;
    parameters.maxOffScreenComponents = 1;
    scene.Budget().SetParameters(parameters);
    ObjectHandle meshes[3];
    for (usize index = 0; index < 3; ++index) {
        meshes[index] = scene.AddWatched(OutOfView, [&](BudgetedSkeletalMeshComponent& c) noexcept {
            AnimationBudgetPriority priority;
            priority.updateOffScreen = true;
            priority.significance = static_cast<float>(index);
            CHECK(c.SetBudgetPriority(priority));
        });
        REQUIRE(!meshes[index].IsNull());
    }

    scene.Run(FramesUntilUnseen);
    CHECK(scene.IsPlanned(1));
    CHECK(scene.CountFresh(meshes[2], 4) == 4 && scene.CountFresh(meshes[1], 4) == 0 &&
          scene.CountFresh(meshes[0], 4) == 0);

    // 예산이 모자라면 드물게 계산하고, 보이지 않으므로 보간하지 않는다.
    parameters = BudgetScene::Tight();
    parameters.budgetMs = 0.1f;
    parameters.maxInterpolatedComponents = 100;
    parameters.maxOffScreenComponents = 8;
    parameters.minQuality = 0.0f;
    scene.Budget().SetParameters(parameters);
    ObjectHandle more[4];
    for (ObjectHandle& mesh : more) {
        mesh = scene.AddWatched(OutOfView, [](BudgetedSkeletalMeshComponent& c) noexcept {
            AnimationBudgetPriority priority;
            priority.updateOffScreen = true;
            priority.significance = 0.5f;
            CHECK(c.SetBudgetPriority(priority));
        });
        REQUIRE(!mesh.IsNull());
    }

    // 중요도가 0인 meshes[0]은 후보가 아니다.
    scene.Run(60);
    CHECK(scene.IsPlanned(6) && scene.Budget().Stats().fullRate == 0);
    int moved = 0;
    float last = scene.ArmOf(more[3]);
    for (int frame = 0; frame < 20; ++frame) {
        scene.Run();
        const float now = scene.ArmOf(more[3]);
        // 바뀐 pose는 그 프레임에 계산한 것이다.
        CHECK(now == last || scene.IsFresh(more[3]));
        moved += now != last ? 1 : 0;
        last = now;
    }

    CHECK(moved > 0 && moved < 12);
}

// 가까운 것이 중요하다. 함수를 바꾸면 그 값을 쓴다.
TEST(AnimationBudgetVisibility_SignificanceComesFromDistance) {
    ViewedScene scene;
    REQUIRE(scene.ready);
    // 하나만 매 프레임 계산할 수 있다.
    AnimationBudgetParameters parameters = BudgetScene::Tight();
    parameters.budgetMs = 2.0f;
    parameters.fullRateFalloff = 0.1f;
    scene.Budget().SetParameters(parameters);
    ObjectHandle meshes[4];
    constexpr double Distances[] = {9000.0, 300.0, 6000.0, 12000.0};
    for (usize index = 0; index < 4; ++index) {
        meshes[index] = scene.Add(
            Vec3d(Distances[index], 0.0, 0.0),
            [](BudgetedSkeletalMeshComponent& c) noexcept { c.autoCalculateSignificance = true; });
        REQUIRE(!meshes[index].IsNull());
    }

    scene.Run(60);
    CHECK(scene.Budget().Stats().fullRate == 1);
    CHECK(scene.CountFresh(meshes[1], 20) == 20);
    CHECK(scene.CountFresh(meshes[0], 20) < 20 && scene.CountFresh(meshes[3], 20) < 20);

    const ObjectHandle chosen = meshes[3];
    int calls = 0;
    scene.Budget().SetSignificanceFunction(
        AnimationBudgetSubsystem::SignificanceFunction::CreateLambda(
            [&calls, chosen](BudgetedSkeletalMeshComponent& mesh) noexcept {
                ++calls;
                return mesh.Handle() == chosen ? 3.0f : platform::PlatformMath::QuietNaN<float>();
            }));
    scene.Run();
    CHECK(calls == 4);
    scene.Run(60);
    CHECK(scene.CountFresh(meshes[3], 20) == 20 && scene.CountFresh(meshes[1], 20) < 20);

    scene.Budget().SetSignificanceFunction({});
    scene.Run(60);
    CHECK(scene.CountFresh(meshes[1], 20) == 20);
}

// 중요도 함수 안에서 함수를 바꾸고, 등록을 풀고, 새 메시를 만들어도 된다.
TEST(AnimationBudgetVisibility_SignificanceFunctionMayChangeTheCrowd) {
    ViewedScene scene;
    REQUIRE(scene.ready);
    ObjectHandle meshes[3];
    for (ObjectHandle& mesh : meshes) {
        mesh = scene.Add(InView, [](BudgetedSkeletalMeshComponent& c) noexcept {
            c.autoCalculateSignificance = true;
        });
        REQUIRE(!mesh.IsNull());
    }

    scene.Run(3);
    int firstCalls = 0;
    int secondCalls = 0;
    scene.Budget().SetSignificanceFunction(
        AnimationBudgetSubsystem::SignificanceFunction::CreateLambda(
            [&](BudgetedSkeletalMeshComponent& mesh) noexcept {
                ++firstCalls;
                scene.Budget().SetSignificanceFunction(
                    AnimationBudgetSubsystem::SignificanceFunction::CreateLambda(
                        [&secondCalls](BudgetedSkeletalMeshComponent&) noexcept {
                            ++secondCalls;
                            return 1.0f;
                        }));
                if (mesh.Handle() == meshes[0]) {
                    scene.Budget().Unregister(mesh);
                    (void)scene.Mesh(meshes[2], [&](BudgetedSkeletalMeshComponent& c) noexcept {
                        CHECK(scene.Current().DestroyActor(c.GetOwner()));
                    });
                    (void)scene.Add(InView);
                }

                return 1.0f;
            }));
    scene.Run();
    CHECK(firstCalls == 2 && secondCalls == 0);
    scene.Run();
    // 남은 것은 두 번째 메시와 새 메시이고, 함수를 쓰는 것은 두 번째 메시뿐이다.
    CHECK(secondCalls == 1 && scene.IsPlanned(2));
}

} // namespace animation_budget_visibility_tests_file
} // namespace rocks::test
