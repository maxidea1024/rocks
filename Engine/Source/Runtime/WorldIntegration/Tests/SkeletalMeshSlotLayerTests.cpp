#include "SlotLayerRig.h"
#include "SlotLayerLogTestSupport.h"

#include <Animation/BranchFilter.generated.h>
#include <AnimationRuntime/Composition/AnimationCompositionPlacedSegment.h>
#include <AnimationRuntime/Tests/CompositionClipTestSupport.h>
#include <Base/Compiler.h>
#include <Core/Move.h>
#include <TestSupport/MathTestSupport.h>
#include <WorldIntegration/Components/AnimationSlotLayer.generated.h>
#include <WorldIntegration/Components/AnimationSlotLayer.h>

#include <Base/InitializerList.h>

// 슬롯 레이어 시험이다(Docs/Design/AnimationComposition 7.2절). 메시는 root와 arm(기준 이동 x = 10)
// 두 본이고 회전이 없어, component 공간의 arm x는 두 이동의 합이다.
namespace rocks::test {
namespace skeletal_mesh_slot_layer_tests_file {

using namespace composition_component_fixture;
namespace mesh_fixture = skinned_mesh_component_tests_file;

using composition_test::EditClip;

using mesh_fixture::ClipAsset;
using mesh_fixture::ErrorOf;
using mesh_fixture::HeroAsset;
using mesh_fixture::SkeletonAsset;

// 설정이 없으면 DefaultSlot이 온몸을 덮는다. 단일 클립이 없는 컴포넌트다.
TEST(SkeletalMeshSlotLayer_DefaultWholeBody) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept { return c.SlotLayers().IsEmpty(); }));
    REQUIRE(!rig.Play(Attack).IsNull());
    CHECK(rig.IsReference());
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f));
    // 끝까지 재생하면 참조 pose로 돌아간다. 블렌드 아웃의 가운데(1.875초)도 본다.
    REQUIRE(rig.Tick(1.625));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.recorder.Has(AllEnded()));
    CHECK(rig.IsReference());
}

// DefaultSlot이라는 이름이 아직 없을 때 준비한 레이어도, 이름이 생긴 뒤의 재생을 덮는다.
TEST(SkeletalMeshSlotLayer_DefaultSlotNamedLater) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Wave, rig.Pose("Face", "FaceSlot", 9.0f, 9.0f)));
    REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsReference());
    REQUIRE(rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 가지 마스크는 그 가지의 본만 바꾼다.
TEST(SkeletalMeshSlotLayer_Branches) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 20.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 30.0f));

    // 재생 중에 설정을 바꾸면 다음 평가부터 쓴다. 깊이 2에 걸쳐 늘면 root는 절반, arm은 전부다.
    REQUIRE(rig.SetLayers({{"UpperBody", "root", 2}}));
    CHECK(rig.IsPose(0.0f, 30.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, 30.0f));
    REQUIRE(rig.SetLayers({{"UpperBody", {}}}) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 레이어는 적은 순서로 덮는다. 뒤의 온몸 레이어는 앞의 것을 가린다.
TEST(SkeletalMeshSlotLayer_Order) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 4.0f, 12.0f)) &&
            rig.Apply(Wave, rig.Pose("Upper", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"DefaultSlot", {}}, {"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && !rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(4.0f, 30.0f));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}, {"DefaultSlot", {}}}) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(4.0f, 12.0f));
}

// 온몸을 모두 덮는 레이어는 바탕과 앞 레이어를 가린다. 뒤의 가지 레이어는 그 위에 덮이고, 덮던
// 재생이 블렌드 아웃하면 가려졌던 것이 바로 다시 보인다.
TEST(SkeletalMeshSlotLayer_CoveredBase) {
    constexpr float CoverMorph = 0.25f;
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip());
    REQUIRE(rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 4.0f, 12.0f, CoverMorph)) &&
            rig.Apply(Wave, rig.Pose("Upper", "UpperBody", 2.0f, 30.0f)));
    // UpperBody는 앞에서 가려지고, 뒤에서 다시 덮는다.
    REQUIRE(rig.SetLayers({{"UpperBody", {}}, {"DefaultSlot", {}}, {"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(1.0));
    CHECK(rig.IsPose(4.0f, 12.0f) && rig.IsMorph(CoverMorph));
    REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(4.0f, 30.0f) && rig.IsMorph(CoverMorph));
    // 1.875초: Attack의 가중은 절반이라 앞의 UpperBody(온몸, 가중 1)가 절반 보인다.
    REQUIRE(rig.Tick(0.375));
    CHECK(rig.IsPose(3.0f, 30.0f));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 가지 레이어의 mesh 공간 가산은 가지 밖에 있는 조상의 회전을 읽는다.
TEST(SkeletalMeshSlotLayer_MeshSpaceAdditive) {
    constexpr float QuarterTurn = math::HalfPi<float>;
    SlotRig rig;
    REQUIRE(rig.ready);
    // 단일 클립은 root를 Z로 90도 돌린다: X축이 Y축이 된다.
    auto clip = mesh_fixture::MakeAnimatedClip(rig.fixture.allocator, rig.assets.skeleton, {});
    SoftObjectRef<AnimationAsset> reference(rig.fixture.allocator);
    REQUIRE(clip && reference.TryAssign(ClipAsset, {}));
    // 방금 만든 사본이라 아직 아무도 읽지 않는다.
    AnimationClipShared& base = const_cast<AnimationClipShared&>(*clip);
    base.playback.curves.Clear();
    base.playback.tracks[Root].rotation[0] =
        Quat::FromUnitAxisAngle(Vec3(0.0f, 0.0f, 1.0f), QuarterTurn);
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.PlayAnimation(reference, true).IsOk() && c.ApplyLoadedClip(ClipAsset, clip).IsOk();
    }));

    // 가산은 arm을 mesh 공간의 X로 90도 돌린다: Y축이 Z축이 된다.
    const MutableComposition data = rig.Pose("Upper", "UpperBody", 0.0f, ReferenceArm);
    REQUIRE(data);
    AnimationClipData& additive = EditClip(data->clips[0]);
    additive.additiveType = AdditiveType::MeshSpaceRotation;
    additive.additiveBasePose = AdditiveBasePose::RefPose;
    additive.playback.tracks[Arm].rotation[0] =
        Quat::FromUnitAxisAngle(Vec3(1.0f, 0.0f, 0.0f), QuarterTurn);
    data->tracks[0].additiveType = AdditiveType::MeshSpaceRotation;
    REQUIRE(rig.Apply(Wave, data) && rig.SetLayers({{"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        const Quat turned = c.ComponentSpaceTransforms()[Arm].rotation;
        const Vec3 axis = turned.RotateVector(Vec3(1.0f, 0.0f, 0.0f));
        return Near(axis.x, 0.0f, PoseTolerance) && Near(axis.y, 0.0f, PoseTolerance) &&
               Near(axis.z, 1.0f, PoseTolerance);
    }));
}

// 가지 안의 가상 본은 가지 밖의 대상 본에서 계산한다. 가지가 다른 두 레이어는 서로 섞이지 않는다.
TEST(SkeletalMeshSlotLayer_VirtualBoneAndTwoBranches) {
    constexpr uint16 Leg = 2;
    constexpr uint16 Virtual = 3;
    constexpr float PlayedArm = 30.0f;
    constexpr float WaveLeg = 30.0f;
    constexpr float AttackLeg = 50.0f;
    SlotRig rig;
    REQUIRE(rig.ready);
    {
        auto borrowed = rig.assets.Write();
        REQUIRE(borrowed);
        SkeletalMesh* mesh = mesh_fixture::Get(borrowed.Value());
        REQUIRE(mesh != nullptr && rig.assets.AddBone(*mesh, "leg", 0, Vec3d(0.0, 20.0, 0.0)));
    }

    VirtualBone bone;
    bone.sourceBone = rig.N("arm");
    bone.targetBone = rig.N("leg");
    bone.name = rig.N("VB leg");
    REQUIRE(rig.assets.skeleton.virtualBones.TryPushBack(bone) && rig.ApplyMesh(HeroAsset));
    REQUIRE(rig.With(
        [&](SkeletalMeshComponent& c) noexcept { return c.BoneIndex(bone.name) == Virtual; }));

    const auto make = [&](StringView group, StringView slot, float arm, float leg) noexcept {
        MutableComposition made = rig.Pose(group, slot, 0.0f, arm);
        ClipPlaybackTrack track(rig.fixture.allocator);
        const bool filled = made && track.translation.TryPushBack(Vec3(0.0f, leg, 0.0f)) &&
                            track.rotation.TryPushBack(Quat::Identity()) &&
                            track.scale.TryPushBack(Vec3(1.0f, 1.0f, 1.0f)) &&
                            EditClip(made->clips[0]).playback.trackToBone.TryPushBack(Leg) &&
                            EditClip(made->clips[0]).playback.tracks.TryPushBack(Move(track));
        return filled ? Move(made) : MutableComposition{};
    };
    REQUIRE(rig.Apply(Wave, make("Upper", "UpperBody", PlayedArm, WaveLeg)) &&
            rig.Apply(Attack, make("Lower", "LowerBody", 99.0f, AttackLeg)) &&
            rig.SetLayers({{"UpperBody", "arm"}, {"LowerBody", "leg"}}));
    const auto isAt = [&](uint16 index, float x, float y) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            const Vec3 at = c.ComponentSpaceTransforms()[index].translation;
            return Near(at.x, x, PoseTolerance) && Near(at.y, y, PoseTolerance);
        });
    };

    // 가상 본은 Wave의 leg 자리에 있고, leg 자체는 가지 밖이라 기준 pose다.
    REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(isAt(Arm, PlayedArm, 0.0f) && isAt(Leg, 0.0f, 20.0f) && isAt(Virtual, 0.0f, WaveLeg));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(isAt(Arm, PlayedArm, 0.0f) && isAt(Leg, 0.0f, AttackLeg) && isAt(Virtual, 0.0f, WaveLeg));
}

// 바탕을 건너뛴 프레임에 할당이 실패하면 그 프레임은 단일 클립이다. 앞 프레임의 pose가 남지 않는다.
TEST(SkeletalMeshSlotLayer_CoveredAllocationFailures) {
    constexpr uint64 MaxAttempts = 256;
    constexpr float HeldArm = 25.0f;
    constexpr float NextMorph = 0.25f;
    bool finished = false;
    uint32 fellBack = 0;
    for (uint64 attempt = 1; attempt <= MaxAttempts && !finished; ++attempt) {
        SlotRig rig;
        REQUIRE(rig.ready && rig.HoldClip(0.5f) &&
                rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
        // 커브가 있는 재생이 블렌드 없이 이어받는다.
        const MutableComposition next = rig.Pose("Body", "DefaultSlot", 4.0f, 12.0f, NextMorph);
        REQUIRE(next);
        next->blendIn.time = 0.0f;
        REQUIRE(rig.Apply(Wave, next) && !rig.Play(Attack).IsNull() && rig.Tick(0.5));
        CHECK(rig.IsPose(2.0f, 30.0f));
        const Handle handle = rig.Play(Wave);
        REQUIRE(!handle.IsNull());
        NFailAllocator& allocator = rig.fixture.worldAllocator;
        allocator.FailOnAttempt(attempt);
        const bool ticked = rig.Tick(0.25);
        finished = allocator.Attempts() < attempt;
        allocator.DisableFailure();
        REQUIRE(ticked);
        const bool isPlayed = rig.IsPose(4.0f, 12.0f);
        CHECK(isPlayed || !finished);
        // 시간이 흐르지 못한 프레임은 앞의 재생이 남는다.
        if (!isPlayed && rig.IsAt(handle, "A", 0.25f)) {
            ++fellBack;
            CHECK(rig.IsPose(0.0f, HeldArm));
        }

        REQUIRE(rig.Tick(0.25));
        CHECK(rig.IsPose(4.0f, 12.0f) && rig.IsMorph(NextMorph));
    }

    CHECK(finished && fellBack > 0);
}

// 단일 클립의 pose와 커브 위에 덮고, 끝나면 단일 클립으로 돌아간다.
TEST(SkeletalMeshSlotLayer_OverSingleClip) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip() && rig.Tick(HalfBlend));
    CHECK(rig.IsReference() && rig.IsMorph(ClipMorph));
    REQUIRE(rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f, 0.25f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, 20.0f) && rig.IsMorph((ClipMorph + 0.25f) * 0.5f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f) && rig.IsMorph(0.25f));
    REQUIRE(rig.Tick(2.0));
    CHECK(rig.IsReference() && rig.IsMorph(ClipMorph));

    // 커브가 없는 재생: 온몸 레이어는 바탕의 커브를 가중만큼 줄인다. 가지 레이어는 가중이 1이면
    // 그대로 둔다(본에 연결하지 않은 커브 — UnlinkedCurve).
    REQUIRE(rig.Apply(Wave, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(2.0f, 30.0f) && rig.IsMorph(0.0f));
    REQUIRE(rig.SetLayers({{"DefaultSlot", "arm"}}) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 30.0f) && rig.IsMorph(ClipMorph));
}

// 본에 연결하지 않은 커브: 재생에 그 커브가 없으면 가지 레이어도 블렌드하는 동안 바탕의 값을
// 줄이고, 가중이 1이 되면 바탕의 값으로 돌아온다(UE와 같다 — 7.2절).
TEST(SkeletalMeshSlotLayer_UnlinkedCurve) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip() &&
            rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 20.0f) && rig.IsMorph(ClipMorph * 0.5f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 30.0f) && rig.IsMorph(ClipMorph));
}

// 가지의 본에 연결한 커브는 슬롯의 값만 쓰므로 가중 1에서 튀지 않는다.
TEST(SkeletalMeshSlotLayer_LinkedCurve) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.LinkMorph("arm") && rig.HoldClip() &&
            rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsMorph(ClipMorph * 0.5f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, 30.0f) && rig.IsMorph(0.0f));
    REQUIRE(rig.Tick(2.0));
    CHECK(rig.IsReference() && rig.IsMorph(ClipMorph));

    // 재생에 있는 커브는 그 값이다.
    REQUIRE(rig.Apply(Wave, rig.Pose("Body", "UpperBody", 2.0f, 30.0f, 0.25f)));
    REQUIRE(!rig.Play(Wave).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsMorph(0.25f));
}

// 가지 밖의 본에만 연결한 커브는 연결하지 않은 커브와 같다.
TEST(SkeletalMeshSlotLayer_CurveLinkedOutsideBranch) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.LinkMorph("root") && rig.HoldClip() &&
            rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, 30.0f) && rig.IsMorph(ClipMorph));
}

// 한 슬롯을 두 레이어가 쓰면 재생을 레이어마다 앞 결과 위에 평가한다.
TEST(SkeletalMeshSlotLayer_SameSlotTwice) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"DefaultSlot", {}}, {"DefaultSlot", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, 25.0f));
}

// 필터 둘은 순서대로 적용한다. 음수 깊이는 앞 필터의 가중을 깎는다.
TEST(SkeletalMeshSlotLayer_NegativeDepth) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationSlotLayer> layers(rig.fixture.allocator);
        AnimationSlotLayer layer(rig.fixture.allocator);
        layer.slot = rig.N("DefaultSlot");
        BranchFilter body;
        body.boneName = rig.N("root");
        BranchFilter withoutArm;
        withoutArm.boneName = rig.N("arm");
        withoutArm.blendDepth = -1;
        return layer.branches.TryPushBack(body) && layer.branches.TryPushBack(withoutArm) &&
               layers.TryPushBack(Move(layer)) && c.SetSlotLayers(layers.View()).IsOk();
    }));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(2.0f, ReferenceArm));
}

// 기준이 참조 pose인 가산 클립은 바탕에 차이를 더한다.
TEST(SkeletalMeshSlotLayer_Additive) {
    constexpr float HeldSeconds = 0.5f;
    constexpr float HeldArm = 25.0f;
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip(HeldSeconds) && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(0.0f, HeldArm));
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f);
    REQUIRE(data);
    EditClip(data->clips[0]).additiveType = AdditiveType::LocalSpace;
    EditClip(data->clips[0]).additiveBasePose = AdditiveBasePose::RefPose;
    data->tracks[0].additiveType = AdditiveType::LocalSpace;
    REQUIRE(rig.Apply(Attack, data));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, HeldArm + 10.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, HeldArm + 20.0f));
}

// allowAnimCurveEvaluation을 끄면 컴포지션의 커브도 쓰지 않는다.
TEST(SkeletalMeshSlotLayer_CurvesDisabled) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f, 0.25f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsMorph(0.25f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAllowAnimCurveEvaluation(false);
        return true;
    }));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f) && rig.IsMorph(0.0f));
}

// 단일 노드를 끝내면 그 자리에서 컴포지션을 참조 pose 위에 다시 평가한다.
TEST(SkeletalMeshSlotLayer_SingleNodeStops) {
    constexpr float HeldSeconds = 0.5f;
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip(HeldSeconds) &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 35.0f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.0f, 30.0f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetAnimationMode(AnimationMode::AnimationGraph);
        return !c.IsSingleNodeActive();
    }));
    CHECK(rig.IsPose(1.0f, 22.5f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 35.0f));
}

// LOD가 바뀌어 평가하지 않게 된 본은 참조 pose이고, 돌아오면 다시 덮는다.
TEST(SkeletalMeshSlotLayer_LodChange) {
    // SetForcedLodModel의 값이다(1부터). 둘째 LOD는 root만 계산한다.
    constexpr int32 AllBones = 1;
    constexpr int32 RootOnly = 2;
    constexpr uint32 LodCount = 2;
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    {
        // 소켓이 있는 본은 LOD가 빼도 계산한다. 첫 LOD부터 쓴다.
        auto borrowed = rig.assets.Write();
        SkeletalMesh* const source = borrowed ? mesh_fixture::Get(borrowed.Value()) : nullptr;
        REQUIRE(source != nullptr);
        source->sockets.Clear();
        source->minLod.defaultValue = 0;
    }

    const auto mesh =
        rig.assets.ReadWithLods(rig.fixture.allocator, LodCount, 0, SkeletonAsset, true);
    REQUIRE(mesh && rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
    }));
    const auto isLod = [&](int32 model) noexcept {
        return rig.With(
            [&](SkeletalMeshComponent& c) noexcept { return c.PredictedLod() == model - 1; });
    };
    const auto useLod = [&](int32 model) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetForcedLodModel(model).IsOk();
        }) && rig.Tick(0.0) &&
               rig.Tick(HalfBlend) && isLod(model);
    };
    REQUIRE(useLod(AllBones) && !rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(2.0f, 30.0f));
    // 계산하지 않는 본의 component 공간 값은 쓰지 않으므로 root만 본다.
    REQUIRE(useLod(RootOnly));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept {
        return Near(c.ComponentSpaceTransforms()[Root].translation.x, 2.0f, PoseTolerance);
    }));
    REQUIRE(useLod(AllBones));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 즉시 이벤트의 처리기가 바꾼 것은 그 프레임의 pose에 바로 쓴다.
TEST(SkeletalMeshSlotLayer_ChangesInsideHandler) {
    SlotRig rig;
    REQUIRE(rig.ready);
    const ObjectHandle leader = rig.fixture.AddMesh();
    const auto leaderMesh = rig.assets.ReadWithLods(rig.fixture.allocator, 1, 0, SkeletonAsset);
    SoftObjectRef<SkinnedAsset> hero(rig.fixture.allocator);
    REQUIRE(!leader.IsNull() && leaderMesh && hero.TryAssign(HeroAsset, {}));
    REQUIRE(rig.fixture.world->With<SkeletalMeshComponent>(
        leader, [&](SkeletalMeshComponent& c) noexcept {
            CHECK(c.SetSkinnedAsset(hero).IsOk());
            CHECK(c.ApplyLoadedSkinnedMesh(HeroAsset, leaderMesh).IsOk());
        }));
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f);
    REQUIRE(data && rig.AddEvent(data, "Narrow", 0.375f, 0.0f, true) &&
            rig.AddEvent(data, "Follow", 0.625f, 0.0f, true) && rig.Apply(Attack, data));
    const Name narrow = rig.N("Narrow");
    SkeletalMeshComponent* target = nullptr;
    bool changed = true;
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        target = &c;
        return c.clipEvent
            .TryAddLambda([&](WeakObjectRef<SkeletalMeshComponent>,
                              const SkeletalMeshClipEvent& event) noexcept {
                changed = (event.name == narrow ? rig.SetLayers({{"DefaultSlot", "arm"}})
                                                : target->SetLeaderPoseComponent(leader).IsOk()) &&
                          changed;
            })
            .IsOk();
    }));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.25));
    CHECK(rig.IsPose(2.0f, 30.0f));
    REQUIRE(rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, 30.0f));
    // leader는 참조 pose다.
    REQUIRE(rig.Tick(0.25));
    CHECK(changed && rig.IsReference());
}

// 일시정지하면 pose를 유지하고, forceRefPose면 시간만 흐른다.
TEST(SkeletalMeshSlotLayer_PauseAndForceRefPose) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    const Handle handle = rig.Play(Attack);
    REQUIRE(rig.Tick(HalfBlend));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(true);
        return true;
    }));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(1.0f, 20.0f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetPauseAnims(false);
        c.SetForceRefPose(true);
        return true;
    }));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsReference() && rig.IsAt(handle, "A", 0.625f));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.SetForceRefPose(false);
        return true;
    }));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f));
}

// 메시 사본이 바뀌면 재생이 끝나고 마스크를 새 메시로 다시 만든다.
TEST(SkeletalMeshSlotLayer_MeshReload) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip() &&
            rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.SetLayers({{"UpperBody", "arm"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, 30.0f));
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.recorder.Has(AllEnded()) && rig.IsReference());
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, 30.0f));
}

// 설정은 깊은 복사이고, 거부하면 그대로다.
TEST(SkeletalMeshSlotLayer_Settings) {
    SlotRig rig;
    REQUIRE(rig.ready && rig.SetLayers({{"DefaultSlot", {}}, {"UpperBody", "arm", 3}}));
    CHECK(rig.LayersError({{"DefaultSlot", {}}, {{}, {}}}) == ErrorCode::InvalidArgument);
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        Array<AnimationSlotLayer> layers(rig.fixture.allocator);
        AnimationSlotLayer layer(rig.fixture.allocator);
        layer.slot = rig.N("UpperBody");
        return layer.branches.TryPushBack(BranchFilter{}) && layers.TryPushBack(Move(layer)) &&
               ErrorOf(c.SetSlotLayers(layers.View())) == ErrorCode::InvalidArgument;
    }));
    CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
        const Span<const AnimationSlotLayer> layers = c.SlotLayers();
        return layers.Size() == 2 && layers[0].slot == rig.N("DefaultSlot") &&
               layers[0].branches.IsEmpty() && layers[1].slot == rig.N("UpperBody") &&
               layers[1].branches.Size() == 1 && layers[1].branches[0].boneName == rig.N("arm") &&
               layers[1].branches[0].blendDepth == 3;
    }));
    CHECK(rig.SetLayers({}));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept { return c.SlotLayers().IsEmpty(); }));
}

// 레이어가 없는 슬롯은 에셋마다 한 번 알리고 이벤트와 통지만 낸다. 없는 본은 마스크를 만들 때
// 알린다.
TEST(SkeletalMeshSlotLayer_Warnings) {
    Logs logs;
    SlotRig rig;
    REQUIRE(logs.ready && rig.ready);
    const MutableComposition data = rig.Pose("Body", "UpperBody", 2.0f, 30.0f);
    REQUIRE(data && rig.AddEvent(data, "Hit", 0.125f, 0.0f, false) && rig.Apply(Attack, data));
    const Handle first = rig.Play(Attack);
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsReference());
    CHECK(rig.recorder.Has(Fired(first, ClipEventPhase::Triggered, rig.N("Hit"))));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(logs.Pumped().noLayer == 1 && logs.warnings.noBone == 0);

    // 가지가 하나도 없는 본이면 pose가 바뀌지 않는다.
    REQUIRE(rig.SetLayers({{"UpperBody", "tail"}}));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5) && rig.Tick(0.5));
    CHECK(rig.IsReference());
    CHECK(logs.Pumped().noLayer == 1 && logs.warnings.noBone == 1);

    // 설정을 바꾸거나 자료를 다시 넣으면 슬롯을 다시 본다.
    REQUIRE(rig.SetLayers({{"DefaultSlot", {}}}) && !rig.Play(Attack).IsNull());
    CHECK(logs.Pumped().noLayer == 2 && logs.warnings.noBone == 1);
    REQUIRE(rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(!rig.Play(Attack).IsNull() && !rig.Play(Attack).IsNull());
    CHECK(logs.Pumped().noLayer == 3);
}

#if ROCKS_WITH_EDITOR_DATA
// 미리 보기 슬롯은 slotLayers를 대신하고, 감춘 슬롯을 알리지 않는다. 비우면 slotLayers로 돌아간다.
TEST(SkeletalMeshSlotLayer_PreviewSlot) {
    Logs logs;
    SlotRig rig;
    REQUIRE(logs.ready && rig.ready && rig.SetLayers({{"UpperBody", "arm"}}));
    const auto preview = [&](StringView slot) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetPreviewSlot(slot.IsEmpty() ? Name{} : rig.N(slot)).IsOk();
        });
    };
    REQUIRE(rig.Apply(Attack, rig.Pose("Body", "UpperBody", 2.0f, 30.0f)));
    REQUIRE(rig.Apply(Wave, rig.Pose("Face", "FaceSlot", 4.0f, 20.0f)));
    REQUIRE(preview("FaceSlot") && !rig.Play(Attack).IsNull() && !rig.Play(Wave).IsNull());
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(4.0f, 20.0f) && logs.Pumped().noLayer == 0);

    // 도는 동안 바꾸면 다음 평가부터 보인다. 온몸이라 root도 바뀐다.
    REQUIRE(preview("UpperBody") && rig.Tick(0.25));
    CHECK(rig.IsPose(2.0f, 30.0f));
    CHECK(rig.With([](SkeletalMeshComponent& c) noexcept { return c.SlotLayers().Size() == 1; }));

    REQUIRE(preview({}) && rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, 30.0f) && logs.Pumped().noLayer == 0);
    // 이제는 감춘 것이 아니라 레이어가 없는 것이다.
    REQUIRE(!rig.Play(Wave).IsNull());
    CHECK(logs.Pumped().noLayer == 1);
}
#endif

// 기준 클립이 없는 가산 클립은 한 번 알리고 pose를 바꾸지 않는다.
TEST(SkeletalMeshSlotLayer_InvalidAdditive) {
    Logs logs;
    SlotRig rig;
    REQUIRE(logs.ready && rig.ready);
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f);
    REQUIRE(data);
    EditClip(data->clips[0]).additiveType = AdditiveType::LocalSpace;
    EditClip(data->clips[0]).additiveBasePose = AdditiveBasePose::Scaled;
    data->tracks[0].additiveType = AdditiveType::LocalSpace;
    REQUIRE(rig.Apply(Attack, data));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsReference());
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(logs.Pumped().noBase == 1 && logs.warnings.noLayer == 0);
}

// 준비가 끝난 뒤의 Tick은 할당하지 않는다. 마스크를 만들다 할당에 실패한 프레임은 바탕이고, 다음
// 프레임에 다시 만든다.
TEST(SkeletalMeshSlotLayer_Allocations) {
    constexpr uint32 WarmTicks = 4;
    constexpr double Step = 1.0 / 64.0;
    SlotRig rig;
    REQUIRE(rig.ready && rig.HoldClip() &&
            rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f, 0.25f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    CHECK(rig.IsPose(2.0f, 30.0f));
    REQUIRE(rig.SetLayers({{"DefaultSlot", "arm"}}));
    NFailAllocator& allocator = rig.fixture.worldAllocator;
    allocator.FailFromAttempt(1);
    const bool failedTick = rig.Tick(Step);
    const uint64 failedAttempts = allocator.Attempts();
    allocator.DisableFailure();
    REQUIRE(failedTick && failedAttempts > 0);
    CHECK(rig.IsReference());

    for (uint32 tick = 0; tick < WarmTicks; ++tick) {
        REQUIRE(rig.Tick(Step));
    }

    CHECK(rig.IsPose(0.0f, 30.0f));
    const uint64 before = allocator.Attempts();
    for (uint32 tick = 0; tick < WarmTicks; ++tick) {
        REQUIRE(rig.Tick(Step));
    }

    CHECK(allocator.Attempts() == before);
    CHECK(rig.IsPose(0.0f, 30.0f));
}

// slotLayers는 컴포넌트와 함께 저장된다.
TEST(SkeletalMeshSlotLayer_SaveRoundTrip) {
    constexpr int32 Depth = -3;
    SystemAllocator allocator;
    TypeRegistry types(allocator);
    ModuleRegistration modules(types, allocator);
    REQUIRE(RegisterWorldIntegrationTypes(modules));
    auto token = RegisterNativeClass<mesh_fixture::EmptyActor>(types);
    REQUIRE(token);
    {
        NamePool names(allocator);
        REQUIRE(names.Initialize());
        auto slot = names.TryIntern("UpperBody");
        auto bone = names.TryIntern("arm");
        REQUIRE(slot && bone);
        WorldDesc desc;
        desc.name = "SlotLayers";
        desc.context = {0x534c4f544c415952ull, 1};
        desc.objects.names = &names;
        auto world = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        REQUIRE(world && world.Value()->Initialize());
        World& source = *world.Value();
        auto level = source.CreateLevel("Saved");
        REQUIRE(level);
        SpawnParams params;
        params.level = level.Value();
        auto actor = source.SpawnActor<mesh_fixture::EmptyActor>(params);
        REQUIRE(actor);
        auto component = source.AddComponent<SkeletalMeshComponent>(actor.Value());
        REQUIRE(component);
        REQUIRE(source.With<SkeletalMeshComponent>(
            component.Value(), [&](SkeletalMeshComponent& c) noexcept {
                Array<AnimationSlotLayer> layers(allocator);
                AnimationSlotLayer layer(allocator);
                BranchFilter branch;
                branch.boneName = bone.Value();
                branch.blendDepth = Depth;
                layer.slot = slot.Value();
                CHECK(layer.branches.TryPushBack(branch) && layers.TryPushBack(Move(layer)) &&
                      c.SetSlotLayers(layers.View()));
            }));
        auto saved = SaveObjectGraph(allocator, source.Objects(), source.Access(), level.Value());
        REQUIRE(saved);
        REQUIRE(source.Shutdown());
        world.Value().Reset();

        RegistryOptions options;
        options.names = &names;
        ObjectRegistry restored(allocator, types, {0x534c4f544c415952ull, 2}, options);
        const ObjectAccessContext access = restored.OwnerAccess();
        {
            auto root = LoadObjectGraph(allocator, restored, types, access, saved.Value().View());
            REQUIRE(root);
            auto savedLevel = restored.Resolve<Level>(access, root.Value().Handle());
            REQUIRE(savedLevel);
            // 앞의 Actor는 WorldSettings다.
            const Span<const ObjectHandle> actors = mesh_fixture::Get(savedLevel.Value())->Actors();
            REQUIRE(!actors.IsEmpty());
            auto savedActor = restored.Resolve<Actor>(access, actors[actors.Size() - 1]);
            REQUIRE(savedActor);
            const Span<const ObjectHandle> components =
                mesh_fixture::Get(savedActor.Value())->Components();
            REQUIRE(components.Size() == 1);
            auto borrowed = restored.Resolve<SkeletalMeshComponent>(access, components[0]);
            REQUIRE(borrowed);
            const Span<const AnimationSlotLayer> layers =
                mesh_fixture::Get(borrowed.Value())->SlotLayers();
            REQUIRE(layers.Size() == 1 && layers[0].branches.Size() == 1);
            CHECK(layers[0].slot == slot.Value() &&
                  layers[0].branches[0].boneName == bone.Value() &&
                  layers[0].branches[0].blendDepth == Depth);
        }

        CHECK(restored.Shutdown(access));
    }

    CHECK(types.Unregister(token.Value()));
    CHECK(modules.Unregister());
}

// 스켈레톤에 본별 블렌드 프로필 FastArm(TimeFactor, arm 0.5)이 있는 컴포넌트다.
struct ProfileRig : SlotRig {
    ProfileRig() noexcept {
        BoneBlendProfile profile(fixture.allocator);
        profile.name = N("FastArm");
        profile.mode = BoneBlendProfileMode::TimeFactor;
        BoneBlendScale bone;
        bone.boneName = N("arm");
        bone.scale = 0.5f;
        ready = ready && profile.bones.TryPushBack(bone) &&
                assets.skeleton.blendProfiles.TryPushBack(Move(profile)) && ApplyMesh(HeroAsset);
    }

    AnimationCompositionBlendOverride Blend(StringView profile) noexcept {
        AnimationCompositionBlendOverride blend;
        blend.time = BlendTime;
        blend.easing = BlendEasing::Linear;
        blend.boneProfile = N(profile);
        return blend;
    }

    // 정지의 오류다.
    template <typename Body>
    ErrorCode StopError(Body&& body) noexcept {
        ErrorCode error = ErrorCode::None;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(body(c));
            return true;
        });
        return error;
    }
};

// 프로필에 적은 본은 절반의 시간에 섞인다. 재생 설정과 정지의 프로필도 같다(7.3절).
TEST(SkeletalMeshSlotLayer_BlendProfile) {
    constexpr double QuarterBlend = 0.0625;
    ProfileRig rig;
    REQUIRE(rig.ready);
    const MutableComposition data = rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f);
    REQUIRE(data);
    data->blendIn.boneProfile = rig.N("FastArm");
    REQUIRE(rig.Apply(Attack, data) &&
            rig.Apply(Wave, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && rig.Tick(QuarterBlend));
    CHECK(rig.IsPose(0.5f, 20.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(1.5f, 30.0f));
    REQUIRE(rig.Tick(HalfBlend));
    CHECK(rig.IsPose(2.0f, 30.0f));
    REQUIRE(rig.With([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(handle, rig.Blend("FastArm")).IsOk();
    }));
    REQUIRE(rig.Tick(QuarterBlend));
    CHECK(rig.IsPose(1.5f, 20.0f));
    REQUIRE(rig.Tick(HalfBlend));
    // 가중이 0인 본도 0.00001은 남는다.
    CHECK(rig.IsPose(0.5f, 10.0f + 20.0f * 1.0e-5f));

    // 가지 레이어 위에서도 같다. 에셋에 프로필이 없으면 재생 설정의 것을 쓴다.
    REQUIRE(rig.Tick(0.5) && rig.IsReference() && rig.SetLayers({{"DefaultSlot", "arm"}}));
    AnimationCompositionPlayOptions options;
    options.blendIn = rig.Blend("fastarm");
    REQUIRE(!rig.Play(Wave, options).IsNull() && rig.Tick(QuarterBlend));
    CHECK(rig.IsPose(0.0f, 20.0f));
}

// 두 재생이 바탕을 모두 가려 단일 클립을 평가하지 않는 동안에도 본마다 따로 섞는다.
TEST(SkeletalMeshSlotLayer_BlendProfileCovered) {
    constexpr double QuarterBlend = 0.0625;
    ProfileRig rig;
    REQUIRE(rig.ready && rig.HoldClip());
    REQUIRE(rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)) &&
            rig.Apply(Wave, rig.Pose("Body", "DefaultSlot", 6.0f, 50.0f)));
    REQUIRE(!rig.Play(Attack).IsNull() && rig.Tick(0.5));
    AnimationCompositionPlayOptions options;
    options.blendIn = rig.Blend("FastArm");
    REQUIRE(!rig.Play(Wave, options).IsNull() && rig.Tick(QuarterBlend));
    CHECK(rig.IsPose(3.0f, 40.0f));
    REQUIRE(rig.Tick(HalfBlend));
    // 가중이 0인 본도 0.00001은 남는다.
    CHECK(rig.IsPose(5.0f, 50.0f - 20.0f * 1.0e-5f));
}

// 스켈레톤에 없는 프로필은 재생과 정지를 거부하고, 진행 중이던 재생은 그대로다.
TEST(SkeletalMeshSlotLayer_BlendProfileMissing) {
    ProfileRig rig;
    REQUIRE(rig.ready && rig.Apply(Attack, rig.Pose("Body", "DefaultSlot", 2.0f, 30.0f)));
    const Handle handle = rig.Play(Attack);
    REQUIRE(!handle.IsNull() && rig.Tick(0.5));
    rig.recorder.Clear();
    AnimationCompositionPlayOptions options;
    options.blendIn = rig.Blend("Missing");
    CHECK(rig.PlayError(Attack, options) == ErrorCode::InvalidArgument);
    options.blendIn = {};
    options.resume = AnimationCompositionResume{};
    options.resume->blend = rig.Blend("Missing");
    CHECK(rig.PlayError(Attack, options) == ErrorCode::InvalidArgument);

    const auto missing = rig.Blend("Missing");
    CHECK(rig.StopError([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationComposition(handle, missing);
    }) == ErrorCode::InvalidArgument);
    CHECK(rig.StopError([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAnimationCompositionsInGroup(rig.N("Body"), missing);
    }) == ErrorCode::InvalidArgument);
    CHECK(rig.StopError([&](SkeletalMeshComponent& c) noexcept {
        return c.StopAllAnimationCompositions(missing);
    }) == ErrorCode::InvalidArgument);
    CHECK(rig.recorder.seen.IsEmpty() && rig.IsPose(2.0f, 30.0f));
    CHECK(rig.Status(handle) && rig.Status(handle)->phase == AnimationCompositionBlendPhase::In);
}

} // namespace skeletal_mesh_slot_layer_tests_file
} // namespace rocks::test
