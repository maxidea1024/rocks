#include "PhysicsPoseRig.h"
#include "PoseUpdateRig.h"

#include <Base/InitializerList.h>
#include <World/World.h>

// 화면 크기로 정한 간격이 스켈레탈 메시에 닿는 시험이다(Docs/Design/AnimationBudget 6장). 움직이는
// 단일 클립의 arm 이동은 10 + 30 × 초다. 화면 크기는 시험이 렌더 장면 대신 알린다.
namespace rocks::test {
namespace skeletal_mesh_pose_update_rate_tests_file {

using namespace pose_update_fixture;

constexpr float Far = 0.1f;
constexpr float Close = 2.0f;
constexpr float OutOfView = -1.0f;

struct RateRig : PoseRig {
    RateRig() noexcept {
        ready = ready && SetMesh(HeroAsset) && ApplyMesh(HeroAsset) && PlayMoving() &&
                Edit([](SkeletalMeshComponent& mesh) noexcept {
                    mesh.SetEnableUpdateRateOptimizations(true);
                });
    }

    // 화면 크기를 알리고 한 Tick을 진행한다. 지금 시간의 pose가 보이면 참이다.
    bool TickAt(float screenSize) noexcept {
        CHECK(Edit([screenSize](SkeletalMeshComponent& mesh) noexcept {
            mesh.SetRenderedScreenSize(screenSize);
        }));
        CHECK(Tick(Step));
        return IsArm(10.0f + 30.0f * ClipTime());
    }

    int32 CountFresh(float screenSize, int32 ticks) noexcept {
        int32 fresh = 0;
        for (int32 tick = 0; tick < ticks; ++tick) {
            fresh += TickAt(screenSize) ? 1 : 0;
        }

        return fresh;
    }

    // 보이는 pose가 바뀐 Tick의 수다.
    int32 CountMoved(float screenSize, int32 ticks) noexcept {
        int32 moved = 0;
        for (int32 tick = 0; tick < ticks; ++tick) {
            const float before = ArmX();
            (void)TickAt(screenSize);
            moved += IsArm(before) ? 0 : 1;
        }

        return moved;
    }

    bool Hold() noexcept {
        PoseUpdateRateParameters parameters;
        parameters.maxInterpolatedInterval = 1;
        return With([&](SkeletalMeshComponent& mesh) noexcept {
            return mesh.SetPoseUpdateRateParameters(parameters).IsOk();
        });
    }
};

// 시간은 매 Tick 진행하고 pose만 세 Tick에 한 번 계산한다. 끄면 다시 매번 계산한다.
TEST(SkeletalMeshPoseUpdateRate_FarMeshSkipsEvaluations) {
    RateRig rig;
    REQUIRE(rig.ready && rig.Hold());
    CHECK(rig.CountFresh(Close, 6) == 6);
    (void)rig.CountFresh(Far, 3);
    const float before = rig.ClipTime();
    (void)rig.TickAt(Far);
    CHECK(Near(rig.ClipTime(), before + static_cast<float>(Step), Tolerance) ||
          rig.ClipTime() < before);
    CHECK(rig.CountFresh(Far, 12) == 4);
    REQUIRE(rig.Edit([](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetEnableUpdateRateOptimizations(false);
    }));
    CHECK(rig.CountFresh(Far, 6) == 6);
}

// 렌더 장면이 없는 World처럼 화면 크기를 듣지 못하면 매번 계산한다.
TEST(SkeletalMeshPoseUpdateRate_NeedsAScreenSize) {
    RateRig rig;
    REQUIRE(rig.ready && rig.Hold());
    for (int32 tick = 0; tick < 12; ++tick) {
        REQUIRE(rig.Tick(Step));
        CHECK(rig.IsArm(10.0f + 30.0f * rig.ClipTime()));
    }
}

// 1초가 지나면 네 Tick에 한 번이다. 돌아온 Tick에는 지금 pose가 바로 보인다.
TEST(SkeletalMeshPoseUpdateRate_OffScreenMesh) {
    RateRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.TickAt(Close));
    (void)rig.CountFresh(OutOfView, 12);
    CHECK(rig.CountFresh(OutOfView, 12) == 3);
    while (rig.TickAt(OutOfView)) {
    }

    CHECK(rig.TickAt(Far));
    CHECK(rig.IsStill());
}

// 숨겼다가 보인 Tick에는 화면 크기를 듣기 전이라도 지금 pose가 보인다.
TEST(SkeletalMeshPoseUpdateRate_ShownAgain) {
    RateRig rig;
    REQUIRE(rig.ready);
    CHECK(rig.TickAt(Close));
    REQUIRE(rig.Edit([](SkeletalMeshComponent& mesh) noexcept { mesh.SetVisibility(false); }));
    (void)rig.CountFresh(OutOfView, 12);
    CHECK(rig.CountFresh(OutOfView, 12) == 3);
    while (rig.TickAt(OutOfView)) {
    }

    REQUIRE(rig.Edit([](SkeletalMeshComponent& mesh) noexcept { mesh.SetVisibility(true); }));
    REQUIRE(rig.Tick(Step));
    CHECK(rig.IsArm(10.0f + 30.0f * rig.ClipTime()) && rig.IsStill());
}

// 숨겨도 그림자를 드리우는 메시는 그림자가 보이므로 화면 크기로 정한다.
TEST(SkeletalMeshPoseUpdateRate_HiddenShadow) {
    RateRig rig;
    REQUIRE(rig.ready && rig.Hold());
    REQUIRE(rig.Edit([](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetVisibility(false);
        mesh.SetCastHiddenShadow(true);
    }));
    (void)rig.CountFresh(Close, 12);
    CHECK(rig.CountFresh(Close, 12) == 12);
    (void)rig.CountFresh(Far, 12);
    CHECK(rig.CountFresh(Far, 12) == 4);
    REQUIRE(
        rig.Edit([](SkeletalMeshComponent& mesh) noexcept { mesh.SetCastHiddenShadow(false); }));
    (void)rig.CountFresh(Close, 12);
    CHECK(rig.CountFresh(Close, 12) == 3);
}

// 간격이 바뀌어도 시간과 이벤트는 매 Tick 계산할 때와 같다.
TEST(SkeletalMeshPoseUpdateRate_EventsKeepTheirFrames) {
    PoseRig plain;
    RateRig rated;
    REQUIRE(plain.ready && rated.ready);
    for (PoseRig* rig : {&plain, static_cast<PoseRig*>(&rated)}) {
        REQUIRE(rig->PlayMoving(true));
        const MutableComposition data = rig->Pose("Body", "DefaultSlot", PlayedRoot, PlayedArm);
        REQUIRE(data && rig->AddEvent(data, "hit", 0.5f, 0.0f, false) &&
                rig->AddEvent(data, "trail", 0.25f, 1.25f, false) && rig->Apply(Attack, data) &&
                !rig->Play(Attack).IsNull());
    }

    constexpr float Sizes[] = {Close, 0.8f, Far, OutOfView, Far};
    for (const float size : Sizes) {
        for (int32 tick = 0; tick < 10; ++tick) {
            REQUIRE(plain.Tick(Step));
            (void)rated.TickAt(size);
            CHECK(plain.ClipTime() == rated.ClipTime());
            CHECK(SameRecords(plain, rated, {"A", "B", "step", "swing", "hit", "trail"}));
        }
    }

    CHECK(plain.recorder.Has(AllEnded()));
}

// 숨긴 leader는 그려지는 follower의 화면 크기를 쓴다. 모두 숨기면 화면에 없는 것이다.
TEST(SkeletalMeshPoseUpdateRate_LeaderUsesItsFollowers) {
    RateRig rig;
    REQUIRE(rig.ready && rig.Hold());
    const ObjectHandle leader = rig.component;
    ObjectHandle actor;
    REQUIRE(rig.Edit([&](SkeletalMeshComponent& mesh) noexcept { actor = mesh.GetOwner(); }));
    auto added = rig.fixture.world->AddComponent<SkeletalMeshComponent>(actor);
    REQUIRE(added);
    const ObjectHandle follower = added.Value();
    const auto follow = [&](auto&& edit) noexcept {
        return rig.fixture.world->With<SkeletalMeshComponent>(follower, edit).IsOk();
    };
    REQUIRE(follow(
        [&](SkeletalMeshComponent& mesh) noexcept { CHECK(mesh.SetLeaderPoseComponent(leader)); }));
    REQUIRE(rig.Edit([](SkeletalMeshComponent& mesh) noexcept { mesh.SetVisibility(false); }));
    const auto count = [&](float screenSize) noexcept {
        int32 fresh = 0;
        for (int32 tick = 0; tick < 12; ++tick) {
            CHECK(follow([&](SkeletalMeshComponent& mesh) noexcept {
                mesh.SetRenderedScreenSize(screenSize);
            }));
            CHECK(rig.Tick(Step));
            fresh += rig.IsArm(10.0f + 30.0f * rig.ClipTime()) ? 1 : 0;
        }

        return fresh;
    };
    (void)count(Close);
    CHECK(count(Close) == 12);
    (void)count(Far);
    CHECK(count(Far) == 4);
    REQUIRE(follow([](SkeletalMeshComponent& mesh) noexcept { mesh.SetVisibility(false); }));
    (void)count(Close);
    CHECK(count(Close) == 3);
}

// 바깥이 정한 step이 있는 Tick에는 그것을 쓴다.
TEST(SkeletalMeshPoseUpdateRate_ExternalStepWins) {
    RateRig rig;
    REQUIRE(rig.ready && rig.Hold());
    (void)rig.CountFresh(Far, 6);
    for (int32 tick = 0; tick < 9; ++tick) {
        rig.Next(MakeStep(StepMode::EveryFrame, true));
        CHECK(rig.TickAt(Far));
    }

    (void)rig.CountFresh(Far, 3);
    CHECK(rig.CountFresh(Far, 12) == 4);
}

// 끄면 매번 계산한다. 보간을 끄면 그 사이의 pose를 그대로 둔다.
TEST(SkeletalMeshPoseUpdateRate_Settings) {
    RateRig rig;
    REQUIRE(rig.ready);
    (void)rig.CountFresh(Far, 6);
    CHECK(rig.CountMoved(Far, 12) == 12);
    REQUIRE(rig.settings.Assign("animation_update_rate.interpolation", "false"));
    (void)rig.CountFresh(Far, 6);
    CHECK(rig.CountMoved(Far, 12) == 4);
    REQUIRE(rig.settings.Assign("animation_update_rate.enabled", "false"));
    CHECK(rig.CountFresh(Far, 12) == 12);
    REQUIRE(rig.settings.Assign("animation_update_rate.enabled", "true"));
    (void)rig.CountFresh(Far, 6);
    CHECK(rig.CountFresh(Far, 12) == 4);
}

#if !ROCKS_BUILD_RELEASE
// 억지로 정한 간격은 화면에 있는 메시에만 쓰고, 긴 간격도 억지로 보간할 수 있다.
TEST(SkeletalMeshPoseUpdateRate_ForceVariables) {
    RateRig rig;
    REQUIRE(rig.ready && rig.Hold());
    REQUIRE(rig.settings.Assign("animation_update_rate.debug_force_interval", "5"));
    (void)rig.CountFresh(Close, 5);
    CHECK(rig.CountFresh(Close, 10) == 2);
    REQUIRE(rig.settings.Assign("animation_update_rate.debug_force_interpolation", "true"));
    (void)rig.CountFresh(Close, 5);
    CHECK(rig.CountMoved(Close, 10) == 10);
    (void)rig.CountFresh(OutOfView, 12);
    CHECK(rig.CountFresh(OutOfView, 12) == 3);
    REQUIRE(rig.settings.Assign("animation_update_rate.debug_force_interval", "0"));
    (void)rig.CountFresh(Close, 3);
    CHECK(rig.CountFresh(Close, 12) == 12);
}
#endif // !ROCKS_BUILD_RELEASE

// 래그돌이 섞이는 동안에는 간격과 상관없이 매 Tick 계산하고, 끄면 다시 드물게 계산한다.
TEST(SkeletalMeshPoseUpdateRate_RagdollIsAlwaysEvaluated) {
    constexpr float ArmPerSecond = 30.0f;
    PhysicsPoseRig rig;
    REQUIRE(rig.ready);
    rig.Inspect(rig.mesh, [](SkeletalMeshComponent& mesh) noexcept {
        PoseUpdateRateParameters parameters;
        parameters.maxInterpolatedInterval = 1;
        CHECK(mesh.SetPoseUpdateRateParameters(parameters));
        mesh.SetEnableUpdateRateOptimizations(true);
    });
    const auto countEvaluated = [&]() noexcept {
        int32 evaluated = 0;
        for (int32 frame = 0; frame < 12; ++frame) {
            rig.FrameAfter(
                [](SkeletalMeshComponent& mesh) noexcept { mesh.SetRenderedScreenSize(Far); });
            rig.Inspect(rig.mesh, [&](SkeletalMeshComponent& mesh) noexcept {
                const float arm = mesh.AnimationComponentPose()[Arm].translation.x;
                evaluated +=
                    Near(arm, ReferenceArm + ArmPerSecond * mesh.Position(), Tolerance) ? 1 : 0;
            });
        }

        return evaluated;
    };
    (void)countEvaluated();
    CHECK(countEvaluated() == 4);
    rig.Inspect(rig.mesh, [](SkeletalMeshComponent& mesh) noexcept {
        mesh.SetSimulatePhysics(true);
        CHECK(mesh.ShouldBlendPhysicsBones());
    });
    CHECK(countEvaluated() == 12);
    rig.Inspect(rig.mesh,
                [](SkeletalMeshComponent& mesh) noexcept { mesh.SetSimulatePhysics(false); });
    (void)countEvaluated();
    CHECK(countEvaluated() == 4);
}

// 건너뛰고 보간하는 Tick은 매번 계산할 때보다 더 할당하지 않는다.
TEST(SkeletalMeshPoseUpdateRate_DoesNotAllocate) {
    RateRig rig;
    REQUIRE(rig.ready);
    const auto countAllocations = [&](float screenSize) noexcept {
        (void)rig.CountFresh(screenSize, 16);
        rig.fixture.worldAllocator.DisableFailure();
        (void)rig.CountFresh(screenSize, 24);
        return rig.fixture.worldAllocator.Attempts();
    };
    const uint64 everyTick = countAllocations(Close);
    CHECK(countAllocations(Far) <= everyTick);
    CHECK(countAllocations(OutOfView) <= everyTick);
}

TEST(SkeletalMeshPoseUpdateRate_RejectsInvalidParameters) {
    RateRig rig;
    REQUIRE(rig.ready && rig.Hold());
    (void)rig.CountFresh(Far, 3);
    CHECK(rig.With([](SkeletalMeshComponent& mesh) noexcept {
        PoseUpdateRateParameters parameters;
        parameters.offScreenInterval = 0;
        return mesh.SetPoseUpdateRateParameters(parameters).Error() == ErrorCode::InvalidArgument;
    }));
    // 앞서 정한 값(보간하지 않음)이 남아 있다.
    CHECK(rig.CountFresh(Far, 12) == 4);
}

} // namespace skeletal_mesh_pose_update_rate_tests_file
} // namespace rocks::test
