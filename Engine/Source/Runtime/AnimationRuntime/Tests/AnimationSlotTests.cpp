#include "CompositionClipTestSupport.h"

#include <Animation/ClipSource.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionClipPosition.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionWeight.h>
#include <AnimationRuntime/Composition/AnimationSlotEvaluation.h>
#include <AnimationRuntime/Composition/AnimationSlotWeights.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AnimationRuntime/RequiredBones.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// ACM4 시험이다(Docs/Design/AnimationComposition 7.1, 11.2절): 위치에서 클립 시간 찾기, 슬롯 하나의
// 블렌드.
namespace rocks::test {
namespace animation_slot_tests_file {

using composition_test::EditClip;
using composition_test::NewCompositionClip;

constexpr float Tolerance = 1.0e-4f;

// 본 번호다.
constexpr uint16 Root = 0;
constexpr uint16 Child = 1;

AnimationCompositionPlacedSegment Placed(const AnimationCompositionTrack& track, float clipStart,
                                         float clipEnd, double rate, uint32 loops) noexcept {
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

bool AddSegment(AnimationCompositionTrack& track, float clipStart, float clipEnd, double rate,
                uint32 loops) noexcept {
    const AnimationCompositionPlacedSegment segment =
        Placed(track, clipStart, clipEnd, rate, loops);
    track.length += segment.length;
    return track.segments.TryPushBack(segment).IsOk();
}

bool IsAt(const AnimationCompositionTrack& track, float position, bool atSectionEnd, uint32 segment,
          uint32 loop, double seconds) noexcept {
    const auto found = FindAnimationCompositionClip(track, position, atSectionEnd);
    return found && found->segment == segment && found->loop == loop && found->seconds == seconds;
}

// 트랙: [0, 1) 클립 0.25–0.75초를 두 번, [1, 2] 클립 0–1초를 두 배로 거꾸로 두 번.
TEST(AnimationSlot_ClipPosition) {
    SystemAllocator allocator;
    AnimationCompositionTrack track(allocator);
    CHECK(!FindAnimationCompositionClip(track, 0.0f, false));
    REQUIRE(AddSegment(track, 0.25f, 0.75f, 1.0, 2) && AddSegment(track, 0.0f, 1.0f, -2.0, 2));
    CHECK(IsAt(track, 0.0f, false, 0, 0, 0.25));
    CHECK(IsAt(track, 0.125f, false, 0, 0, 0.375));
    CHECK(IsAt(track, 0.875f, false, 0, 1, 0.625));
    CHECK(IsAt(track, 1.25f, false, 1, 0, 0.5));
    CHECK(IsAt(track, 1.625f, false, 1, 1, 0.75));

    // 만나는 시간에는 뒤의 것, 섹션의 끝이면 앞의 것이다.
    CHECK(IsAt(track, 0.5f, false, 0, 1, 0.25));
    CHECK(IsAt(track, 0.5f, true, 0, 0, 0.75));
    CHECK(IsAt(track, 1.0f, false, 1, 0, 1.0));
    CHECK(IsAt(track, 1.0f, true, 0, 1, 0.75));
    CHECK(IsAt(track, 1.5f, false, 1, 1, 1.0));
    CHECK(IsAt(track, 1.5f, true, 1, 0, 0.0));

    // 섹션의 끝이 경계를 반올림만큼 넘어도 앞의 것이다. 허용 오차보다 멀면 뒤의 것이다.
    constexpr float JustAfterSegment = 1.0000001f;
    constexpr float JustAfterLoop = 0.50001f;
    static_assert(JustAfterSegment > 1.0f);
    CHECK(IsAt(track, JustAfterSegment, true, 0, 1, 0.75));
    CHECK(IsAt(track, JustAfterLoop, true, 0, 0, 0.75));
    const auto after = FindAnimationCompositionClip(track, JustAfterSegment, false);
    CHECK(after && after->segment == 1 && after->loop == 0);
    const auto beyond = FindAnimationCompositionClip(track, 1.001f, true);
    CHECK(beyond && beyond->segment == 1 && beyond->loop == 0);

    // 트랙의 끝과 그 뒤는 마지막 세그먼트의 끝이다.
    CHECK(IsAt(track, 2.0f, false, 1, 1, 0.0));
    CHECK(IsAt(track, 2.0f, true, 1, 1, 0.0));
    CHECK(IsAt(track, 9.0f, false, 1, 1, 0.0));
    CHECK(IsAt(track, 0.0f, true, 0, 0, 0.25));
}

// 세그먼트의 경계가 float로 나타낼 수 없는 자리여도 그 자리(반올림한 위치)는 뒤 세그먼트다.
TEST(AnimationSlot_ClipPositionRounding) {
    constexpr float ClipLength = 7.0f / 30.0f;
    SystemAllocator allocator;
    AnimationCompositionTrack track(allocator);
    REQUIRE(AddSegment(track, 0.0f, ClipLength, 0.7f, 3) &&
            AddSegment(track, 0.0f, ClipLength, 0.7f, 1));
    const double boundary = track.segments[1].start;
    const float position = static_cast<float>(boundary);
    REQUIRE(static_cast<double>(position) < boundary);
    CHECK(IsAt(track, position, false, 1, 0, 0.0));
    const auto held = FindAnimationCompositionClip(track, position, true);
    REQUIRE(held);
    CHECK(held->segment == 0 && held->loop == 2 &&
          Near(static_cast<float>(held->seconds), ClipLength, Tolerance));

    // 반복이 시작하는 자리도 모두 그 반복의 처음이다.
    for (uint32 loop = 0; loop < 3; ++loop) {
        const double start = track.segments[0].length * static_cast<double>(loop) / 3.0;
        const auto found = FindAnimationCompositionClip(track, static_cast<float>(start), false);
        REQUIRE(found);
        CHECK(found->segment == 0 && found->loop == loop);
        CHECK(Near(static_cast<float>(found->seconds), 0.0f, Tolerance));
    }
}

bool NearVector(const Vec3& value, const Vec3& expected) noexcept {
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
          source(allocator), out(allocator), sourceCurves(allocator), outCurves(allocator),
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
                out.TryResize(bones.BoneCount()) && sourceCurves.TrySet(N("Glow"), 6.0f) &&
                sourceCurves.TrySet(N("Base"), 1.0f);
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
        return EvaluateInto(list, buffers, extractRootMotion, outCurves);
    }

    Result<void> EvaluateInto(std::initializer_list<AnimationSlotPlayback> list,
                              AnimationSlotScratch& buffers, bool extractRootMotion,
                              CurveSet& curves) noexcept {
        Array<AnimationSlotPlayback> playbacks(allocator);
        for (const AnimationSlotPlayback& playback : list) {
            if (auto pushed = playbacks.TryPushBack(playback); !pushed) {
                return pushed;
            }
        }

        return EvaluateAnimationSlot(bones, required, playbacks.View(), extractRootMotion,
                                     source.View(), sourceCurves, out.View(), curves, buffers);
    }

    // 평가한 child의 이동이 expected인지다.
    bool ChildIs(std::initializer_list<AnimationSlotPlayback> list, const Vec3& expected) noexcept {
        return Evaluate(list, scratch).IsOk() && NearVector(out[Child].translation, expected) &&
               NearVector(out[Child].scale, Vec3::One()) &&
               Near(math::Abs(out[Child].rotation.w), 1.0f, Tolerance);
    }

    bool CurveIs(StringView name, float expected) noexcept {
        return outCurves.Contains(N(name)) && Near(outCurves.Get(N(name)), expected, Tolerance);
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
    CurveSet sourceCurves;
    CurveSet outCurves;
    AnimationSlotScratch scratch;
    bool ready = false;
};

// 바탕 S = (4, 0, 0), hold H = (0, 20, 0), raise의 차이 D = (0, 3, 0)이다. 가산의 가중도 합에
// 들어간다(UE GetSlotWeight).
TEST(AnimationSlot_Weights) {
    SlotFixture fixture;
    REQUIRE(fixture.ready);
    const auto hold = [&](float weight) noexcept { return fixture.hold.Play(0.5f, weight); };
    const auto raise = [&](float weight) noexcept { return fixture.raise.Play(0.5f, weight); };
    // move의 child는 참조 pose (0, 10, 0)이다.
    const auto move = [&](float weight) noexcept { return fixture.move.Play(0.0f, weight); };
    CHECK(fixture.ChildIs({}, Vec3(4.0f, 0.0f, 0.0f)));
    CHECK(fixture.ChildIs({hold(0.0f), raise(0.0f)}, Vec3(4.0f, 0.0f, 0.0f)));
    // 0.25 H + 0.75 S
    CHECK(fixture.ChildIs({hold(0.25f)}, Vec3(3.0f, 5.0f, 0.0f)));
    CHECK(fixture.ChildIs({hold(1.0f)}, Vec3(0.0f, 20.0f, 0.0f)));
    // 합이 2라 반씩이고 바탕은 없다.
    CHECK(fixture.ChildIs({hold(1.0f), move(1.0f)}, Vec3(0.0f, 15.0f, 0.0f)));
    // 0.5 H + 0.25 M + 0.25 S
    CHECK(fixture.ChildIs({hold(0.5f), move(0.25f)}, Vec3(1.0f, 12.5f, 0.0f)));
    // S + D
    CHECK(fixture.ChildIs({raise(1.0f)}, Vec3(4.0f, 3.0f, 0.0f)));
    // 0.25 H + 0.75 S + 0.5 D
    CHECK(fixture.ChildIs({raise(0.5f), hold(0.25f)}, Vec3(3.0f, 6.5f, 0.0f)));
    // 합이 2: 0.5 H + 0.5 S + 0.5 D
    CHECK(fixture.ChildIs({hold(1.0f), raise(1.0f)}, Vec3(2.0f, 11.5f, 0.0f)));
    // 가산 둘: 합이 2라 S + 0.5 D + 0.5 D
    CHECK(fixture.ChildIs({raise(1.0f), raise(1.0f)}, Vec3(4.0f, 3.0f, 0.0f)));
}

// 커브도 같은 가중이고, 컴포지션의 커브가 클립의 같은 이름을 덮는다. 컴포지션의 커브는 트랙이 끝난
// 뒤에도 타임라인 위치에서 읽는다.
TEST(AnimationSlot_Curves) {
    SlotFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.AddCurve(fixture.hold.data.curves, "Heat", {0.0f, 3.0f, 8.0f}));
    fixture.hold.data.length = 2.0f;
    REQUIRE(fixture.Evaluate({fixture.hold.Play(2.0f, 0.25f)}, fixture.scratch));
    CHECK(fixture.outCurves.Size() == 3);
    CHECK(fixture.CurveIs("Glow", 0.25f * 2.0f + 0.75f * 6.0f) &&
          fixture.CurveIs("Heat", 0.25f * 8.0f) && fixture.CurveIs("Base", 0.75f));

    // 가산: 0.5 (Glow 1)을 더한다.
    REQUIRE(fixture.Evaluate({fixture.raise.Play(0.5f, 0.5f)}, fixture.scratch));
    CHECK(fixture.outCurves.Size() == 2);
    CHECK(fixture.CurveIs("Glow", 6.5f) && fixture.CurveIs("Base", 1.0f));

    // 가중의 합이 2라 반씩이고 바탕은 없다.
    REQUIRE(fixture.Evaluate({fixture.hold.Play(1.0f, 1.0f), fixture.move.Play(0.0f, 1.0f)},
                             fixture.scratch));
    CHECK(fixture.outCurves.Size() == 2);
    CHECK(fixture.CurveIs("Glow", 1.0f) && fixture.CurveIs("Heat", 1.5f));

    // 아주 작은 가중은 평가하지 않는다.
    constexpr float TinyWeight = 5.0e-6f;
    REQUIRE(fixture.Evaluate({fixture.hold.Play(1.0f, TinyWeight)}, fixture.scratch));
    CHECK(fixture.outCurves.Size() == 2 && fixture.CurveIs("Base", 1.0f));

    // 재생이 없으면 앞의 결과가 남지 않고 바탕이 된다.
    REQUIRE(fixture.Evaluate({}, fixture.scratch));
    CHECK(fixture.outCurves.Size() == 2 && fixture.CurveIs("Glow", 6.0f));
}

// 위치에 맞는 클립 시간을 평가하고, root motion을 뽑는 재생이면 root를 고정한다.
TEST(AnimationSlot_PositionAndRootLock) {
    SlotFixture fixture;
    REQUIRE(fixture.ready);
    REQUIRE(fixture.Evaluate({fixture.move.Play(0.5f, 1.0f)}, fixture.scratch));
    CHECK(NearVector(fixture.out[Root].translation, Vec3(4.0f, 0.0f, 0.0f)));
    REQUIRE(fixture.Evaluate({fixture.move.Play(7.0f, 1.0f)}, fixture.scratch));
    CHECK(NearVector(fixture.out[Root].translation, Vec3(8.0f, 0.0f, 0.0f)));
    REQUIRE(fixture.Evaluate({fixture.move.Play(0.5f, 1.0f)}, fixture.scratch, true));
    CHECK(NearVector(fixture.out[Root].translation, Vec3::Zero()));

    // 고정하는 방식은 클립의 설정을 따른다.
    const Vec3 first(2.0f, 0.0f, 0.0f);
    AnimationClipData& clip = EditClip(fixture.move.data.clips[0]);
    clip.playback.tracks[0].translation[0] = first;
    clip.rootMotion.rootLock = RootMotionRootLock::FirstFrame;
    REQUIRE(fixture.Bind(fixture.move));
    REQUIRE(fixture.Evaluate({fixture.move.Play(0.5f, 1.0f)}, fixture.scratch, true));
    CHECK(NearVector(fixture.out[Root].translation, first));
}

// 트랙, 세그먼트, 클립 번호를 따로 쓴다. 섹션의 끝이면 만나는 자리에서도 앞 세그먼트의 pose다.
TEST(AnimationSlot_TracksAndSegments) {
    SlotFixture fixture;
    // AddClip은 클립과 함께 트랙도 하나 더한다.
    REQUIRE(fixture.ready && fixture.AddClip(fixture.hold, Child, {Vec3(0.0f, 30.0f, 0.0f)}));
    AnimationCompositionData& data = fixture.hold.data;
    REQUIRE(AddSegment(data.tracks[0], 0.0f, 1.0f, 1.0, 1));
    data.tracks[0].segments[1].clip = 1;
    data.tracks[1].segments[0].clip = 1;
    data.length = 2.0f;
    REQUIRE(fixture.Bind(fixture.hold));

    AnimationSlotPlayback playback = fixture.hold.Play(1.0f, 1.0f);
    CHECK(fixture.ChildIs({playback}, Vec3(0.0f, 30.0f, 0.0f)));
    playback.atSectionEnd = true;
    CHECK(fixture.ChildIs({playback}, Vec3(0.0f, 20.0f, 0.0f)));
    playback = fixture.hold.Play(0.5f, 1.0f);
    CHECK(fixture.ChildIs({playback}, Vec3(0.0f, 20.0f, 0.0f)));
    playback.track = 1;
    CHECK(fixture.ChildIs({playback}, Vec3(0.0f, 30.0f, 0.0f)));
}

// 다른 클립을 기준으로 하는 가산이다. 기준은 child (0, 11, 0), Glow 0.25다.
TEST(AnimationSlot_AdditiveBaseClip) {
    SlotFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(fixture.raise, Child, {Vec3(0.0f, 11.0f, 0.0f)}));
    AnimationCompositionData& data = fixture.raise.data;
    REQUIRE(fixture.AddCurve(EditClip(data.clips[1]).playback.curves, "Glow", {0.25f}));
    data.clips[0].baseClip = 1;
    EditClip(data.clips[0]).additiveBasePose = AdditiveBasePose::Scaled;
    REQUIRE(fixture.Bind(fixture.raise));
    CHECK(fixture.ChildIs({fixture.raise.Play(0.5f, 1.0f)}, Vec3(4.0f, 2.0f, 0.0f)));
    CHECK(fixture.CurveIs("Glow", 6.75f));
}

// 세그먼트가 없는 트랙은 슬롯을 쓰지 않는 것과 같아서 바탕도, 다른 재생의 가중도 바꾸지 않는다.
// 유효하지 않은 가산은 바탕을 바꾸지 않는다.
TEST(AnimationSlot_EmptyTrackAndInvalidAdditive) {
    SlotFixture fixture;
    REQUIRE(fixture.ready);
    fixture.hold.data.tracks[0].segments.Clear();
    CHECK(fixture.ChildIs({fixture.hold.Play(0.5f, 1.0f)}, Vec3(4.0f, 0.0f, 0.0f)));
    CHECK(fixture.outCurves.Size() == 2 && fixture.CurveIs("Glow", 6.0f));
    // move의 child는 참조 pose (0, 10, 0)이다.
    CHECK(fixture.ChildIs({fixture.hold.Play(0.5f, 1.0f), fixture.move.Play(0.0f, 1.0f)},
                          Vec3(0.0f, 10.0f, 0.0f)));

    // 기준 클립이 필요한데 비어 있다.
    EditClip(fixture.raise.data.clips[0]).additiveBasePose = AdditiveBasePose::Scaled;
    CHECK(fixture.ChildIs({fixture.raise.Play(0.5f, 1.0f)}, Vec3(4.0f, 0.0f, 0.0f)));
    CHECK(fixture.CurveIs("Glow", 6.0f));
}

// 평가 목록 밖의 본은 건드리지 않는다.
TEST(AnimationSlot_RequiredBonesOnly) {
    SlotFixture fixture;
    REQUIRE(fixture.ready && fixture.Require({Root}));
    const Vec3 marker(-7.0f, -7.0f, -7.0f);
    fixture.out[Child].translation = marker;
    REQUIRE(fixture.Evaluate({fixture.hold.Play(0.5f, 0.5f), fixture.raise.Play(0.5f, 0.5f)},
                             fixture.scratch));
    CHECK(fixture.out[Child].translation == marker);
    REQUIRE(fixture.Evaluate({}, fixture.scratch));
    CHECK(fixture.out[Child].translation == marker);
}

// 작업 버퍼를 다시 쓰면 할당하지 않는다. 어느 할당이 실패해도 오류를 돌려주고, 그 뒤 다시 부르면
// 맞는 결과가 나온다.
TEST(AnimationSlot_Allocation) {
    constexpr uint32 MaxAttempts = 200;
    SlotFixture fixture;
    REQUIRE(fixture.ready);
    const std::initializer_list<AnimationSlotPlayback> playbacks = {fixture.hold.Play(0.5f, 1.0f),
                                                                    fixture.move.Play(0.0f, 0.5f),
                                                                    fixture.raise.Play(0.5f, 0.5f)};
    // 0.5 H + 0.25 M + 0.25 S + 0.25 D이다(합 2로 나눔). 바탕의 가중은 1 − 0.75다.
    const Vec3 expected(1.0f, 13.25f, 0.0f);
    NFailAllocator failing(fixture.allocator);
    AnimationSlotScratch scratch(failing);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationSlotScratch fresh(failing);
        CurveSet curves(failing);
        failing.FailOnAttempt(attempt);
        const auto evaluated = fixture.EvaluateInto(playbacks, fresh, false, curves);
        failing.DisableFailure();
        if (evaluated) {
            break;
        }

        CHECK(evaluated.Error() == ErrorCode::OutOfMemory);
        REQUIRE(fixture.EvaluateInto(playbacks, fresh, false, curves));
        CHECK(curves.Size() == 3);
        CHECK(NearVector(fixture.out[Child].translation, expected));
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);

    REQUIRE(fixture.Evaluate(playbacks, scratch));
    const uint64 before = failing.Attempts();
    REQUIRE(fixture.Evaluate(playbacks, scratch) &&
            fixture.Evaluate({fixture.raise.Play(0.5f, 1.0f)}, scratch) &&
            fixture.Evaluate(playbacks, scratch));
    CHECK(failing.Attempts() == before);
    CHECK(NearVector(fixture.out[Child].translation, expected));
}

// 슬롯 안의 비율이다. 가중의 합이 1을 넘으면 나누고, 가산 재생은 바탕을 덮지 않는다.
TEST(AnimationSlot_Shares) {
    SystemAllocator allocator;
    AnimationCompositionData filled(allocator);
    AnimationCompositionTrack used(allocator);
    REQUIRE(AddSegment(used, 0.0f, 1.0f, 1.0, 1) && filled.tracks.TryPushBack(Move(used)) &&
            filled.tracks.TryPushBack(AnimationCompositionTrack(allocator)));
    AnimationCompositionData additive(allocator);
    AnimationCompositionTrack added(allocator);
    added.additiveType = AdditiveType::LocalSpace;
    REQUIRE(AddSegment(added, 0.0f, 1.0f, 1.0, 1) && additive.tracks.TryPushBack(Move(added)));
    const auto play = [](const AnimationCompositionData& data, uint32 track,
                         float weight) noexcept {
        AnimationSlotPlayback playback;
        playback.composition = &data;
        playback.track = track;
        playback.weight = weight;
        return playback;
    };

    CHECK(ComputeAnimationSlotWeights({}).source == 1.0f &&
          !ComputeAnimationSlotWeights({}).CoversSource());
    const AnimationSlotPlayback half[] = {play(filled, 0, 0.5f), play(filled, 1, 1.0f)};
    AnimationSlotWeights weights = ComputeAnimationSlotWeights(half);
    // 세그먼트가 없는 트랙은 슬롯을 쓰지 않는다.
    CHECK(!weights.CoversSource());
    CHECK(weights.source == 0.5f && weights.Of(half[0]) == 0.5f && weights.Of(half[1]) == 0.0f);
    const AnimationSlotPlayback over[] = {play(filled, 0, 1.0f), play(filled, 0, 0.6f)};
    weights = ComputeAnimationSlotWeights(over);
    CHECK(weights.CoversSource());
    CHECK(weights.source == 0.0f && Near(weights.Of(over[0]), 1.0f / 1.6f, Tolerance) &&
          Near(weights.Of(over[1]), 0.6f / 1.6f, Tolerance));
    const AnimationSlotPlayback mixed[] = {play(filled, 0, 0.25f), play(additive, 0, 0.5f)};
    weights = ComputeAnimationSlotWeights(mixed);
    CHECK(weights.source == 0.75f && weights.Of(mixed[0]) == 0.25f && weights.Of(mixed[1]) == 0.5f);
    // 가산만으로는 바탕을 덮지 않는다.
    const AnimationSlotPlayback onlyAdditive[] = {play(additive, 0, 1.0f)};
    CHECK(!ComputeAnimationSlotWeights(onlyAdditive).CoversSource());
}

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

// 바탕 S = (4, 0, 0), hold H = (0, 20, 0), move의 child M = (0, 10, 0)과 root (4, 0, 0)이다.
TEST(AnimationSlot_BlendProfile) {
    ProfileFixture fixture;
    REQUIRE(fixture.ready);
    // child는 절반의 시간에 끝난다. root는 재생 가중 그대로다.
    CHECK(fixture.ChildIs({fixture.In(fixture.move, "Fast", 0.25)}, Vec3(2.0f, 5.0f, 0.0f)));
    CHECK(fixture.RootIs(1.0f));
    CHECK(fixture.ChildIs({fixture.In(fixture.move, "Fast", 0.75)}, Vec3(0.0f, 10.0f, 0.0f)));
    CHECK(fixture.RootIs(3.0f));
    CHECK(fixture.ChildIs({fixture.In(fixture.move, "Half", 0.5)}, Vec3(3.0f, 2.5f, 0.0f)));
    CHECK(fixture.RootIs(2.0f));

    // 두 재생이 이어지면 앞의 것도 본마다 따로 내려간다. 합이 1이라 바탕은 없다.
    CHECK(fixture.ChildIs(
        {fixture.Out(fixture.hold, "Fast", 0.25), fixture.In(fixture.move, "Fast", 0.25)},
        Vec3(0.0f, 15.0f, 0.0f)));
    CHECK(fixture.RootIs(1.0f));

    // 프로필이 없는 재생과 섞는다: child는 H 0.25, M 0.5, S 0.25다.
    CHECK(fixture.ChildIs({fixture.hold.Play(0.5f, 0.25f), fixture.In(fixture.move, "Fast", 0.25)},
                          Vec3(1.0f, 10.0f, 0.0f)));
    // child의 합이 1.5라 나눈다. root의 합은 1이다.
    CHECK(fixture.ChildIs({fixture.hold.Play(0.5f, 0.5f), fixture.In(fixture.move, "Fast", 0.5)},
                          Vec3(0.0f, 40.0f / 3.0f, 0.0f)));
    CHECK(fixture.RootIs(2.0f));

    // 도중에 프로필 없이 정지했다: child는 앞 블렌드에서 온 0.5에서 0.25로, root는 0.25에서
    // 0.125로 간다.
    AnimationSlotPlayback stopped = fixture.In(fixture.move, "Fast", 0.25);
    AnimationCompositionBlendStep stop;
    stop.from = 0.25f;
    stop.to = 0.0f;
    stop.alpha = 0.5f;
    stop.easing = BlendEasing::Linear;
    stopped.blendSteps.PushBack(stop);
    stopped.weight = 0.125f;
    CHECK(fixture.ChildIs({stopped}, Vec3(3.0f, 2.5f, 0.0f)));
    CHECK(fixture.RootIs(0.5f));
    // root motion과 이벤트가 쓰는 재생 가중에는 프로필이 없다.
    CHECK(ComputeAnimationSlotWeights({&stopped, 1}).Of(stopped) == 0.125f);
}

// 바로 끝나는 본은 재생 가중이 0일 때도 바뀐다. 모든 가중이 0이면 바탕이다.
TEST(AnimationSlot_BlendProfileExtremes) {
    ProfileFixture fixture;
    REQUIRE(fixture.ready);
    const AnimationSlotPlayback starting = fixture.In(fixture.move, "Instant", 0.0);
    REQUIRE(starting.weight == 0.0f);
    CHECK(fixture.ChildIs({starting}, Vec3(4.0f, 0.0f, 0.0f)));
    CHECK(fixture.ChildIs({fixture.hold.Play(0.5f, 1.0f), starting}, Vec3(0.0f, 15.0f, 0.0f)));
    CHECK(fixture.RootIs(0.0f));
    CHECK(
        fixture.ChildIs({fixture.hold.Play(0.5f, 0.5f), starting}, Vec3(0.0f, 40.0f / 3.0f, 0.0f)));

    // 바탕이 없으면 가중이 거의 0인 본도 그 재생의 pose다.
    CHECK(fixture.ChildIs({fixture.In(fixture.hold, "Never", 1.0)}, Vec3(0.0f, 20.0f, 0.0f)));
    // 바탕이 있으면 바탕에 가깝다.
    CHECK(fixture.ChildIs({fixture.In(fixture.hold, "Never", 0.5)}, Vec3(4.0f, 0.0002f, 0.0f)));

    // 메시에 없는 프로필과 세그먼트가 없는 트랙의 프로필은 쓰지 않는다.
    CHECK(fixture.ChildIs({fixture.In(fixture.hold, "Missing", 0.25)}, Vec3(3.0f, 5.0f, 0.0f)));
    SlotComposition empty(fixture.allocator);
    REQUIRE(empty.data.tracks.TryPushBack(AnimationCompositionTrack(fixture.allocator)));
    CHECK(fixture.ChildIs({fixture.hold.Play(0.5f, 1.0f), fixture.raise.Play(0.5f, 1.0f),
                           fixture.In(empty, "Fast", 0.5)},
                          Vec3(2.0f, 11.5f, 0.0f)));
}

// 프로필을 쓰면 가산의 가중을 나누지 않고, 커브에는 프로필을 적용하지 않는다.
TEST(AnimationSlot_BlendProfileAdditiveAndCurves) {
    ProfileFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.ChildIs({fixture.hold.Play(0.5f, 1.0f), fixture.In(fixture.raise, "Half", 1.0)},
                          Vec3(0.0f, 21.5f, 0.0f)));
    // hold 2, 바탕 없음, raise 1
    CHECK(fixture.CurveIs("Glow", 3.0f) && fixture.CurveIs("Heat", 4.0f));
    // 프로필이 있는 쪽이 가산이 아니어도 같다.
    CHECK(fixture.ChildIs({fixture.In(fixture.hold, "Fast", 0.25), fixture.raise.Play(0.5f, 1.0f)},
                          Vec3(2.0f, 13.0f, 0.0f)));
    CHECK(fixture.CurveIs("Glow", 0.25f * 2.0f + 0.75f * 6.0f + 1.0f) &&
          fixture.CurveIs("Base", 0.75f));
    // 가산만 있으면 바탕에 더한다.
    CHECK(fixture.ChildIs({fixture.In(fixture.raise, "Fast", 0.25)}, Vec3(4.0f, 1.5f, 0.0f)));
    CHECK(fixture.CurveIs("Glow", 6.25f));
    // mesh 공간 가산도 같은 가중으로 더한다.
    fixture.raise.data.tracks[0].additiveType = AdditiveType::MeshSpaceRotation;
    EditClip(fixture.raise.data.clips[0]).additiveType = AdditiveType::MeshSpaceRotation;
    REQUIRE(fixture.Bind(fixture.raise));
    CHECK(fixture.ChildIs({fixture.In(fixture.raise, "Fast", 0.25)}, Vec3(4.0f, 1.5f, 0.0f)));
    // 커브의 합이 1을 넘으면 나눈다.
    CHECK(fixture.ChildIs({fixture.hold.Play(0.5f, 1.0f), fixture.In(fixture.move, "Fast", 0.5)},
                          Vec3(0.0f, 15.0f, 0.0f)));
    CHECK(fixture.CurveIs("Glow", 2.0f / 1.5f) &&
          (!fixture.outCurves.Contains(fixture.N("Base")) || fixture.CurveIs("Base", 0.0f)));
}

// 본별 블렌드도 필요한 본만 쓰고, 작업 버퍼를 다시 쓰면 할당하지 않고, 할당 실패를 돌려준다.
TEST(AnimationSlot_BlendProfileBuffers) {
    constexpr uint32 MaxAttempts = 200;
    ProfileFixture fixture;
    REQUIRE(fixture.ready);
    const std::initializer_list<AnimationSlotPlayback> playbacks = {
        fixture.hold.Play(0.5f, 0.25f), fixture.In(fixture.move, "Fast", 0.25),
        fixture.In(fixture.raise, "Half", 0.5)};
    // 0.25 H + 0.5 M + 0.25 S + 0.25 D이다.
    const Vec3 expected(1.0f, 10.75f, 0.0f);
    NFailAllocator failing(fixture.allocator);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationSlotScratch fresh(failing);
        CurveSet curves(failing);
        failing.FailOnAttempt(attempt);
        const auto evaluated = fixture.EvaluateInto(playbacks, fresh, false, curves);
        failing.DisableFailure();
        if (evaluated) {
            break;
        }

        CHECK(evaluated.Error() == ErrorCode::OutOfMemory);
        REQUIRE(fixture.EvaluateInto(playbacks, fresh, false, curves));
        CHECK(NearVector(fixture.out[Child].translation, expected));
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
    AnimationSlotScratch scratch(failing);
    REQUIRE(fixture.Evaluate(playbacks, scratch));
    const uint64 before = failing.Attempts();
    REQUIRE(fixture.Evaluate({fixture.In(fixture.raise, "Fast", 0.5)}, scratch) &&
            fixture.Evaluate(playbacks, scratch));
    CHECK(failing.Attempts() == before);
    CHECK(NearVector(fixture.out[Child].translation, expected));

    REQUIRE(fixture.Require({Root}));
    const Vec3 marker(-7.0f, -7.0f, -7.0f);
    fixture.out[Child].translation = marker;
    REQUIRE(fixture.Evaluate(playbacks, scratch));
    CHECK(fixture.out[Child].translation == marker && fixture.RootIs(1.0f));
}

} // namespace animation_slot_tests_file
} // namespace rocks::test
