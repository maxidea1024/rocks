#pragma once

#include "CompositionClipTestSupport.h"

#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/Blend/AnimationBlendData.h>
#include <AnimationRuntime/Blend/AnimationBlendExtraction.h>
#include <AnimationRuntime/Blend/AnimationBlendPlayer.h>
#include <AnimationRuntime/Blend/AnimationBlendScratch.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <AnimationRuntime/SharedAnimationClipBinding.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/NFailAllocator.h>

// 손으로 만든 재생 자료로 애니메이션 블렌드를 재생하는 시험이 함께 쓰는
// 장면이다(Docs/Design/AnimationBlend 6장).
namespace rocks::test::blend_player_fixture {

using composition_test::EditClip;
using composition_test::NewCompositionClip;

inline constexpr uint16 Root = 0;
inline constexpr uint16 Child = 1;

// 스켈레톤은 root → child(기준 이동 (0, 10, 0))다. 축은 하나이고 표본을 0, 1, 2, …에 놓으므로 입력
// 0.25는 표본 0의 0.75와 표본 1의 0.25다. 클립의 길이는 sampleRate로 정하고 키는 처음과 끝 둘이다.
struct BlendPlayerScene {
    explicit BlendPlayerScene(uint32 boneCount = 2) noexcept
        : failing(allocator), names(allocator), mesh(allocator), skeleton(allocator),
          bones(allocator), required(allocator), data(allocator), bindings(allocator),
          player(failing), scratch(failing) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        for (uint32 bone = 0; ready && bone < boneCount; ++bone) {
            constexpr StringView BoneNames[] = {"root", "child", "tip"};
            ready = AddBone(BoneNames[bone], static_cast<int32>(bone) - 1);
        }

        data.eventMode = AnimationBlendEventMode::HighestWeight;
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(StringView text, int32 parent) noexcept {
        BoneHierarchy* const hierarchies[] = {&mesh.bones, &skeleton.bones};
        for (BoneHierarchy* hierarchy : hierarchies) {
            BoneInfo bone(allocator);
            bone.name = N(text);
            bone.parentIndex = parent;
            if (!hierarchy->bones.TryPushBack(rocks::Move(bone)) ||
                !hierarchy->referencePose.TryPushBack(Transform(
                    Quatd::Identity(), Vec3d(0.0, parent < 0 ? 0.0 : 10.0, 0.0), Vec3d::One()))) {
                return false;
            }
        }

        return skeleton.retargetModes.TryPushBack(BoneTranslationRetarget::Animation).IsOk();
    }

    // seconds초 클립을 더한다. bone의 이동이 from에서 to로, 회전이 항등에서 rotation으로 간다.
    // 번호는 더한 순서다.
    bool AddClip(FrameRate rate, uint16 bone, const Vec3& from, const Vec3& to,
                 const Quat& rotation = Quat::Identity()) noexcept {
        SharedAnimationClip clip = NewCompositionClip(allocator);
        AnimationClipData& value = EditClip(clip);
        value.playback.sampleRate = rate;
        value.playback.sampleCount = 2;
        value.playLength = static_cast<float>(value.playback.Length());
        ClipPlaybackTrack track(allocator);
        return track.translation.TryPushBack(from) && track.translation.TryPushBack(to) &&
               track.rotation.TryPushBack(Quat::Identity()) &&
               track.rotation.TryPushBack(rotation) && track.scale.TryPushBack(Vec3::One()) &&
               value.playback.trackToBone.TryPushBack(bone) &&
               value.playback.tracks.TryPushBack(rocks::Move(track)) &&
               value.skeletonReference.TryAppend(skeleton.bones.referencePose.View()) &&
               data.clips.TryPushBack(rocks::Move(clip));
    }

    // 움직이지 않는 seconds초 클립이다. 길이는 numerator/denominator의 역수(초)다.
    bool AddStill(uint32 numerator, uint32 denominator) noexcept {
        const Vec3 rest(0.0f, 10.0f, 0.0f);
        return AddClip(FrameRate::TryCreate(numerator, denominator).Value(), Child, rest, rest);
    }

    // root가 x로 distance만큼 가고 root motion을 켠 클립이다.
    bool AddMover(uint32 numerator, uint32 denominator, float distance) noexcept {
        if (!AddClip(FrameRate::TryCreate(numerator, denominator).Value(), Root, Vec3::Zero(),
                     Vec3(distance, 0.0f, 0.0f))) {
            return false;
        }

        data.hasRootMotion = true;
        Clip(data.clips.Size() - 1).rootMotion.enable = true;
        return true;
    }

    AnimationClipData& Clip(usize index) noexcept {
        return EditClip(data.clips[index]);
    }

    bool AddEvent(usize clip, float time, float duration = 0.0f) noexcept {
        ClipEvent event;
        event.time = time;
        event.duration = duration;
        return Clip(clip).events.TryPushBack(Move(event)).IsOk();
    }

    // 마커는 시간 순서로 더한다.
    bool AddMarker(usize clip, StringView name, float time) noexcept {
        ClipSyncMarker marker;
        marker.name = N(name);
        marker.time = time;
        return Clip(clip).syncMarkers.TryPushBack(marker).IsOk();
    }

    bool AddCurve(usize clip, StringView name, float start, float end) noexcept {
        ClipCurve curve(allocator);
        curve.name = N(name);
        return curve.curve.TryAddKey(0.0f, start) &&
               curve.curve.TryAddKey(Clip(clip).playLength, end) &&
               Clip(clip).playback.curves.TryPushBack(rocks::Move(curve));
    }

    // 표본을 다음 자리에 놓는다.
    bool AddSample(uint32 clip, float rateScale = 1.0f) noexcept {
        AnimationBlendSample sample;
        sample.clip = clip;
        sample.position = Vec2(static_cast<float>(data.samples.Size()), 0.0f);
        sample.rateScale = rateScale;
        return data.samples.TryPushBack(sample).IsOk();
    }

    bool AddFrame(uint32 clip, float seconds) noexcept {
        if (!AddSample(clip)) {
            return false;
        }

        data.samples.Last().useSingleFrame = true;
        data.samples.Last().singleFrameTime = seconds;
        return true;
    }

    // 표본을 다 놓은 뒤에 한 번 부른다.
    bool Start() noexcept {
        AnimationBlendAxis axis;
        axis.max = static_cast<float>(math::Max<usize>(data.samples.Size(), 2) - 1);
        PoseSkeletonReport report(allocator);
        Array<SharedAnimationClipWarning> warnings(allocator);
        Array<uint16> lod(allocator);
        for (usize bone = 0; bone < mesh.bones.bones.Size(); ++bone) {
            if (!lod.TryPushBack(static_cast<uint16>(bone))) {
                return false;
            }
        }

        RequiredBonesInput input;
        input.lodRequiredBones = lod.View();
        return ready && (!data.axes.IsEmpty() || data.axes.TryPushBack(axis)) &&
               BuildAnimationBlendLayout(data.axes.View(), data.samples.View(), false,
                                         AnimationBlendDiagonal::Tangential, data.layout) &&
               BuildAnimationBlendMarkers(data.samples.View(), data.clips.View(), data.markers) &&
               BuildPoseSkeleton(mesh, skeleton, bones, report) &&
               BuildRequiredBones(bones, input, required) &&
               BindSharedAnimationClips(bones, data.clips.View(), bindings, warnings) &&
               player.Initialize(data) && scratch.Prepare(data, bones);
    }

    void Advance(double input, double deltaSeconds, float playRate = 1.0f,
                 bool loop = true) noexcept {
        AnimationBlendStep step;
        step.input = Vec2d(input, 0.0);
        step.deltaSeconds = deltaSeconds;
        step.playRate = playRate;
        step.loop = loop;
        player.Advance(data, step);
    }

    void AdvanceTo(double input, double position, bool passes, bool loop = true) noexcept {
        AnimationBlendStep step;
        step.input = Vec2d(input, 0.0);
        step.loop = loop;
        player.AdvanceTo(data, step, position, passes);
    }

    // 표본 sample의 마지막 진행이다. 없으면 가중이 음수다.
    AnimationBlendSamplePlayback Of(uint32 sample) const noexcept {
        for (const AnimationBlendSamplePlayback& playback : player.Samples()) {
            if (playback.sample == sample) {
                return playback;
            }
        }

        AnimationBlendSamplePlayback missing;
        missing.weight = -1.0f;
        return missing;
    }

    Optional<Transform3f> RootMotion() const noexcept {
        return ExtractAnimationBlendRootMotion(data, bindings.View(), player.Samples());
    }

    SystemAllocator allocator;
    // 재생기와 작업 버퍼만 여기에서 할당한다.
    NFailAllocator failing;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    RequiredBones required;
    AnimationBlendData data;
    Array<ClipBinding> bindings;
    AnimationBlendPlayer player;
    AnimationBlendScratch scratch;
    bool ready = false;
};

} // namespace rocks::test::blend_player_fixture
