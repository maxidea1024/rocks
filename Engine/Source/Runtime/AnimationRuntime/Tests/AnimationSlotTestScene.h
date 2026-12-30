#pragma once

#include "CompositionClipTestSupport.h"

#include <Animation/ClipSource.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationSlotEvaluation.h>
#include <AnimationRuntime/PoseChannels.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>

#include <Base/InitializerList.h>

// 슬롯 하나의 평가를 보는 시험이 함께 쓰는 장면이다(Docs/Design/AnimationComposition 7.1절).
namespace rocks::test::animation_slot_fixture {

using composition_test::EditClip;
using composition_test::NewCompositionClip;

inline constexpr float Tolerance = 1.0e-4f;

// 본 번호다.
inline constexpr uint16 Root = 0;
inline constexpr uint16 Child = 1;

inline AnimationCompositionPlacedSegment Placed(const AnimationCompositionTrack& track,
                                                float clipStart, float clipEnd, double rate,
                                                uint32 loops) noexcept {
    AnimationCompositionPlacedSegment segment;
    segment.loopCount = loops;
    segment.clipStartTime = clipStart;
    segment.clipEndTime = clipEnd;
    segment.rate = rate;
    segment.start = track.length;
    segment.length = static_cast<double>(loops) *
                     (static_cast<double>(clipEnd) - static_cast<double>(clipStart)) /
                     math::Abs(rate);
    return segment;
}

inline bool AddSegment(AnimationCompositionTrack& track, float clipStart, float clipEnd,
                       double rate, uint32 loops) noexcept {
    const AnimationCompositionPlacedSegment segment =
        Placed(track, clipStart, clipEnd, rate, loops);
    track.length += segment.length;
    return track.segments.TryPushBack(segment).IsOk();
}

inline bool NearVector(const Vec3& value, const Vec3& expected) noexcept {
    return Near(value.x, expected.x, Tolerance) && Near(value.y, expected.y, Tolerance) &&
           Near(value.z, expected.z, Tolerance);
}

// 클립 하나를 트랙 하나에 놓은 컴포지션과 그 연결이다.
struct SlotComposition {
    explicit SlotComposition(Allocator& allocator) noexcept : data(allocator), binding(allocator) {
    }

    AnimationSlotPlayback Play(float position, float weight) const noexcept {
        AnimationSlotPlayback playback;
        playback.composition = &data;
        playback.binding = &binding;
        playback.position = position;
        playback.weight = weight;
        return playback;
    }

    AnimationCompositionData data;
    AnimationCompositionBinding binding;
};

// 스켈레톤: root → child(기준 이동 (0, 10, 0)). 클립은 모두 1초다.
// - hold: child (0, 20, 0), 커브 Glow 2·Heat 4.
// - move: root (0, 0, 0) → (8, 0, 0), root motion을 켬.
// - raise: 참조 pose 기준 가산. child (0, 13, 0)이라 차이는 (0, 3, 0)이고 커브 Glow 1이다.
// 바탕은 child (4, 0, 0), 커브 Glow 6·Base 1이다.
struct SlotFixture {
    SlotFixture() noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), bones(allocator),
          required(allocator), hold(allocator), move(allocator), raise(allocator),
          source(allocator), out(allocator), sourceChannels(allocator), outChannels(allocator),
          scratch(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk() && AddBone("root", NoParentBone, 0.0) &&
                AddBone("child", Root, 10.0) && BuildBones() && Require({Root, Child});
        ready = ready && AddClip(hold, Child, {Vec3(0.0f, 20.0f, 0.0f)}) &&
                AddCurve(EditClip(hold.data.clips[0]).playback.curves, "Glow", {2.0f}) &&
                AddCurve(EditClip(hold.data.clips[0]).playback.curves, "Heat", {4.0f}) &&
                AddClip(move, Root, {Vec3::Zero(), Vec3(8.0f, 0.0f, 0.0f)}) &&
                AddClip(raise, Child, {Vec3(0.0f, 13.0f, 0.0f)}) &&
                AddCurve(EditClip(raise.data.clips[0]).playback.curves, "Glow", {1.0f});
        if (!ready) {
            return;
        }

        EditClip(move.data.clips[0]).rootMotion.enable = true;
        raise.data.tracks[0].additiveType = AdditiveType::LocalSpace;
        EditClip(raise.data.clips[0]).additiveType = AdditiveType::LocalSpace;
        EditClip(raise.data.clips[0]).additiveBasePose = AdditiveBasePose::RefPose;
        ready = Bind(hold) && Bind(move) && Bind(raise) && source.TryResize(bones.BoneCount()) &&
                out.TryResize(bones.BoneCount()) && sourceChannels.curves.TrySet(N("Glow"), 6.0f) &&
                sourceChannels.curves.TrySet(N("Base"), 1.0f);
        if (ready) {
            source[Root] = Transform3f::Identity();
            source[Child] = Transform3f(Quat::Identity(), Vec3(4.0f, 0.0f, 0.0f), Vec3::One());
        }
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(StringView text, int32 parent, double height) noexcept {
        for (BoneHierarchy* hierarchy : {&mesh.bones, &skeleton.bones}) {
            BoneInfo bone(allocator);
            bone.name = N(text);
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(
                    Transform(Quatd::Identity(), Vec3d(0.0, height, 0.0), Vec3d::One()))) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    bool BuildBones() noexcept {
        PoseSkeletonReport report(allocator);
        return BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk();
    }

    bool Require(std::initializer_list<uint16> list) noexcept {
        Array<uint16> lod(allocator);
        for (const uint16 bone : list) {
            if (!lod.TryPushBack(bone)) {
                return false;
            }
        }

        RequiredBonesInput input;
        input.lodRequiredBones = lod.View();
        return BuildRequiredBones(bones, input, required).IsOk();
    }

    // 1초마다 키가 하나인 이동 트랙을 가진 1초 클립과, 그것을 한 번 놓은 트랙을 만든다.
    bool AddClip(SlotComposition& composition, uint16 bone,
                 std::initializer_list<Vec3> translations) noexcept {
        SharedAnimationClip clip = NewCompositionClip(allocator);
        AnimationClipData& value = EditClip(clip);
        value.playLength = 1.0f;
        value.playback.sampleRate = FrameRate::TryCreate(1, 1).Value();
        value.playback.sampleCount = 2;
        ClipPlaybackTrack track(allocator);
        for (const Vec3& translation : translations) {
            if (!track.translation.TryPushBack(translation)) {
                return false;
            }
        }

        AnimationCompositionTrack slotTrack(allocator);
        composition.data.length = 1.0f;
        return track.rotation.TryPushBack(Quat::Identity()) &&
               track.scale.TryPushBack(Vec3::One()) &&
               value.playback.trackToBone.TryPushBack(bone) &&
               value.playback.tracks.TryPushBack(Move(track)) &&
               value.skeletonReference.TryAppend(skeleton.bones.referencePose.View()) &&
               composition.data.clips.TryPushBack(Move(clip)) &&
               AddSegment(slotTrack, 0.0f, 1.0f, 1.0, 1) &&
               composition.data.tracks.TryPushBack(Move(slotTrack));
    }

    // 키를 1초 간격으로 놓은 커브다.
    bool AddCurve(Array<ClipCurve>& curves, StringView name,
                  std::initializer_list<float> values) noexcept {
        ClipCurve curve(allocator);
        curve.name = N(name);
        float time = 0.0f;
        for (const float value : values) {
            if (!curve.curve.TryAddKey(time, value)) {
                return false;
            }

            time += 1.0f;
        }

        return curves.TryPushBack(Move(curve)).IsOk();
    }

    bool Bind(SlotComposition& composition) noexcept {
        Array<SharedAnimationClipWarning> warnings(allocator);
        return BuildAnimationCompositionBinding(bones, composition.data, composition.binding,
                                                warnings)
            .IsOk();
    }

    Result<void> Evaluate(std::initializer_list<AnimationSlotPlayback> list,
                          AnimationSlotScratch& buffers, bool extractRootMotion = false) noexcept {
        return EvaluateInto(list, buffers, extractRootMotion, outChannels);
    }

    Result<void> EvaluateInto(std::initializer_list<AnimationSlotPlayback> list,
                              AnimationSlotScratch& buffers, bool extractRootMotion,
                              PoseChannels& channels) noexcept {
        Array<AnimationSlotPlayback> playbacks(allocator);
        for (const AnimationSlotPlayback& playback : list) {
            if (auto pushed = playbacks.TryPushBack(playback); !pushed) {
                return pushed;
            }
        }

        AnimationSlotOptions options;
        options.extractRootMotion = extractRootMotion;
        options.attributeModes = attributeModes;
        return EvaluateAnimationSlot(bones, required, playbacks.View(), options, source.View(),
                                     sourceChannels, out.View(), channels, buffers);
    }

    // 평가한 child의 이동이 expected인지다.
    bool ChildIs(std::initializer_list<AnimationSlotPlayback> list, const Vec3& expected) noexcept {
        return Evaluate(list, scratch).IsOk() && NearVector(out[Child].translation, expected) &&
               NearVector(out[Child].scale, Vec3::One()) &&
               Near(math::Abs(out[Child].rotation.w), 1.0f, Tolerance);
    }

    bool CurveIs(StringView name, float expected) noexcept {
        return outChannels.curves.Contains(N(name)) &&
               Near(outChannels.curves.Get(N(name)), expected, Tolerance);
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    RequiredBones required;
    SlotComposition hold;
    SlotComposition move;
    SlotComposition raise;
    Array<Transform3f> source;
    Array<Transform3f> out;
    PoseChannels sourceChannels;
    PoseChannels outChannels;
    // nullptr이면 속성은 모두 Blend다.
    const AnimationAttributeBlendModeTable* attributeModes = nullptr;
    AnimationSlotScratch scratch;
    bool ready = false;
};

// child의 scale만 다른 프로필을 스켈레톤에 넣고 본을 다시 연결한다.
struct ProfileFixture : SlotFixture {
    ProfileFixture() noexcept {
        ready = ready && AddProfile("Fast", BoneBlendProfileMode::TimeFactor, 0.5f) &&
                AddProfile("Instant", BoneBlendProfileMode::TimeFactor, 0.0f) &&
                AddProfile("Half", BoneBlendProfileMode::WeightFactor, 0.5f) &&
                AddProfile("Never", BoneBlendProfileMode::WeightFactor, 0.0f) && BuildBones();
    }

    bool AddProfile(StringView name, BoneBlendProfileMode mode, float scale) noexcept {
        BoneBlendProfile profile(allocator);
        profile.name = N(name);
        profile.mode = mode;
        BoneBlendScale bone;
        bone.boneName = N("child");
        bone.scale = scale;
        return profile.bones.TryPushBack(bone) &&
               skeleton.blendProfiles.TryPushBack(Move(profile)).IsOk();
    }

    // 1초 Linear 블렌드 인이 time초 지난 재생이다.
    AnimationSlotPlayback In(const SlotComposition& composition, StringView profile,
                             double time) noexcept {
        return Blending(composition, profile, 0.0f, 1.0f, time);
    }

    // 다 끝난 블렌드 인 뒤에 정지한 재생이다.
    AnimationSlotPlayback Out(const SlotComposition& composition, StringView profile,
                              double time) noexcept {
        return Blending(composition, profile, 1.0f, 0.0f, time);
    }

    AnimationSlotPlayback Blending(const SlotComposition& composition, StringView profile,
                                   float from, float to, double time) noexcept {
        AnimationCompositionBlendStep step;
        step.boneProfile = N(profile);
        step.from = from;
        step.to = to;
        step.alpha = static_cast<float>(time);
        step.easing = BlendEasing::Linear;
        AnimationSlotPlayback playback = composition.Play(0.5f, from + (to - from) * step.alpha);
        playback.blendSteps.PushBack(step);
        return playback;
    }

    bool RootIs(float x) const noexcept {
        return NearVector(out[Root].translation, Vec3(x, 0.0f, 0.0f));
    }
};

} // namespace rocks::test::animation_slot_fixture
