#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationBlendComponentRig.h"
#include "AttributeFollow.h"

#include <Animation/RootMotionMode.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <WorldIntegration/Components/PreviewBaseClipState.h>

#include <Base/InitializerList.h>

// 가산 블렌드의 미리 보기 바탕 시험이다(Docs/Design/AnimationBlend 10.7, 10.10절).
namespace rocks::test {
namespace skeletal_mesh_preview_base_tests_file {

using namespace blend_component_fixture;
using State = PreviewBaseClipState;
using MutableClip = SharedPtr<AnimationClipShared>;

constexpr AssetId BaseAsset{Guid{0x4241534500000000ull, 1}};
constexpr AssetId OtherBaseAsset{Guid{0x4241534500000000ull, 2}};
// 바탕의 arm은 1초 동안 15에서 45까지 간다. 처음부터 참조 pose와 달라야 바탕을 쓰지 않은 것이
// 드러난다.
constexpr float BaseArmShift = 5.0f;
constexpr float BaseArmStart = ReferenceArm + BaseArmShift;
constexpr float BaseArmSpeed = 30.0f;
constexpr float BlendMorph = 0.125f;

// 바탕의 시간이 seconds이고 입력이 x일 때 arm의 이동이다.
constexpr float ArmOver(float seconds, float x) noexcept {
    return BaseArmStart + BaseArmSpeed * seconds + (ArmAt(x) - ReferenceArm);
}

struct BaseRig : BlendRig {
    // 두 클립이 기준 pose와의 차이인 블렌드다.
    MutableBlend NewAdditive(AdditiveType type = AdditiveType::LocalSpace) noexcept {
        MutableBlend blend = NewBlend();
        if (blend) {
            blend->additiveType = type;
            for (usize index = 0; index < blend->clips.Size(); ++index) {
                AnimationClipData& data = ClipOf(blend, index);
                data.additiveType = type;
                data.additiveBasePose = AdditiveBasePose::RefPose;
            }
        }

        return blend;
    }

    // 넣기 전에 고칠 수 있다. 커브 m0은 0.75다.
    MutableClip NewBase() noexcept {
        const auto clip = EventClip();
        if (!clip) {
            return {};
        }

        // 방금 만든 것이라 원래 const가 아닌 객체다.
        MutableClip made(clip, const_cast<AnimationClipShared*>(clip.Get()));
        for (Vec3& key : made->playback.tracks[Arm].translation) {
            key.x += BaseArmShift;
        }

        return made;
    }

    ErrorCode SetError(AssetId asset, StringView path = {}) noexcept {
        SoftObjectRef<AnimationClip> reference(fixture.allocator);
        CHECK(reference.TryAssign(asset, path));
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.SetPreviewBaseClip(reference));
            return true;
        });
        return error;
    }

    ErrorCode ApplyBaseError(AssetId asset, const MutableClip& clip) noexcept {
        ErrorCode error = ErrorCode::OutOfMemory;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            error = ErrorOf(c.ApplyLoadedPreviewBaseClip(asset, clip));
            return true;
        });
        return error;
    }

    bool UseBase(const MutableClip& clip, AssetId asset = BaseAsset) noexcept {
        return clip && SetError(asset) == ErrorCode::None &&
               ApplyBaseError(asset, clip) == ErrorCode::None;
    }

    bool IsState(State expected) noexcept {
        return With(
            [&](SkeletalMeshComponent& c) noexcept { return c.PreviewBaseState() == expected; });
    }

    bool SetRate(float rate) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept { return c.SetPlayRate(rate).IsOk(); });
    }

    // 자세와 morph가 other와 조금도 다르지 않은지다.
    bool IsSameAs(BaseRig& other) noexcept {
        Array<Transform3f> pose(fixture.allocator);
        Array<float> morphs(fixture.allocator);
        return other.With([&](SkeletalMeshComponent& c) noexcept {
            return pose.TryAppend(c.ComponentSpaceTransforms()).IsOk() &&
                   morphs.TryAppend(c.MorphWeights()).IsOk();
        }) && With([&](SkeletalMeshComponent& c) noexcept {
                   const Span<const Transform3f> mine = c.ComponentSpaceTransforms();
                   bool isSame = mine.Size() == pose.Size() && !mine.IsEmpty() &&
                                 c.MorphWeights().Size() == morphs.Size();
                   for (usize bone = 0; isSame && bone < mine.Size(); ++bone) {
                       isSame = mine[bone].translation == pose[bone].translation &&
                                mine[bone].rotation == pose[bone].rotation &&
                                mine[bone].scale == pose[bone].scale;
                   }

                   for (usize index = 0; isSame && index < morphs.Size(); ++index) {
                       isSame = c.MorphWeights()[index] == morphs[index];
                   }

                   return isSame;
               });
    }
};

// 바탕의 자세와 커브에 블렌드의 차이값을 더한다. 바탕은 재생 배율로 반복한다.
TEST(SkeletalMeshPreviewBase_AddsToTheBase) {
    BaseRig rig;
    REQUIRE(rig.ready);
    const MutableBlend blend = rig.NewAdditive();
    REQUIRE(blend && rig.AddMorph(blend, 0, BlendMorph) && rig.PlayBlend(blend, 0.0f) &&
            rig.Tick(0.25));
    CHECK(rig.IsPose(0.0f, SlowArm) && rig.IsMorph(BlendMorph) && rig.IsState(State::None));

    // 주면 바로 보인다. 시간은 바탕의 처음부터다.
    REQUIRE(rig.UseBase(rig.NewBase()));
    CHECK(rig.IsState(State::Ready) && rig.IsPose(0.0f, ArmOver(0.0f, 0.0f)) &&
          rig.IsMorph(ClipMorph + BlendMorph));
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, ArmOver(0.5f, 0.0f)) && rig.IsMorph(ClipMorph + BlendMorph));
    REQUIRE(rig.SetInput(1.0f) && rig.Tick(0.75));
    CHECK(rig.IsPose(0.0f, ArmOver(0.25f, 1.0f)) && rig.IsMorph(ClipMorph));

    // 바탕의 이벤트(step, swing)는 내지 않는다.
    CHECK(rig.recorder.seen.IsEmpty());
}

// 애니메이션 속성도 바탕의 것에 블렌드의 차이값을 더한다.
TEST(SkeletalMeshPreviewBase_AddsAttributes) {
    attribute_follow::FollowRig<BaseRig> rig;
    const MutableBlend blend = rig.NewAdditive();
    const MutableClip base = rig.NewBase();
    REQUIRE(rig.ready && blend && base && attribute_follow::AddFollow(rig, *base) &&
            attribute_follow::AddFollow(rig, rig.ClipOf(blend, 0), -ReferenceArm) &&
            attribute_follow::AddFollow(rig, rig.ClipOf(blend, 1), -ReferenceArm) &&
            rig.PlayBlend(blend, 0.25f) && rig.UseBase(base));
    CHECK(rig.FollowsPose());
    REQUIRE(rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, ArmOver(0.5f, 0.25f)) && rig.FollowsPose());
}

// 멈추면 바탕도 멈추고, 거꾸로 재생하면 뒤로 간다. 위치를 옮겨도 바탕은 그대로다.
TEST(SkeletalMeshPreviewBase_FollowsThePlayRate) {
    BaseRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(rig.NewAdditive(), 0.0f));
    const MutableClip base = rig.NewBase();
    REQUIRE(base);
    // 바탕 클립의 배율은 쓰지 않는다.
    base->rateScale = 3.0f;
    REQUIRE(rig.UseBase(base) && rig.SetRate(0.5f) && rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, ArmOver(0.25f, 0.0f)));
    REQUIRE(rig.SetRate(-1.0f) && rig.Tick(0.5));
    CHECK(rig.IsPose(0.0f, ArmOver(0.75f, 0.0f)));
    REQUIRE(rig.With([](SkeletalMeshComponent& c) noexcept {
        c.Stop();
        return c.SetPosition(0.5f, false).IsOk();
    }) && rig.Tick(0.5));
    CHECK(rig.IsAtPosition(0.5f) && rig.IsPose(0.0f, ArmOver(0.75f, 0.0f)));

    // 에셋을 다시 넣으면 바탕도 처음으로 돌아가고, 바탕은 남는다.
    REQUIRE(rig.PlayBlend(rig.NewAdditive(), 0.0f));
    CHECK(rig.IsState(State::Ready) && rig.IsPose(0.0f, ArmOver(0.0f, 0.0f)));
}

// 바탕을 빼면 준 적이 없는 것과 bit까지 같다. 가산이 아닌 블렌드와 클립에는 쓰지 않는다.
TEST(SkeletalMeshPreviewBase_UnusedLeavesNoTrace) {
    BaseRig plain;
    BaseRig cleared;
    REQUIRE(plain.ready && cleared.ready);
    const MutableBlend blend = plain.NewAdditive();
    const MutableBlend other = cleared.NewAdditive();
    REQUIRE(plain.AddMorph(blend, 0, BlendMorph) && cleared.AddMorph(other, 0, BlendMorph) &&
            plain.PlayBlend(blend, 0.3f) && cleared.PlayBlend(other, 0.3f) &&
            cleared.UseBase(cleared.NewBase()) && plain.Tick(0.3) && cleared.Tick(0.3));
    CHECK(!cleared.IsSameAs(plain));
    REQUIRE(cleared.SetError(AssetId{}) == ErrorCode::None);
    CHECK(cleared.IsState(State::None) && cleared.IsSameAs(plain));
    REQUIRE(plain.Tick(0.3) && cleared.Tick(0.3));
    CHECK(cleared.IsSameAs(plain));

    REQUIRE(cleared.UseBase(cleared.NewBase()) && plain.PlayBlend(plain.NewBlend(), 0.3f) &&
            cleared.PlayBlend(cleared.NewBlend(), 0.3f) && plain.Tick(0.3) && cleared.Tick(0.3));
    CHECK(cleared.IsSameAs(plain) && cleared.IsState(State::Ready));
    REQUIRE(plain.PlayEventClip() && cleared.PlayEventClip() && plain.Tick(0.3) &&
            cleared.Tick(0.3));
    CHECK(cleared.IsSameAs(plain));
}

// 메시 공간 가산은 바탕의 component 공간 회전에 더한다.
TEST(SkeletalMeshPreviewBase_MeshSpace) {
    const Quat aroundX =
        Quat::FromUnitAxisAngle(Vec3(1.0f, 0.0f, 0.0f), math::DegreesToRadians(90.0f));
    const Quat aroundZ =
        Quat::FromUnitAxisAngle(Vec3(0.0f, 0.0f, 1.0f), math::DegreesToRadians(30.0f));
    for (const AdditiveType type : {AdditiveType::LocalSpace, AdditiveType::MeshSpaceRotation}) {
        BaseRig rig;
        REQUIRE(rig.ready);
        const MutableBlend blend = rig.NewAdditive(type);
        const MutableClip base = rig.NewBase();
        REQUIRE(blend && base);
        BlendRig::ClipOf(blend, 0).playback.tracks[Arm].rotation[0] = aroundZ;
        base->playback.tracks[Root].rotation[0] = aroundX;
        REQUIRE(rig.PlayBlend(blend, 0.0f) && rig.UseBase(base) && rig.Tick(0.25));
        const Quat expected =
            type == AdditiveType::LocalSpace ? aroundX * aroundZ : aroundZ * aroundX;
        CHECK(rig.With([&](SkeletalMeshComponent& c) noexcept {
            const Quat turned = c.ComponentSpaceTransforms()[Arm].rotation;
            const float dot = turned.x * expected.x + turned.y * expected.y +
                              turned.z * expected.z + turned.w * expected.w;
            return Near(math::Abs(dot), 1.0f, PoseTolerance);
        }));
    }
}

// root motion을 켠 바탕도 움직임을 내지 않는다. root의 움직임은 자세에 남는다.
TEST(SkeletalMeshPreviewBase_NoRootMotion) {
    constexpr float RootEnd = 60.0f;
    BaseRig rig;
    REQUIRE(rig.ready && rig.SetMode(RootMotionMode::Everything) &&
            rig.PlayBlend(rig.NewAdditive(), 0.0f));
    const MutableClip base = rig.NewBase();
    REQUIRE(base);
    base->rootMotion.enable = true;
    Array<Vec3>& root = base->playback.tracks[Root].translation;
    const uint32 last = base->playback.sampleCount - 1;
    for (uint32 key = 1; key <= last; ++key) {
        const float x = RootEnd * static_cast<float>(key) / static_cast<float>(last);
        REQUIRE(root.TryPushBack(Vec3(x, 0.0f, 0.0f)));
    }

    REQUIRE(rig.UseBase(base) && rig.Tick(0.5));
    CHECK(rig.IsActorAt(0.0f) && rig.IsPose(RootEnd * 0.5f, ArmOver(0.5f, 0.0f)));
}

// 메시를 바꾸면 다시 연결하고, 스켈레톤이 다른 동안에는 쓰지 않는다.
TEST(SkeletalMeshPreviewBase_MeshAndLod) {
    // 시험용 메시의 가장 낮은 LOD는 1이다.
    constexpr uint32 LodCount = 3;
    constexpr int32 Detailed = 1;
    constexpr int32 Coarse = 2;
    constexpr bool RootOnlyLastLod = true;
    BaseRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(rig.NewAdditive(), 0.0f) && rig.UseBase(rig.NewBase()) &&
            rig.Tick(0.25) && rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsState(State::Ready) && rig.IsPose(0.0f, ArmOver(0.25f, 0.0f)));

    const auto apply = [&](AssetId skeleton) noexcept {
        const auto mesh =
            rig.assets.ReadWithLods(rig.fixture.allocator, LodCount, 0, skeleton, RootOnlyLastLod);
        return mesh && rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.ApplyLoadedSkinnedMesh(HeroAsset, mesh).IsOk();
        });
    };
    REQUIRE(apply(OtherBaseAsset));
    CHECK(rig.IsState(State::Failed));
    REQUIRE(apply(SkeletonAsset));
    CHECK(rig.IsState(State::Ready) && rig.IsPose(0.0f, ArmOver(0.25f, 0.0f)));

    // 마지막 LOD는 arm을 계산하지 않는다. 돌아오면 바탕의 지금 자세다.
    const auto force = [&](int32 lod) noexcept {
        return rig.With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetForcedLodModel(lod + 1).IsOk();
        }) && rig.Tick(0.0) &&
               rig.Tick(0.125) &&
               rig.With([&](SkeletalMeshComponent& c) noexcept { return c.PredictedLod() == lod; });
    };
    REQUIRE(force(Coarse) && force(Detailed));
    CHECK(rig.IsPose(0.0f, ArmOver(0.5f, 0.0f)));
}

// 쓸 수 없는 바탕이면 참조 pose에 더하고, 맞는 것을 다시 주면 쓴다.
TEST(SkeletalMeshPreviewBase_Rejects) {
    BaseRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(rig.NewAdditive(), 0.0f) && rig.UseBase(rig.NewBase()));
    const MutableClip foreign = rig.NewBase();
    const MutableClip additive = rig.NewBase();
    REQUIRE(foreign && additive);
    foreign->skeleton = OtherBaseAsset;
    additive->additiveType = AdditiveType::LocalSpace;
    for (const MutableClip& bad : {foreign, additive}) {
        REQUIRE(rig.UseBase(bad) && rig.Tick(0.25));
        CHECK(rig.IsState(State::Failed) && rig.IsPose(0.0f, SlowArm));
    }

    // 연결하지 못한 사본이 그대로 다시 와도 새로 연결해 본다.
    foreign->skeleton = SkeletonAsset;
    REQUIRE(rig.UseBase(foreign));
    CHECK(rig.IsState(State::Ready) && rig.IsPose(0.0f, ArmOver(0.0f, 0.0f)));
    foreign->skeleton = OtherBaseAsset;
    REQUIRE(rig.ApplyMesh(HeroAsset));
    CHECK(rig.IsState(State::Failed));
    foreign->skeleton = SkeletonAsset;
    REQUIRE(rig.ApplyBaseError(BaseAsset, foreign) == ErrorCode::None);
    CHECK(rig.IsState(State::Ready) && rig.IsPose(0.0f, ArmOver(0.0f, 0.0f)));

    // 늦은 사본과 빈 사본은 받지 않는다.
    CHECK(rig.ApplyBaseError(OtherBaseAsset, rig.NewBase()) == ErrorCode::InvalidArgument &&
          rig.ApplyBaseError(BaseAsset, {}) == ErrorCode::InvalidArgument);
    REQUIRE(rig.UseBase(rig.NewBase()));
    CHECK(rig.IsState(State::Ready) && rig.IsPose(0.0f, ArmOver(0.0f, 0.0f)));

    // 로드할 수 없는 참조는 실패다.
    CHECK(rig.SetError(OtherBaseAsset) == ErrorCode::None && rig.IsState(State::Failed) &&
          rig.IsPose(0.0f, SlowArm));
    CHECK(rig.SetError(BaseAsset, "Inner") == ErrorCode::None && rig.IsState(State::Failed));
    CHECK(rig.ApplyBaseError(BaseAsset, rig.NewBase()) == ErrorCode::InvalidArgument);

    BaseRig empty;
    REQUIRE(empty.ready && empty.SetError(AssetId{}) == ErrorCode::None);
    CHECK(empty.IsState(State::None) &&
          empty.ApplyBaseError(BaseAsset, empty.NewBase()) == ErrorCode::InvalidArgument);
}

// 재생하는 중에 바꾼다. 같은 클립의 새 판은 시간을 잇고, 다른 클립은 처음부터다.
TEST(SkeletalMeshPreviewBase_Replaced) {
    BaseRig rig;
    REQUIRE(rig.ready && rig.PlayBlend(rig.NewAdditive(), 0.0f) && rig.UseBase(rig.NewBase()) &&
            rig.Tick(0.75));
    const MutableClip renewed = rig.NewBase();
    REQUIRE(renewed && rig.ApplyBaseError(BaseAsset, renewed) == ErrorCode::None);
    CHECK(rig.IsPose(0.0f, ArmOver(0.75f, 0.0f)) &&
          rig.With([&](SkeletalMeshComponent& c) noexcept {
              return c.LoadedPreviewBaseClip() == renewed.Get();
          }));
    REQUIRE(rig.UseBase(rig.NewBase(), OtherBaseAsset));
    CHECK(rig.IsPose(0.0f, ArmOver(0.0f, 0.0f)));
}

} // namespace skeletal_mesh_preview_base_tests_file
} // namespace rocks::test

#endif // ROCKS_WITH_EDITOR_DATA
