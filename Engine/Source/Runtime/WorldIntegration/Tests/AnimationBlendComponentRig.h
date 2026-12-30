#pragma once

#include "SlotLayerRig.h"

#include <Animation/ClipSource.h>
#include <AnimationRuntime/Blend/AnimationBlendLayout.h>
#include <AnimationRuntime/Blend/AnimationBlendMarkers.h>
#include <Core/Move.h>
#include <WorldIntegration/Components/AnimationBlendShared.h>

// 컴포넌트가 단일 재생으로 애니메이션 블렌드를 재생하는 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationBlend 6.6절).
namespace rocks::test::blend_component_fixture {

using namespace composition_component_fixture;
using MutableBlend = SharedPtr<AnimationBlendShared>;

inline constexpr AssetId BlendAsset{Guid{0x424c454e44000000ull, 1}};
inline constexpr float BlendTolerance = 1.0e-3f;
// 표본 0(입력 0)은 1초짜리 Slow, 표본 1(입력 1)은 2초짜리 Fast다. arm 이동은 내내 같다.
inline constexpr float SlowLength = 1.0f;
inline constexpr float FastLength = 2.0f;
inline constexpr float SlowArm = 20.0f;
inline constexpr float FastArm = 40.0f;
// 두 클립을 따로 재생할 때 root가 +X로 움직이는 속도(cm/s)다. MakeRootMove를 부른 자료만 움직인다.
inline constexpr float RootSpeed = 100.0f;

// 입력 x에서 한 바퀴의 길이(초)다. 두 클립의 재생 속도를 평균한다(6.1절).
constexpr float LengthAt(float x) noexcept {
    return 1.0f / ((1.0f - x) / SlowLength + x / FastLength);
}

// 입력 x에서 root가 움직이는 속도(cm/s)다. 한 바퀴에 가는 거리의 평균을 한 바퀴의 길이로 나눈다.
constexpr float RootSpeedAt(float x) noexcept {
    return RootSpeed * ((1.0f - x) * SlowLength + x * FastLength) / LengthAt(x);
}

constexpr float ArmAt(float x) noexcept {
    return SlowArm + (FastArm - SlowArm) * x;
}

struct BlendRig : SlotRig {
    explicit BlendRig(WorldKind kind = WorldKind::Game) noexcept : SlotRig(kind) {
        ready = ready && MakeRoot();
    }

    // 메시를 그 Actor의 root로 둔다.
    bool MakeRoot() noexcept {
        ObjectHandle owner;
        return With([&](SkeletalMeshComponent& c) noexcept {
                   owner = c.GetOwner();
                   return true;
               }) &&
               fixture.world
                   ->With<Actor>(
                       owner,
                       [&](Actor& actor) noexcept { return actor.SetRootComponent(component); })
                   .IsOk();
    }

    // 넣기 전에 고칠 수 있다. 실패하면 null이다.
    MutableBlend NewBlend() noexcept {
        auto made = MutableBlend::TryMake(fixture.allocator, fixture.allocator);
        if (!made) {
            return {};
        }

        AnimationBlendShared& blend = *made.Value();
        blend.skeleton = SkeletonAsset;
        AnimationBlendAxis axis;
        axis.max = 1.0f;
        const bool filled = AddClip(blend, SlowLength, SlowArm) &&
                            AddClip(blend, FastLength, FastArm) && blend.axes.TryPushBack(axis) &&
                            Layout(blend);
        return filled ? Move(made.Value()) : MutableBlend{};
    }

    bool AddClip(AnimationBlendShared& blend, float length, float arm) noexcept {
        SharedAnimationClip clip = NewCompositionClip(fixture.allocator);
        if (!clip.data) {
            return false;
        }

        AnimationClipData& data = EditClip(clip);
        data.skeleton = SkeletonAsset;
        data.playLength = length;
        data.playback.sampleRate = FrameRate::TryCreate(1, static_cast<uint32>(length)).Value();
        data.playback.sampleCount = 2;
        bool filled =
            data.skeletonReference.TryAppend(assets.skeleton.bones.referencePose.View()).IsOk();
        const float offsets[] = {0.0f, arm};
        for (uint16 bone = 0; bone < 2; ++bone) {
            ClipPlaybackTrack track(fixture.allocator);
            filled = filled && track.translation.TryPushBack(Vec3(offsets[bone], 0.0f, 0.0f)) &&
                     track.rotation.TryPushBack(Quat::Identity()) &&
                     track.scale.TryPushBack(Vec3::One()) &&
                     data.playback.trackToBone.TryPushBack(bone) &&
                     data.playback.tracks.TryPushBack(Move(track));
        }

        AnimationBlendSample sample;
        sample.clip = static_cast<uint32>(blend.clips.Size());
        sample.position = Vec2(static_cast<float>(blend.samples.Size()), 0.0f);
        return filled && blend.clips.TryPushBack(Move(clip)) && blend.samples.TryPushBack(sample);
    }

    // 표본이나 마커를 고친 뒤에 다시 부른다.
    static bool Layout(AnimationBlendShared& blend) noexcept {
        return BuildAnimationBlendLayout(blend.axes.View(), blend.samples.View(), false,
                                         AnimationBlendDiagonal::Tangential, blend.layout)
                   .IsOk() &&
               BuildAnimationBlendMarkers(blend.samples.View(), blend.clips.View(), blend.markers)
                   .IsOk();
    }

    static AnimationClipData& ClipOf(const MutableBlend& blend, usize index) noexcept {
        return EditClip(blend->clips[index]);
    }

    bool AddClipEvent(const MutableBlend& blend, usize clip, StringView name, float time,
                      float duration = 0.0f) noexcept {
        ClipEvent event;
        event.name = N(name);
        event.time = time;
        event.duration = duration;
        return ClipOf(blend, clip).events.TryPushBack(Move(event)).IsOk();
    }

    // clip의 morph 커브 m0을 내내 value로 둔다.
    bool AddMorph(const MutableBlend& blend, usize clip, float value) noexcept {
        ClipCurve curve(fixture.allocator);
        curve.name = N("m0");
        return curve.curve.TryAddKey(0.0f, value).IsOk() &&
               ClipOf(blend, clip).playback.curves.TryPushBack(Move(curve)).IsOk();
    }

    // 시간 순서로 부르고, 다 더하면 Layout을 다시 부른다.
    bool AddMarker(const MutableBlend& blend, usize clip, StringView name, float time) noexcept {
        ClipSyncMarker marker;
        marker.name = N(name);
        marker.time = time;
        return ClipOf(blend, clip).syncMarkers.TryPushBack(marker).IsOk();
    }

    // 두 클립의 root를 RootSpeed로 움직인다.
    static bool MakeRootMove(const MutableBlend& blend) noexcept {
        blend->hasRootMotion = true;
        for (usize index = 0; index < blend->clips.Size(); ++index) {
            AnimationClipData& data = ClipOf(blend, index);
            data.rootMotion.enable = true;
            if (!data.playback.tracks[Root].translation.TryPushBack(
                    Vec3(RootSpeed * data.playLength, 0.0f, 0.0f))) {
                return false;
            }
        }

        return true;
    }

    SoftObjectRef<AnimationAsset> Reference(AssetId asset) noexcept {
        SoftObjectRef<AnimationAsset> reference(fixture.allocator);
        CHECK(reference.TryAssign(asset, {}));
        return reference;
    }

    bool ApplyBlend(const MutableBlend& blend) noexcept {
        return blend && With([&](SkeletalMeshComponent& c) noexcept {
                   return c.ApplyLoadedAnimationBlend(BlendAsset, blend).IsOk();
               });
    }

    // 재생하고 바로 입력을 준다.
    bool PlayBlend(const MutableBlend& blend, float input, bool loops = true) noexcept {
        const auto reference = Reference(BlendAsset);
        return With([&](SkeletalMeshComponent& c) noexcept {
                   return c.PlayAnimation(reference, loops).IsOk();
               }) &&
               ApplyBlend(blend) && SetInput(input);
    }

    // step은 0.3초의 일반 이벤트이고 swing은 0.5–0.7초의 구간 이벤트다.
    SharedPtr<const AnimationClipShared> EventClip(float rateScale = 1.0f) noexcept {
        auto clip = mesh_fixture::MakeAnimatedClip(fixture.allocator, assets.skeleton, N("m0"),
                                                   N("step"), N("swing"));
        if (clip) {
            // 방금 만든 것이라 원래 const가 아닌 객체다.
            const_cast<AnimationClipShared&>(*clip).rateScale = rateScale;
        }

        return clip;
    }

    bool PlayEventClip(bool loops = true, float rateScale = 1.0f) noexcept {
        const auto clip = EventClip(rateScale);
        const auto reference = Reference(ClipAsset);
        return clip && With([&](SkeletalMeshComponent& c) noexcept {
                   return c.PlayAnimation(reference, loops).IsOk() &&
                          c.ApplyLoadedClip(ClipAsset, clip).IsOk();
               });
    }

    bool SetInput(float input) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return c.SetAnimationBlendInput(Vec2(input, 0.0f)).IsOk();
        });
    }

    bool SetMode(RootMotionMode mode) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            c.SetRootMotionMode(mode);
            return true;
        });
    }

    bool IsAtPosition(float position) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return Near(c.Position(), position, BlendTolerance);
        });
    }

    bool IsPlaying() noexcept {
        return With([](SkeletalMeshComponent& c) noexcept { return c.IsPlaying(); });
    }

    bool HasBlend() noexcept {
        return With(
            [](SkeletalMeshComponent& c) noexcept { return c.LoadedAnimationBlend() != nullptr; });
    }

    // 이동 쪽처럼 시간을 진행한다. 움직임이 없으면 음수다.
    float Advance(double delta) noexcept {
        float moved = -1.0f;
        (void)With([&](SkeletalMeshComponent& c) noexcept {
            if (const Optional<Transform3f> motion = c.AdvanceRootMotion(delta); motion) {
                moved = motion->translation.x;
            }

            return true;
        });
        return moved;
    }

    bool IsActorAt(float x) noexcept {
        return With([&](SkeletalMeshComponent& c) noexcept {
            return Near(static_cast<float>(c.WorldLocation().x), x, BlendTolerance);
        });
    }

    // 단일 재생의 이벤트를 받은 수다.
    usize CountOf(ClipEventPhase phase, StringView name) noexcept {
        const Seen expected = Fired({}, phase, N(name));
        usize count = 0;
        for (const Seen& entry : recorder.seen) {
            count += entry == expected ? 1 : 0;
        }

        return count;
    }
};

} // namespace rocks::test::blend_component_fixture
