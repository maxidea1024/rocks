#include "AnimationPostProcessRig.h"
#include "PoseUpdateRig.h"

#include <Base/Compiler.h>
#include <WorldIntegration/Components/PreviewBoneOffset.h>

#include <Base/InitializerList.h>

// pose를 보간하는 도중에 그래프, 메시, leader, 설정이 바뀌는 시험이다(Docs/Design/AnimationBudget
// 2.4, 5.1절).
namespace rocks::test {
namespace skeletal_mesh_pose_update_change_tests_file {

using namespace pose_update_fixture;
using graph_component_fixture::CalmArm;
using graph_component_fixture::FastestArm;
using graph_component_fixture::PostArm;
using graph_component_fixture::PostStrength;
using Mode = PoseUpdateMode;
using GraphPoseRig = StepRig<graph_component_fixture::PostRig>;

constexpr float Middle = (CalmArm + FastestArm) * 0.5f;

// 0.25초의 pose로 옮기는 중이다: 보이는 것은 1.5번째, 계산한 것은 2번째 Tick의 pose다.
bool StartsMoving(PoseRig& rig) noexcept {
    return rig.ready && rig.PlayMoving() && rig.Tick(Step) &&
           rig.TickWith(Step, MakeStep(Mode::Interpolate, true, 0.5f)) &&
           rig.IsArm(ReferenceArm + 1.5f * ArmPerStep);
}

// 애니메이션 그래프의 pose도 같은 규칙으로 건너뛰고 보간한다.
TEST(SkeletalMeshPoseUpdate_AnimationGraph) {
    GraphPoseRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.Tick(Step) && rig.IsArm(CalmArm));
    REQUIRE(rig.Set("Speed", 1.0f));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Hold, false)));
    CHECK(rig.IsArm(CalmArm));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Hold, true)));
    CHECK(rig.IsArm(FastestArm));
    REQUIRE(rig.Set("Speed", 0.0f));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, true, 0.5f)));
    CHECK(rig.IsArm(Middle));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false)));
    CHECK(rig.IsArm(CalmArm));
}

// 후처리는 계산한 pose에 한 번만 들어간다. 보이는 pose에서 이어 계산하면 더한 것이 쌓인다.
TEST(SkeletalMeshPoseUpdate_PostProcess) {
    GraphPoseRig rig;
    REQUIRE(rig.ready && rig.UseGraph() && rig.UsePost() && rig.Tick(Step));
    REQUIRE(rig.IsArm(CalmArm + PostArm));
    for (uint32 tick = 0; tick < 2 * Interval; ++tick) {
        REQUIRE(rig.TickWith(Step, StepOf(Mode::Interpolate, tick)));
        CHECK(rig.IsArm(CalmArm + PostArm));
    }

    REQUIRE(rig.Set(PostStrength, 0.0f));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, true, 0.5f)));
    CHECK(rig.IsArm(CalmArm + PostArm * 0.5f));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false)));
    CHECK(rig.IsArm(CalmArm));
    REQUIRE(rig.Set(PostStrength, 1.0f));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Hold, false)));
    CHECK(rig.IsArm(CalmArm));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Hold, true)));
    CHECK(rig.IsArm(CalmArm + PostArm));
}

// 참조 pose 강제는 다음 계산에서 바로 나오고, 풀면 바로 돌아온다.
TEST(SkeletalMeshPoseUpdate_ForceReferencePose) {
    PoseRig rig;
    REQUIRE(StartsMoving(rig));
    REQUIRE(rig.Edit([](SkeletalMeshComponent& c) noexcept { c.SetForceRefPose(true); }));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, true, 0.5f)));
    CHECK(rig.IsReference());
    // 참조 pose인 동안에는 옮길 것이 없다.
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false)));
    CHECK(rig.IsReference());
    REQUIRE(rig.Edit([](SkeletalMeshComponent& c) noexcept { c.SetForceRefPose(false); }));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false, 0.5f)));
    CHECK(rig.IsArm(ReferenceArm + 5.0f * ArmPerStep));
}

// 애니메이션이나 뼈대 갱신을 끄면 그때 보이던 pose에 머물고, 켜면 다시 움직인다.
TEST(SkeletalMeshPoseUpdate_StopsWithAnimation) {
    for (const bool usesSkeletonFlag : {false, true}) {
        PoseRig rig;
        REQUIRE(StartsMoving(rig));
        const auto enable = [&](bool value) noexcept {
            return rig.Edit([&](SkeletalMeshComponent& c) noexcept {
                if (usesSkeletonFlag) {
                    c.SetNoSkeletonUpdate(!value);
                } else {
                    c.SetEnableAnimation(value);
                }
            });
        };
        REQUIRE(enable(false));
        for (const PoseUpdateStep& step :
             {MakeStep(Mode::Interpolate, false), MakeStep(Mode::Interpolate, true, 0.5f),
              MakeStep(Mode::Hold, true), PoseUpdateStep{}}) {
            REQUIRE(rig.TickWith(Step, step));
            CHECK(rig.IsArm(ReferenceArm + 1.5f * ArmPerStep));
        }

        REQUIRE(enable(true) && rig.Tick(0.0));
        const float expected = ReferenceArm + 30.0f * rig.ClipTime();
        CHECK(rig.IsArm(expected));
    }
}

// 메시를 바꾸거나 leader를 걸거나 컴포넌트를 없애도 옛 pose를 읽지 않는다.
TEST(SkeletalMeshPoseUpdate_ChangesOwnerOfPose) {
    const PoseUpdateStep skip = MakeStep(Mode::Interpolate, false, 0.5f);
    {
        PoseRig rig;
        REQUIRE(StartsMoving(rig) && rig.ApplyMesh(HeroAsset) && rig.TickWith(Step, skip));
        CHECK(rig.IsArm(ReferenceArm + 3.0f * ArmPerStep));
    }

    {
        PoseRig rig;
        REQUIRE(StartsMoving(rig));
        const ObjectHandle moving = rig.component;
        const ObjectHandle leader = rig.fixture.AddMesh();
        rig.component = leader;
        REQUIRE(!leader.IsNull() && rig.SetMesh(HeroAsset) && rig.ApplyMesh(HeroAsset));
        rig.component = moving;
        const auto follow = [&](ObjectHandle target) noexcept {
            return rig.With([&](SkeletalMeshComponent& c) noexcept {
                return c.SetLeaderPoseComponent(target).IsOk();
            });
        };
        REQUIRE(follow(leader) && rig.TickWith(Step, skip));
        CHECK(rig.IsReference());
        REQUIRE(follow(ObjectHandle{}) && rig.TickWith(0.0, skip));
        CHECK(rig.IsArm(ReferenceArm + 30.0f * rig.ClipTime()));
    }

    {
        PoseRig rig;
        REQUIRE(StartsMoving(rig));
        REQUIRE(rig.fixture.world->DestroyComponent(rig.component) && rig.fixture.world->Tick(0.0));
        CHECK(!rig.TickWith(Step, skip));
    }
}

#if ROCKS_WITH_EDITOR_DATA
// 편집기가 옮긴 본은 보이는 pose 위에 한 번만 더한다. 넣거나 빼면 바로 보인다.
TEST(SkeletalMeshPoseUpdate_PreviewBoneOffset) {
    constexpr float Shift = 5.0f;
    PoseRig rig;
    REQUIRE(StartsMoving(rig));
    const Name arm = rig.N("arm");
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c
            .SetPreviewBoneOffset(
                arm, Transform(Quatd::Identity(), Vec3d(Shift, 0.0, 0.0), Vec3d::One()))
            .IsOk();
    }));
    CHECK(rig.IsArm(ReferenceArm + 2.0f * ArmPerStep + Shift));
    // 밖에서 계산한 다음 Tick은 바로 계산한다.
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false, 0.5f)));
    CHECK(rig.IsArm(ReferenceArm + 3.0f * ArmPerStep + Shift));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, true, 0.5f)));
    CHECK(rig.IsArm(ReferenceArm + 3.5f * ArmPerStep + Shift));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const Optional<Transform> base = c.FindPreviewBoneBase(arm);
        return base && Near(static_cast<float>(base->translation.x),
                            ReferenceArm + 3.5f * ArmPerStep, Tolerance);
    }));
    REQUIRE(rig.TickWith(Step, MakeStep(Mode::Interpolate, false)));
    CHECK(rig.IsArm(ReferenceArm + 4.0f * ArmPerStep + Shift));
    REQUIRE(rig.With(
        [&](SkeletalMeshComponent& c) noexcept { return c.RemovePreviewBoneOffset(arm); }));
    CHECK(rig.IsArm(ReferenceArm + 5.0f * ArmPerStep));
}
#endif

} // namespace skeletal_mesh_pose_update_change_tests_file
} // namespace rocks::test
