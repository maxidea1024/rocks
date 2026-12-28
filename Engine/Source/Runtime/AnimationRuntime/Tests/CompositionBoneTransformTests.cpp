#include "CompositionClipTestSupport.h"

#include <Animation/ClipSource.h>
#include <Animation/Skeleton.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionBoneScratch.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionExtraction.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Move.h>
#include <Core/Text/NamePool.h>
#include <Mesh/SkeletalMesh/SkeletalMesh.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>

// 한 순간의 본 변환 시험이다(Docs/Design/AnimationComposition 8.7, 11.2절).
namespace rocks::test {
namespace composition_bone_transform_tests_file {

using composition_test::EditClip;
using composition_test::NewCompositionClip;

constexpr float Tolerance = 1.0e-3f;

// 본 번호다. 가상 본은 메시 본 뒤에 온다.
constexpr uint32 Root = 0;
constexpr uint32 Arm = 1;
constexpr uint32 Hand = 2;
constexpr uint32 Side = 3;
constexpr uint32 HandToSide = 4;

// 메시의 기준 pose: root (0, 0, 0) → arm (0, 0, 10) → hand (5, 0, 0), root → side (0, -8, 0).
// 스켈레톤의 arm은 (0, 0, 20)이고 이동은 메시의 것을 쓴다(BoneTranslationRetarget::Skeleton).
// 가상 본은 부모가 hand이고 side를 따라간다.
//
// 클립은 1초다. root가 (0, 0, 0)에서 (8, 0, 0)으로 가고 arm이 Z축으로 0도에서 90도까지 돈다.
// 타임라인은 이 클립을 두 번 이어 재생하는 2초다.
struct BoneFixture {
    explicit BoneFixture(AdditiveType additive = AdditiveType::None,
                         bool hasVirtualBone = true) noexcept
        : names(allocator), mesh(allocator), skeleton(allocator), bones(allocator), data(allocator),
          binding(allocator), scratch(allocator) {
        ready =
            names.Initialize(NamePoolConfig{}).IsOk() &&
            AddBone("root", NoParentBone, Vec3d::Zero(), Vec3d::Zero()) &&
            AddBone("arm", static_cast<int32>(Root), Vec3d(0.0, 0.0, 10.0),
                    Vec3d(0.0, 0.0, 20.0)) &&
            AddBone("hand", static_cast<int32>(Arm), Vec3d(5.0, 0.0, 0.0), Vec3d(5.0, 0.0, 0.0)) &&
            AddBone("side", static_cast<int32>(Root), Vec3d(0.0, -8.0, 0.0),
                    Vec3d(0.0, -8.0, 0.0)) &&
            (!hasVirtualBone || AddVirtualBone()) && BuildBones() && AddClip(additive) &&
            AddTrack(additive) && Bind();
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    bool AddBone(StringView text, int32 parent, const Vec3d& meshAt,
                 const Vec3d& skeletonAt) noexcept {
        const auto add = [&](BoneHierarchy& hierarchy, const Vec3d& at) noexcept {
            BoneInfo bone(allocator);
            bone.name = N(text);
            bone.parentIndex = parent;
            return hierarchy.bones.TryPushBack(Move(bone)) &&
                   hierarchy.referencePose.TryPushBack(
                       Transform(Quatd::Identity(), at, Vec3d::One()));
        };
        return add(mesh.bones, meshAt) && add(skeleton.bones, skeletonAt) &&
               skeleton.retargetModes
                   .TryPushBack(parent == NoParentBone ? BoneTranslationRetarget::Animation
                                                       : BoneTranslationRetarget::Skeleton)
                   .IsOk();
    }

    bool AddVirtualBone() noexcept {
        VirtualBone bone;
        bone.sourceBone = N("hand");
        bone.targetBone = N("side");
        bone.name = N("VB hand_side");
        return skeleton.virtualBones.TryPushBack(bone).IsOk();
    }

    bool BuildBones() noexcept {
        PoseSkeletonReport report(allocator);
        return BuildPoseSkeleton(mesh, skeleton, bones, report).IsOk();
    }

    bool AddClip(AdditiveType additive) noexcept {
        SharedAnimationClip clip = NewCompositionClip(allocator);
        if (!clip.data) {
            return false;
        }

        AnimationClipData& value = EditClip(clip);
        value.playLength = 1.0f;
        value.playback.sampleRate = FrameRate::TryCreate(1, 1).Value();
        value.playback.sampleCount = 2;
        value.additiveType = additive;
        value.additiveBasePose =
            additive == AdditiveType::None ? AdditiveBasePose::None : AdditiveBasePose::RefPose;
        const Quat quarter = Quat::FromUnitAxisAngle(Vec3::Up(), math::Pi<float> / 2.0f);
        return AddKeys(value, Root, {Vec3::Zero(), Vec3(8.0f, 0.0f, 0.0f)}, {Quat::Identity()}) &&
               AddKeys(value, Arm, {Vec3(0.0f, 0.0f, 20.0f)}, {Quat::Identity(), quarter}) &&
               value.skeletonReference.TryAppend(skeleton.bones.referencePose.View()) &&
               data.clips.TryPushBack(Move(clip));
    }

    bool AddKeys(AnimationClipData& clip, uint32 bone, std::initializer_list<Vec3> translations,
                 std::initializer_list<Quat> rotations) noexcept {
        ClipPlaybackTrack track(allocator);
        for (const Vec3& translation : translations) {
            if (!track.translation.TryPushBack(translation)) {
                return false;
            }
        }

        for (const Quat& rotation : rotations) {
            if (!track.rotation.TryPushBack(rotation)) {
                return false;
            }
        }

        return track.scale.TryPushBack(Vec3::One()) &&
               clip.playback.trackToBone.TryPushBack(static_cast<uint16>(bone)) &&
               clip.playback.tracks.TryPushBack(Move(track));
    }

    bool AddTrack(AdditiveType additive) noexcept {
        AnimationCompositionPlacedSegment segment;
        segment.loopCount = 2;
        segment.clipEndTime = 1.0f;
        segment.rate = 1.0;
        segment.length = 2.0;
        AnimationCompositionTrack track(allocator);
        track.additiveType = additive;
        track.length = segment.length;
        data.length = 2.0f;
        return track.segments.TryPushBack(segment) && data.tracks.TryPushBack(Move(track));
    }

    bool Bind() noexcept {
        Array<SharedAnimationClipWarning> warnings(allocator);
        return BuildAnimationCompositionBinding(bones, data, binding, warnings).IsOk();
    }

    Result<Transform3f> Extract(uint32 bone, float position, bool atSectionEnd,
                                AnimationCompositionBoneScratch& buffers) const noexcept {
        return ExtractAnimationCompositionBoneTransform(bones, data, binding, position,
                                                        atSectionEnd, bone, buffers);
    }

    // 본의 자리가 expected이고, turn이면 Z축으로 90도 돌아 있는지다.
    bool IsAt(uint32 bone, float position, bool atSectionEnd, const Vec3& expected,
              bool turned) noexcept {
        const auto found = Extract(bone, position, atSectionEnd, scratch);
        if (!found) {
            return false;
        }

        const Vec3 at = found.Value().translation;
        const Vec3 forward = found.Value().rotation.RotateVector(Vec3::Forward());
        const Vec3 wanted = turned ? Vec3(0.0f, 1.0f, 0.0f) : Vec3::Forward();
        return IsNear(at, expected) && IsNear(forward, wanted);
    }

    static bool IsNear(const Vec3& value, const Vec3& expected) noexcept {
        return Near(value.x, expected.x, Tolerance) && Near(value.y, expected.y, Tolerance) &&
               Near(value.z, expected.z, Tolerance);
    }

    SystemAllocator allocator;
    NamePool names;
    SkeletalMesh mesh;
    Skeleton skeleton;
    PoseSkeleton bones;
    AnimationCompositionData data;
    AnimationCompositionBinding binding;
    AnimationCompositionBoneScratch scratch;
    bool ready = false;
};

const Vec3 HandAtStart(5.0f, 0.0f, 10.0f);
const Vec3 HandAtEnd(8.0f, 5.0f, 10.0f);

// 처음과 끝, 두 반복이 만나는 시간의 두 쪽, 타임라인 밖이다. 이동은 메시의 것이라 높이가 10이다.
TEST(CompositionBoneTransform_Positions) {
    BoneFixture fixture;
    REQUIRE(fixture.ready);
    CHECK(fixture.IsAt(Hand, 0.0f, false, HandAtStart, false));
    CHECK(fixture.IsAt(Hand, 0.0f, true, HandAtStart, false));
    CHECK(fixture.IsAt(Hand, 1.0f, false, HandAtStart, false));
    CHECK(fixture.IsAt(Hand, 1.0f, true, HandAtEnd, true));
    CHECK(fixture.IsAt(Hand, 2.0f, false, HandAtEnd, true));
    CHECK(fixture.IsAt(Hand, 2.0f, true, HandAtEnd, true));
    CHECK(fixture.IsAt(Hand, -1.0f, false, HandAtStart, false));
    CHECK(fixture.IsAt(Hand, 9.0f, false, HandAtEnd, true));

    // 중간에서는 45도다.
    const float half = 5.0f * math::Sqrt(0.5f);
    const auto middle = fixture.Extract(Hand, 0.5f, false, fixture.scratch);
    REQUIRE(middle);
    CHECK(BoneFixture::IsNear(middle.Value().translation, Vec3(4.0f + half, half, 10.0f)));

    // 조상과 가지가 다른 본이다.
    CHECK(fixture.IsAt(Root, 1.0f, true, Vec3(8.0f, 0.0f, 0.0f), false));
    CHECK(fixture.IsAt(Arm, 1.0f, true, Vec3(8.0f, 0.0f, 10.0f), true));
    CHECK(fixture.IsAt(Side, 1.0f, true, Vec3(8.0f, -8.0f, 0.0f), false));
}

// 가상 본은 hand 아래에 있지만 side의 자리와 방향을 갖는다.
TEST(CompositionBoneTransform_VirtualBone) {
    BoneFixture fixture;
    REQUIRE(fixture.ready && fixture.bones.BoneCount() == HandToSide + 1);
    CHECK(fixture.IsAt(HandToSide, 0.0f, false, Vec3(0.0f, -8.0f, 0.0f), false));
    CHECK(fixture.IsAt(HandToSide, 1.0f, true, Vec3(8.0f, -8.0f, 0.0f), false));
}

// 가산 클립은 차이값이 아니라 기준 자세에 얹은 자세를 준다.
TEST(CompositionBoneTransform_Additive) {
    for (const AdditiveType type : {AdditiveType::LocalSpace, AdditiveType::MeshSpaceRotation}) {
        BoneFixture fixture(type);
        REQUIRE(fixture.ready);
        CHECK(fixture.IsAt(Hand, 0.0f, false, HandAtStart, false));
        CHECK(fixture.IsAt(Hand, 1.0f, true, HandAtEnd, true));
        CHECK(fixture.IsAt(Side, 1.0f, true, Vec3(8.0f, -8.0f, 0.0f), false));
        // 메시와 스켈레톤의 비율이 달라도 가상 본은 side에 있다.
        CHECK(fixture.IsAt(HandToSide, 0.0f, false, Vec3(0.0f, -8.0f, 0.0f), false));
        CHECK(fixture.IsAt(HandToSide, 1.0f, true, Vec3(8.0f, -8.0f, 0.0f), false));
    }
}

// 다른 클립 둘이 만나는 시간이다. 구간의 끝이 경계를 반올림만큼 넘어도 앞 클립의 끝이다.
TEST(CompositionBoneTransform_TwoSegments) {
    constexpr float JustAfter = 1.0000001f;
    static_assert(JustAfter > 1.0f);
    BoneFixture fixture;
    REQUIRE(fixture.ready && fixture.AddClip(AdditiveType::None));
    Array<Vec3>& root = EditClip(fixture.data.clips[1]).playback.tracks[Root].translation;
    root.Clear();
    REQUIRE(root.TryPushBack(Vec3(100.0f, 0.0f, 0.0f)));
    Array<AnimationCompositionPlacedSegment>& segments = fixture.data.tracks[0].segments;
    segments[0].loopCount = 1;
    segments[0].length = 1.0;
    AnimationCompositionPlacedSegment second = segments[0];
    second.clip = 1;
    second.start = 1.0;
    REQUIRE(segments.TryPushBack(second) && fixture.Bind());
    const Vec3 secondStart(105.0f, 0.0f, 10.0f);
    CHECK(fixture.IsAt(Hand, 1.0f, true, HandAtEnd, true));
    CHECK(fixture.IsAt(Hand, JustAfter, true, HandAtEnd, true));
    CHECK(fixture.IsAt(Hand, 1.0f, false, secondStart, false));
    CHECK(fixture.IsAt(Hand, JustAfter, false, secondStart, false));
    CHECK(fixture.IsAt(Hand, 2.0f, true, Vec3(100.0f, 5.0f, 10.0f), true));
}

// 거꾸로 재생하는 세그먼트는 클립의 끝에서 시작해 처음에서 끝난다.
TEST(CompositionBoneTransform_ReversedSegment) {
    BoneFixture fixture;
    REQUIRE(fixture.ready);
    fixture.data.tracks[0].segments[0].rate = -1.0;
    CHECK(fixture.IsAt(Hand, 0.0f, false, HandAtEnd, true));
    CHECK(fixture.IsAt(Hand, 1.0f, true, HandAtStart, false));
    CHECK(fixture.IsAt(Hand, 1.0f, false, HandAtEnd, true));
    CHECK(fixture.IsAt(Hand, 2.0f, true, HandAtStart, false));
}

// 이동을 스켈레톤이 정한 방식으로 옮긴다: 클립의 값 그대로, 또는 메시와 스켈레톤의 길이 비(10 ÷
// 20)를 곱한 값이다.
TEST(CompositionBoneTransform_Retarget) {
    struct Case {
        BoneTranslationRetarget mode;
        float height;
    };
    for (const Case& tested : {Case{BoneTranslationRetarget::Animation, 30.0f},
                               Case{BoneTranslationRetarget::AnimationScaled, 15.0f}}) {
        BoneFixture fixture;
        REQUIRE(fixture.ready);
        fixture.skeleton.retargetModes[Arm] = tested.mode;
        EditClip(fixture.data.clips[0]).playback.tracks[Arm].translation[0] =
            Vec3(0.0f, 0.0f, 30.0f);
        REQUIRE(fixture.BuildBones() && fixture.Bind());
        CHECK(fixture.IsAt(Hand, 0.0f, false, Vec3(5.0f, 0.0f, tested.height), false));
        CHECK(fixture.IsAt(Hand, 1.0f, true, Vec3(8.0f, 5.0f, tested.height), true));
    }
}

// root motion을 켠 것만으로는 root를 고정하지 않는다. forceRootLock은 따른다.
TEST(CompositionBoneTransform_RootLock) {
    BoneFixture fixture;
    REQUIRE(fixture.ready);
    RootMotionSettings& settings = EditClip(fixture.data.clips[0]).rootMotion;
    settings.enable = true;
    CHECK(fixture.IsAt(Hand, 1.0f, true, HandAtEnd, true));
    settings.forceRootLock = true;
    CHECK(fixture.IsAt(Hand, 1.0f, true, Vec3(0.0f, 5.0f, 10.0f), true));
}

// 첫 트랙이 비어 있거나 트랙이 없으면 메시의 기준 자세다. 두 번째 트랙은 보지 않는다.
TEST(CompositionBoneTransform_EmptyTrack) {
    BoneFixture fixture;
    REQUIRE(fixture.ready);
    AnimationCompositionTrack empty(fixture.allocator);
    REQUIRE(fixture.data.tracks.TryInsert(Move(empty), 0));
    CHECK(fixture.IsAt(Hand, 1.0f, true, HandAtStart, false));
    CHECK(fixture.IsAt(HandToSide, 1.0f, true, Vec3(0.0f, -8.0f, 0.0f), false));
    fixture.data.tracks.Clear();
    CHECK(fixture.IsAt(Hand, 1.0f, true, HandAtStart, false));
}

TEST(CompositionBoneTransform_InvalidArguments) {
    BoneFixture fixture;
    REQUIRE(fixture.ready);
    const auto isRefused = [&](uint32 bone, float position) noexcept {
        const auto found = fixture.Extract(bone, position, false, fixture.scratch);
        return !found && found.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(isRefused(fixture.bones.BoneCount(), 0.0f));
    CHECK(isRefused(NumericLimits<uint32>::Max(), 0.0f));
    CHECK(isRefused(Hand, platform::PlatformMath::QuietNaN<float>()));
    CHECK(isRefused(Hand, platform::PlatformMath::Infinity<float>()));

    // 비어 있는 트랙이어도 인자는 검사한다.
    fixture.data.tracks.Clear();
    CHECK(isRefused(fixture.bones.BoneCount(), 0.0f));
    CHECK(isRefused(Hand, -platform::PlatformMath::Infinity<float>()));
}

// 작업 버퍼 하나를 본과 메시와 컴포지션을 바꿔 가며 써도 결과가 같다.
TEST(CompositionBoneTransform_ScratchReuse) {
    BoneFixture fixture;
    BoneFixture smaller(AdditiveType::None, false);
    BoneFixture additive(AdditiveType::LocalSpace);
    REQUIRE(fixture.ready && smaller.ready && additive.ready);
    REQUIRE(smaller.bones.BoneCount() < fixture.bones.BoneCount());
    AnimationCompositionBoneScratch scratch(fixture.allocator);
    const auto isHandAtEnd = [&](const BoneFixture& from) noexcept {
        const auto found = from.Extract(Hand, 1.0f, true, scratch);
        return found && BoneFixture::IsNear(found.Value().translation, HandAtEnd);
    };
    const auto side = fixture.Extract(HandToSide, 1.0f, true, scratch);
    CHECK(side && BoneFixture::IsNear(side.Value().translation, Vec3(8.0f, -8.0f, 0.0f)));
    CHECK(isHandAtEnd(fixture) && isHandAtEnd(smaller) && isHandAtEnd(additive));
    CHECK(isHandAtEnd(smaller) && isHandAtEnd(fixture));
}

// 어느 할당이 실패해도 오류를 돌려주고, 같은 버퍼로 다시 부르면 맞는 결과가 나온다. 버퍼를 다시
// 쓰면 할당이 준다.
TEST(CompositionBoneTransform_Allocation) {
    constexpr uint32 MaxAttempts = 100;
    BoneFixture fixture(AdditiveType::LocalSpace);
    REQUIRE(fixture.ready);
    NFailAllocator failing(fixture.allocator);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationCompositionBoneScratch scratch(failing);
        failing.FailOnAttempt(attempt);
        const auto first = fixture.Extract(Hand, 1.0f, true, scratch);
        failing.DisableFailure();
        if (first) {
            break;
        }

        CHECK(first.Error() == ErrorCode::OutOfMemory);
        const auto again = fixture.Extract(Hand, 1.0f, true, scratch);
        CHECK(again && BoneFixture::IsNear(again.Value().translation, HandAtEnd));
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);

    AnimationCompositionBoneScratch scratch(failing);
    const uint64 begin = failing.Attempts();
    REQUIRE(fixture.Extract(Hand, 1.0f, true, scratch));
    const uint64 first = failing.Attempts() - begin;
    REQUIRE(fixture.Extract(Hand, 0.0f, false, scratch));
    const uint64 second = failing.Attempts() - begin - first;
    // 자세 버퍼 넷은 다시 잡지 않는다.
    constexpr uint64 PoseBuffers = 4;
    CHECK(second + PoseBuffers <= first);

    // 기준 자세만 돌려줄 때는 할당하지 않는다.
    fixture.data.tracks.Clear();
    const uint64 before = failing.Attempts();
    REQUIRE(fixture.Extract(Hand, 0.0f, false, scratch));
    CHECK(failing.Attempts() == before);
}

} // namespace composition_bone_transform_tests_file
} // namespace rocks::test
