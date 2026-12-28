#include "AnimationBlendComponentRig.h"

#include <Animation/RootMotionMode.generated.h>

#include <Base/InitializerList.h>

// 컴포넌트가 재생하는 애니메이션 블렌드의 pose와 커브 시험이다(Docs/Design/AnimationBlend 6.6,
// 8.2절): morph 커브, 관성 블렌드, 동기 마커, 시작 pose.
namespace rocks::test {
namespace skeletal_mesh_animation_blend_pose_tests_file {

using namespace blend_component_fixture;

constexpr float SlowMorph = 0.25f;
constexpr float FastMorph = 0.75f;
constexpr float PlayedArm = 60.0f;
constexpr float PlayedMorph = 1.0f;

MutableBlend MorphBlend(BlendRig& rig) noexcept {
    MutableBlend blend = rig.NewBlend();
    const bool filled =
        blend && rig.AddMorph(blend, 0, SlowMorph) && rig.AddMorph(blend, 1, FastMorph);
    return filled ? blend : MutableBlend{};
}

// 커브를 섞은 값이 morph가 된다. 커브를 끄면 0이다.
TEST(SkeletalMeshBlendPose_Morph) {
    BlendRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(MorphBlend(rig), 0.5f) && rig.Tick(0.25));
    CHECK(rig.IsMorph((SlowMorph + FastMorph) * 0.5f));
    REQUIRE(rig.SetInput(1.0f) && rig.Tick(0.25));
    CHECK(rig.IsMorph(FastMorph));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAllowAnimCurveEvaluation(false);
        return true;
    }) && rig.Tick(0.25));
    CHECK(rig.IsMorph(0.0f) && rig.IsPose(0.0f, FastArm));
}

// 블렌드에서 컴포지션으로, 다시 블렌드로 관성 블렌드로 넘어간다. 커브도 이어진다.
TEST(SkeletalMeshBlendPose_Inertial) {
    BlendRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(MorphBlend(rig), 0.0f) && rig.Tick(HalfBlend));
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 0.0f, PlayedArm, PlayedMorph);
    REQUIRE(data);
    data->blendIn.mode = CompositionBlendMode::Inertial;
    data->blendOut.mode = CompositionBlendMode::Inertial;
    REQUIRE(rig.Apply(Attack, data) && !rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, Blended(SlowArm, PlayedArm)) &&
          rig.IsMorph(Blended(SlowMorph, PlayedMorph)));
    REQUIRE(rig.Tick(HalfBlend) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, PlayedArm) && rig.IsMorph(PlayedMorph));

    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        return c.StopAllAnimationCompositions().IsOk();
    }) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, Blended(PlayedArm, SlowArm)) &&
          rig.IsMorph(Blended(PlayedMorph, SlowMorph)));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, SlowArm) && rig.IsMorph(SlowMorph) && rig.IsAtPosition(0.75f));
}

// 마커를 쓰면 SetPosition은 이끄는 표본을 그 위치에 놓고 나머지를 같은 마커에 맞춘다.
TEST(SkeletalMeshBlendPose_MarkerPosition) {
    constexpr float Input = 0.25f;
    constexpr float SlowSeconds = 0.5f;
    for (const bool marked : {false, true}) {
        BlendRig rig;
        REQUIRE(rig.ready);
        const MutableBlend blend = rig.NewBlend();
        REQUIRE(blend && BlendRig::MakeRootMove(blend));
        // R은 Slow의 한가운데이지만 Fast에서는 4분의 1이다.
        if (marked) {
            REQUIRE(rig.AddMarker(blend, 0, "L", 0.0f) &&
                    rig.AddMarker(blend, 0, "R", SlowSeconds) &&
                    rig.AddMarker(blend, 1, "L", 0.0f) && rig.AddMarker(blend, 1, "R", 0.5f) &&
                    BlendRig::Layout(*blend));
        }

        REQUIRE(rig.SetMode(RootMotionMode::None) && rig.PlayBlend(blend, Input) &&
                rig.Tick(0.125) && rig.With([](SkeletalMeshComponent& c) noexcept {
                    return c.SetPosition(0.5f, false).IsOk();
                }) &&
                rig.Tick(0.0));
        const float fastSeconds = marked ? 0.5f : 0.5f * FastLength;
        const float root = RootSpeed * ((1.0f - Input) * SlowSeconds + Input * fastSeconds);
        CHECK(rig.IsAtPosition(0.5f) && rig.IsPose(root, ArmAt(Input)));
    }
}

// useRefPoseOnInitAnim이면 로드하고 첫 Tick까지 참조 pose다.
TEST(SkeletalMeshBlendPose_ReferenceOnInit) {
    BlendRig rig;
    REQUIRE(rig.ready && rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetUseRefPoseOnInitAnim(true);
        return true;
    }) && rig.PlayBlend(rig.NewBlend(), 1.0f));
    CHECK(rig.IsReference() && rig.HasBlend());
    REQUIRE(rig.Tick(0.0));
    CHECK(rig.IsPose(0.0f, FastArm));
}

} // namespace skeletal_mesh_animation_blend_pose_tests_file
} // namespace rocks::test
