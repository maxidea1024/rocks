#include "MotionWarpingScene.h"

#include <World/Movement/RootMotionModifierContext.h>
#include <World/Movement/RootMotionMove.h>

// 한 진행에 움직임이 여럿인 경우의 시험이다(Docs/Design/MotionWarping 4.2, 4.7절). 이동이 메시보다
// 늦게 돌면 메시가 갖고 있던 움직임이 이번 진행의 움직임 앞에 온다.
namespace rocks::test {
namespace motion_warping_source_tests_file {

using namespace motion_warping_fixture;

constexpr Vec3 Forward(Speed* CompositionLength, 0.0f, 0.0f);
constexpr Vec3d Ledge(120.0, 40.0, 30.0);
constexpr float TurnDegrees = 180.0f;

// 이동 컴포넌트처럼 움직임을 직접 가져가는 Actor다. 시험이 순서를 정해 부른다.
struct MoverScene : WarpScene {
    MoverScene() noexcept {
        const auto registered = RegisterNativeClass<MoverActor>(fixture.types);
        hasToken = registered.IsOk();
        if (!ready || !hasToken) {
            ready = false;
            return;
        }

        token = registered.Value();
        const auto actor = Current().SpawnActor<MoverActor>(SpawnParams{});
        const auto mesh = actor ? Current().AddComponent<SkeletalMeshComponent>(actor.Value())
                                : Result<ObjectHandle>::Failure(actor.Error());
        ready = mesh.IsOk();
        if (!ready) {
            return;
        }

        runner.actor = actor.Value();
        runner.mesh = mesh.Value();
        component = runner.mesh;
        ready = SetMesh(HeroAsset) && ApplyMesh(HeroAsset) && MakeRoot();
        runner.warping = ready ? AddWarping(runner.actor) : ObjectHandle{};
        bool isAttached = false;
        ready =
            ready &&
            Warping([&](MotionWarpingComponent& c) noexcept { isAttached = notices.Attach(c); }) &&
            isAttached;
    }

    ~MoverScene() {
        if (fixture.world) {
            CHECK(fixture.world->Shutdown());
        }

        fixture.world.Reset();
        if (hasToken) {
            CHECK(fixture.types.Unregister(token).IsOk());
        }
    }

    // 시간을 진행하고 고친 움직임으로 Actor를 옮긴다. 목록의 항목 수를 돌려준다.
    usize MoveBy(double seconds) noexcept {
        Optional<Transform3f> motion;
        usize count = 0;
        CHECK(With([&](SkeletalMeshComponent& c) noexcept {
            motion = c.AdvanceRootMotion(seconds);
            count = c.RootMotionSources().Size();
            return true;
        }));
        if (!motion) {
            return 0;
        }

        RootMotionModifierContext context;
        context.provider = runner.mesh;
        context.deltaSeconds = seconds;
        Transform3f modified = *motion;
        CHECK(Warping([&](MotionWarpingComponent& c) noexcept {
            modified = c.ModifyRootMotion(context, *motion);
        }));
        CHECK(Current().With<SceneComponent>(runner.mesh, [&](SceneComponent& root) noexcept {
            const Transform placed(root.WorldQuaternion(), root.WorldLocation(),
                                   root.WorldScale3D());
            const RootMotionMove move = ConvertRootMotionToWorld(placed, placed, modified);
            CHECK(root.SetRelativeLocation(root.WorldLocation() + move.translation).IsOk() &&
                  root.SetRelativeRotation(move.rotation * root.WorldQuaternion()).IsOk());
        }));
        return count;
    }

    TypeRegistrationToken token{};
    bool hasToken = false;
};

// 뒤 재생의 구간은 앞 재생이 옮기고 돌린 자리에서 맞춘다.
TEST(MotionWarpingSources_AfterAnotherPlayback) {
    MoverScene scene;
    const MutableComposition turning =
        scene.ready ? scene.Travel(Vec3(0.0f, Speed, 0.0f), {}) : MutableComposition{};
    REQUIRE(turning && scene.Turn(turning, TurnDegrees) && scene.Apply(Attack, turning) &&
            scene.Apply(Wave, scene.Travel(Forward, {{"Ledge"}})) &&
            scene.SetTarget("Ledge", Ledge, 30.0));
    REQUIRE(!scene.Play(Attack).IsNull() && scene.Tick(0.5));
    REQUIRE(!scene.Play(Wave).IsNull());
    CHECK(scene.MoveBy(static_cast<double>(WindowEnd)) == 2);
    CHECK(IsNear(scene.Location(), Ledge) && Near(scene.Yaw(), 30.0, PlaceTolerance));
    CHECK(scene.notices.Is("UBE") && scene.notices.EndsWith(MotionWarpWindowEnd::Reached));
}

// 같은 재생이 목록에 두 번 있어도 구간의 상태는 하나다.
TEST(MotionWarpingSources_SamePlaybackTwice) {
    MoverScene scene;
    const MutableComposition turning =
        scene.ready ? scene.Travel(Forward, {{"Ledge"}}) : MutableComposition{};
    REQUIRE(turning && scene.Turn(turning, TurnDegrees) && scene.Apply(Attack, turning) &&
            scene.SetTarget("Ledge", Ledge, 30.0));
    REQUIRE(!scene.Play(Attack).IsNull() && scene.Tick(0.5));
    CHECK(scene.MoveBy(0.25) == 2);
    CHECK(IsNear(scene.Location(), Ledge) && Near(scene.Yaw(), 30.0, PlaceTolerance));
    CHECK(scene.notices.Is("UBE") && scene.notices.EndsWith(MotionWarpWindowEnd::Reached));
}

} // namespace motion_warping_source_tests_file
} // namespace rocks::test
