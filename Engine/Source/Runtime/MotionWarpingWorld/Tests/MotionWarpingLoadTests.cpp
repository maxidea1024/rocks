#include "../../WorldIntegration/Tests/AnimationCompositionLoadTestSupport.h"
#include "../Private/MotionWarpingSettings.h"
#include "WarpNoticeRecorder.h"

#include <Core/Move.h>
#include <MotionWarping/MotionWarpEventSettings.generated.h>
#include <MotionWarpingWorld/MotionWarpingWorldModule.h>

#include <Base/InitializerList.h>

// 컴포지션을 아직 읽는 중인 재생의 시험이다(Docs/Design/MotionWarping 4.3, 4.7절).
namespace rocks::test {
namespace motion_warping_load_tests_file {

using namespace composition_load_fixture;
using motion_warping_fixture::WarpNoticeRecorder;

constexpr Vec3d Goal(80.0, 20.0, 10.0);
constexpr float WindowStart = 0.25f;
constexpr float WindowEnd = 0.75f;
constexpr double GoalTolerance = 1.0e-2;

struct WarpLoadScene {
    WarpLoadScene() noexcept : notices(rig.allocator) {
        isReady = rig.ready && RegisterMotionWarpingWorldTypes(rig.modules) &&
                  RegisterMotionWarpingSettings(*rig.settings->context) &&
                  rig.settings->context->Sync() && rig.SpawnHero() && AddWarping();
    }

    ~WarpLoadScene() {
        // 알림의 기록이 World보다 먼저 사라지지 않게 한다.
        if (rig.world) {
            CHECK(rig.world->Shutdown());
            rig.world.Reset();
        }
    }

    WarpLoadScene(const WarpLoadScene&) = delete;
    WarpLoadScene& operator=(const WarpLoadScene&) = delete;

    bool AddWarping() noexcept {
        ObjectHandle owner;
        const bool isRoot = rig.With(rig.hero, [&](SkeletalMeshComponent& c) noexcept {
            owner = c.GetOwner();
            return true;
        }) && rig.world->With<Actor>(owner, [&](Actor& actor) noexcept {
            return actor.SetRootComponent(rig.hero);
        });
        const auto added = rig.world->AddComponent<MotionWarpingComponent>(owner);
        warping = added ? added.Value() : ObjectHandle{};
        bool isAttached = false;
        return isRoot && Warping([&](MotionWarpingComponent& c) noexcept {
                   isAttached = notices.Attach(c) &&
                                c.SetTargetTransform(rig.N("Goal"), Goal, Rotator<double>());
               }) &&
               isAttached;
    }

    template <class Call>
    bool Warping(Call&& call) noexcept {
        return rig.world
            ->With<MotionWarpingComponent>(
                warping, [&](MotionWarpingComponent& value) noexcept { call(value); })
            .IsOk();
    }

    ErrorCode AddWindow(Handle handle) noexcept {
        ErrorCode error = ErrorCode::NotFound;
        (void)Warping([&](MotionWarpingComponent& c) noexcept {
            MotionWarpEventSettings settings(rig.allocator);
            settings.target = rig.N("Goal");
            settings.ignoreHeight = false;
            const auto added = c.AddWindow(handle, WindowStart, WindowEnd, Move(settings));
            error = added ? ErrorCode::None : added.Error();
        });
        return error;
    }

    void Run(double seconds) noexcept {
        for (double passed = 0.0; passed < seconds; passed += FrameSeconds) {
            CHECK(rig.world->Tick(FrameSeconds));
        }
    }

    Vec3d Location() noexcept {
        Vec3d location;
        CHECK(rig.world->With<SceneComponent>(rig.hero, [&](const SceneComponent& value) noexcept {
            location = value.WorldLocation();
        }));
        return location;
    }

    LoadRig rig;
    WarpNoticeRecorder notices;
    ObjectHandle warping;
    bool isReady = false;
};

// 읽는 동안에는 아무것도 하지 않고, 다 읽어 재생을 시작하면 더한 구간에서 목표에 닿는다.
TEST(MotionWarpingLoad_WindowOfWaitingPlayback) {
    WarpLoadScene scene;
    REQUIRE(scene.isReady);
    const Handle handle = scene.rig.Play(Dash);
    REQUIRE(!handle.IsNull() && scene.rig.IsLoading(handle));
    CHECK(scene.AddWindow(handle) == ErrorCode::None);
    scene.Run(1.0);
    CHECK(scene.rig.IsLoading(handle) && scene.notices.Is("") && scene.Location() == Vec3d());

    REQUIRE(scene.rig.Settle() && !scene.rig.IsLoading(handle));
    scene.Run(1.0);
    CHECK(scene.notices.Count('B') == 1 && scene.notices.Count('E') == 1 &&
          scene.notices.EndsWith(MotionWarpWindowEnd::Reached));
    CHECK((scene.Location() - Goal).Length() < GoalTolerance);
}

// 읽지 못한 재생에 더한 구간은 알림 없이 사라진다.
TEST(MotionWarpingLoad_FailedPlayback) {
    WarpLoadScene scene;
    REQUIRE(scene.isReady);
    const Handle handle = scene.rig.Play(Broken);
    REQUIRE(!handle.IsNull() && scene.AddWindow(handle) == ErrorCode::None);
    REQUIRE(scene.rig.Settle());
    scene.Run(1.0);
    CHECK(scene.notices.Is("") && scene.Location() == Vec3d());
    CHECK(scene.AddWindow(handle) == ErrorCode::StaleHandle);
    CHECK(scene.Warping([&](MotionWarpingComponent& c) noexcept { CHECK(!c.IsTickEnabled()); }));
}

} // namespace motion_warping_load_tests_file
} // namespace rocks::test
