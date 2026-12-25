#include "CompositionClipTestSupport.h"
#include "CompositionDataTestSupport.h"

#include <AnimationRuntime/Composition/AnimationCompositionClipPosition.h>
#include <AnimationRuntime/Composition/AnimationSlotClipData.h>
#include <Core/Math/MathUtility.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Text/NamePool.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>
#include <math.h>

#include <Base/InitializerList.h>

// 클립 하나를 슬롯에 재생하는 자료의 시험이다(Docs/Design/AnimationComposition 6.10, 11.2절).
// 시간은 이진 소수라 정확히 비교한다.
namespace rocks::test {
namespace slot_clip_data_tests_file {

using namespace composition_data_fixture;

// 손으로 만든 클립의 길이(초)다.
constexpr float ClipLength = 2.0f;

// 클립 하나와 슬롯 둘(Body 그룹의 Arms, Face 그룹의 Mouth)이 있는 자료다.
struct BuildFixture {
    BuildFixture() noexcept : names(allocator), clip(allocator), out(allocator) {
        ready = names.Initialize(NamePoolConfig{}).IsOk();
        AnimationCompositionClip played = NewCompositionClip(allocator);
        ready = ready && played.data;
        if (!ready) {
            return;
        }

        EditClip(played).playLength = ClipLength;
        clip.section = N("Default");
        settings.slot = N("Arms");
        ready = clip.clips.TryPushBack(played) && clip.slots.TryPushBack({N("Arms"), N("Body")}) &&
                clip.slots.TryPushBack({N("Mouth"), N("Face")});
    }

    Name N(StringView text) noexcept {
        auto name = names.TryIntern(text);
        return name ? name.Value() : Name{};
    }

    AnimationClipData& Clip() noexcept {
        return EditClip(clip.clips[0]);
    }

    ErrorCode Build() noexcept {
        const auto built = BuildAnimationSlotClipComposition(clip, settings, out);
        return built ? ErrorCode::None : built.Error();
    }

    bool BuildLoops(float loopCount) noexcept {
        settings.loopCount = loopCount;
        return Build() == ErrorCode::None;
    }

    // 세그먼트 하나가 클립의 [start, end]를 loops번 쓰고 타임라인의 at에서 시작하는지다.
    bool IsSegment(usize index, float start, float end, uint32 loops, double at) const noexcept {
        const Array<AnimationCompositionPlacedSegment>& segments = out.tracks[0].segments;
        return index < segments.Size() && segments[index].clip == 0 &&
               segments[index].clipStartTime == start && segments[index].clipEndTime == end &&
               segments[index].loopCount == loops && segments[index].start == at;
    }

    // 타임라인 position에서 쓰는 클립 시간이다.
    double ClipTime(float position) const noexcept {
        const auto found = FindAnimationCompositionClip(out.tracks[0], position, false);
        return found ? found->seconds : -1.0;
    }

    SystemAllocator allocator;
    NamePool names;
    AnimationSlotClipData clip;
    AnimationSlotClipSettings settings;
    AnimationCompositionData out;
    bool ready = false;
};

ObjectHandle LoadedClip(const DataFixture& fixture, uint32 clip) noexcept {
    return fixture.loaded->clips.View()[clip];
}

Result<void> ReadClip(ObjectRegistry& registry, ObjectHandle clip, AnimationSlotClipData& out,
                      AnimationCompositionDiagnostic* failure = nullptr) noexcept {
    return ReadAnimationSlotClipData(registry, registry.OwnerAccess(), clip, out, failure);
}

// 클립, 가산 기준 클립, 스켈레톤의 모든 슬롯을 읽는다.
TEST(SlotClipData_Read) {
    DataFixture fixture;
    REQUIRE(fixture.ready && fixture.MakeClipsAdditive() && fixture.Load());
    AnimationSlotClipData data(fixture.env.allocator);
    REQUIRE(ReadClip(*fixture.env.target, LoadedClip(fixture, Swing), data));
    CHECK(data.skeleton == asset_test::FixedId(SkeletonPackageId));
    CHECK(data.section == fixture.scene.N("Default"));
    REQUIRE(data.clips.Size() == 2);
    CHECK(HasMarker(data.clips[0], 1.0f) && data.clips[0].baseClip == 1);
    CHECK(HasMarker(data.clips[1], 3.0f) && data.clips[1].baseClip == AnimationCompositionNoClip);

    CHECK(data.slots.Size() == 3);
    AnimationSlotClipSettings settings;
    settings.slot = fixture.scene.N("DefaultSlot");
    AnimationCompositionData composition(fixture.env.allocator);
    REQUIRE(BuildAnimationSlotClipComposition(data, settings, composition));
    CHECK(composition.slotGroup == fixture.scene.N("DefaultGroup"));
    // 가산 종류는 클립의 것이다.
    CHECK(composition.tracks[0].additiveType == AdditiveType::LocalSpace);
    settings.slot = fixture.scene.N("Mouth");
    REQUIRE(BuildAnimationSlotClipComposition(data, settings, composition));
    CHECK(composition.slotGroup == fixture.scene.N("Face"));

    // 스켈레톤에 적혀 있지 않아도 DefaultSlot은 DefaultGroup에 있다.
    DataFixture implicit;
    REQUIRE(implicit.ready);
    implicit.scene.SkeletonValue()->slotGroups.Clear();
    REQUIRE(implicit.Load());
    AnimationSlotClipData bare(implicit.env.allocator);
    REQUIRE(ReadClip(*implicit.env.target, LoadedClip(implicit, Swing), bare));
    REQUIRE(bare.slots.Size() == 1);
    CHECK(bare.slots[0].slot == implicit.scene.N("DefaultSlot") &&
          bare.slots[0].group == implicit.scene.N("DefaultGroup"));
}

// 읽지 못하면 이유를 알리고 out은 그대로다.
TEST(SlotClipData_ReadFailures) {
    using Issue = AnimationCompositionIssue;
    DataFixture fixture;
    REQUIRE(fixture.ready);
    ObjectRegistry& source = *fixture.env.source;
    const ObjectHandle swing = fixture.scene.swing.object;
    AnimationClip& clip = *fixture.scene.Clip(fixture.scene.swing);
    AnimationSlotClipData data(fixture.env.allocator);
    data.section = fixture.scene.N("Kept");
    const auto issueOf = [&](ObjectHandle target, ErrorCode expected) noexcept {
        AnimationCompositionDiagnostic failure;
        const auto read = ReadClip(source, target, data, &failure);
        CHECK(!read && read.Error() == failure.error);
        CHECK(expected == ErrorCode::None || failure.error == expected);
        return failure.issue;
    };
    CHECK(issueOf({}, ErrorCode::None) == Issue::MissingClip);
    CHECK(issueOf(fixture.scene.skeleton.object, ErrorCode::TypeMismatch) == Issue::MissingClip);

    clip.rateScale = 0.0f;
    CHECK(issueOf(swing, ErrorCode::InvalidArgument) == Issue::SegmentRate);
    clip.rateScale = NAN;
    CHECK(issueOf(swing, ErrorCode::InvalidArgument) == Issue::SegmentRate);
    clip.rateScale = 1.0f;
    // 표본 하나는 길이가 0이다.
    const uint32 samples = clip.playback.sampleCount;
    clip.playback.sampleCount = 1;
    CHECK(issueOf(swing, ErrorCode::InvalidArgument) == Issue::Length);
    clip.playback.sampleCount = samples;

    // 기준 클립의 스켈레톤이 다르다.
    REQUIRE(fixture.scene.MakeAdditive(fixture.scene.swing, AdditiveBasePose::Scaled,
                                       fixture.base.object));
    REQUIRE(fixture.scene.SetSkeleton(fixture.base.object, fixture.scene.Clip(fixture.base), {}));
    CHECK(issueOf(swing, ErrorCode::InvalidArgument) == Issue::BaseClip);

    // 스켈레톤이 없다.
    REQUIRE(fixture.scene.SetSkeleton(swing, &clip, {}));
    CHECK(issueOf(swing, ErrorCode::InvalidArgument) == Issue::MissingSkeleton);

    // 쿠킹 데이터가 없는 클립이다(에디터 패키지).
    AnimationCompositionDiagnostic uncooked;
    fixture.scene.Clip(fixture.scene.recover)->playback.sampleCount = 0;
    CHECK(!ReadClip(source, fixture.scene.recover.object, data, &uncooked));
    CHECK(uncooked.issue == Issue::ClipPlayback && uncooked.clipIssue == ClipIssue::NoSamples);
    CHECK(data.section == fixture.scene.N("Kept") && data.clips.IsEmpty());
}

// 반복은 정수 부분과 나머지로 나뉜다. 나머지가 없으면 세그먼트가 하나다.
TEST(SlotClipData_Loops) {
    BuildFixture fixture;
    REQUIRE(fixture.ready && fixture.BuildLoops(1.0f));
    REQUIRE(fixture.out.tracks.Size() == 1);
    CHECK(fixture.out.tracks[0].slot == fixture.N("Arms"));
    CHECK(fixture.out.tracks[0].segments.Size() == 1 && fixture.out.length == 2.0f);
    CHECK(fixture.IsSegment(0, 0.0f, 2.0f, 1, 0.0));

    REQUIRE(fixture.BuildLoops(3.0f));
    CHECK(fixture.out.tracks[0].segments.Size() == 1 && fixture.out.length == 6.0f);
    CHECK(fixture.IsSegment(0, 0.0f, 2.0f, 3, 0.0));

    REQUIRE(fixture.BuildLoops(2.25f));
    CHECK(fixture.out.tracks[0].segments.Size() == 2 && fixture.out.length == 4.5f);
    CHECK(fixture.IsSegment(0, 0.0f, 2.0f, 2, 0.0) && fixture.IsSegment(1, 0.0f, 0.5f, 1, 4.0));
    CHECK(fixture.ClipTime(1.5f) == 1.5 && fixture.ClipTime(3.5f) == 1.5 &&
          fixture.ClipTime(4.25f) == 0.25);

    REQUIRE(fixture.BuildLoops(0.25f));
    CHECK(fixture.out.tracks[0].segments.Size() == 1 && fixture.out.length == 0.5f);
    CHECK(fixture.IsSegment(0, 0.0f, 0.5f, 1, 0.0));

    // 클립 배율은 타임라인의 길이를 바꾼다.
    fixture.Clip().rateScale = 2.0f;
    REQUIRE(fixture.BuildLoops(1.5f));
    CHECK(fixture.out.length == 1.5f && fixture.ClipTime(0.5f) == 1.0 &&
          fixture.ClipTime(1.25f) == 0.5);
}

// 거꾸로 움직이는 클립의 나머지는 끝에서부터 이어진다(9장).
TEST(SlotClipData_ReversedClipLoops) {
    BuildFixture fixture;
    REQUIRE(fixture.ready);
    fixture.Clip().rateScale = -1.0f;
    REQUIRE(fixture.BuildLoops(1.25f));
    CHECK(fixture.out.length == 2.5f);
    CHECK(fixture.IsSegment(0, 0.0f, 2.0f, 1, 0.0) && fixture.IsSegment(1, 1.5f, 2.0f, 1, 2.0));
    CHECK(fixture.ClipTime(0.5f) == 1.5 && fixture.ClipTime(2.25f) == 1.75);

    REQUIRE(fixture.BuildLoops(0.25f));
    CHECK(fixture.IsSegment(0, 1.5f, 2.0f, 1, 0.0) && fixture.ClipTime(0.25f) == 1.75);
}

// 섹션, 블렌드, root motion을 채우고 클립 데이터는 함께 쥔다.
TEST(SlotClipData_Contents) {
    BuildFixture fixture;
    REQUIRE(fixture.ready);
    fixture.Clip().rootMotion.enable = true;
    fixture.clip.skeleton = asset_test::FixedId(SkeletonPackageId);
    fixture.settings.slot = fixture.N("Mouth");
    fixture.settings.blendIn.time = 0.5f;
    fixture.settings.blendIn.easing = BlendEasing::Linear;
    fixture.settings.blendIn.mode = CompositionBlendMode::Inertial;
    auto curve = SharedPtr<TangentCurve>::TryMake(fixture.allocator, fixture.allocator);
    REQUIRE(curve && curve.Value()->TryAddKey(0.0f, 0.0f) && curve.Value()->TryAddKey(1.0f, 1.0f));
    fixture.settings.blendOut.time = 0.125f;
    fixture.settings.blendOut.easing = BlendEasing::Custom;
    fixture.settings.blendOut.customCurve = curve.Value();
    fixture.settings.blendOutTriggerTime = 0.75f;
    REQUIRE(fixture.Build() == ErrorCode::None);

    const AnimationCompositionData& out = fixture.out;
    CHECK(out.skeleton == fixture.clip.skeleton && out.slotGroup == fixture.N("Face"));
    REQUIRE(out.sections.Size() == 1);
    CHECK(out.sections[0].name == fixture.N("Default") && out.sections[0].startTime == 0.0f &&
          out.sections[0].nextSection.IsNone());
    CHECK(out.blendIn.time == 0.5f && out.blendIn.easing == BlendEasing::Linear &&
          out.blendIn.customCurve.Keys().IsEmpty());
    CHECK(out.blendIn.mode == CompositionBlendMode::Inertial &&
          out.blendOut.mode == CompositionBlendMode::Standard);
    CHECK(out.blendOut.time == 0.125f && out.blendOut.easing == BlendEasing::Custom &&
          out.blendOut.customCurve.Keys().Size() == 2);
    CHECK(out.blendOutTriggerTime == 0.75f && out.autoBlendOut && out.hasRootMotion &&
          out.rateScale == 1.0f);
    CHECK(out.events.IsEmpty() && out.curves.IsEmpty());
    REQUIRE(out.clips.Size() == 1);
    CHECK(out.clips[0].data == fixture.clip.clips[0].data);
}

TEST(SlotClipData_InvalidSettings) {
    BuildFixture fixture;
    REQUIRE(fixture.ready);
    fixture.out.length = 7.0f;
    CHECK(IsValidAnimationSlotClipSettings(fixture.settings));
    const AnimationSlotClipSettings valid = fixture.settings;
    const auto rejects = [&](auto&& change) noexcept {
        fixture.settings = valid;
        change(fixture.settings);
        return !IsValidAnimationSlotClipSettings(fixture.settings) &&
               fixture.Build() == ErrorCode::InvalidArgument;
    };
    // 2^32다.
    constexpr float TooManyLoops = 4294967296.0f;
    for (const float loops : {0.0f, -1.0f, NAN, INFINITY, TooManyLoops}) {
        CHECK(rejects([&](AnimationSlotClipSettings& s) noexcept { s.loopCount = loops; }));
    }

    CHECK(rejects([](AnimationSlotClipSettings& s) noexcept { s.slot = {}; }));
    CHECK(rejects([](AnimationSlotClipSettings& s) noexcept { s.blendIn.time = -1.0f; }));
    CHECK(rejects([](AnimationSlotClipSettings& s) noexcept { s.blendOut.time = NAN; }));
    CHECK(rejects([](AnimationSlotClipSettings& s) noexcept { s.blendOutTriggerTime = INFINITY; }));
    CHECK(rejects(
        [](AnimationSlotClipSettings& s) noexcept { s.blendOut.easing = BlendEasing::Custom; }));

    // 값은 맞지만 클립을 읽어야 아는 오류다.
    fixture.settings = valid;
    fixture.settings.slot = fixture.N("Unknown");
    CHECK(IsValidAnimationSlotClipSettings(fixture.settings) &&
          fixture.Build() == ErrorCode::NotFound);
    fixture.settings = valid;
    fixture.settings.loopCount = 4000000000.0f;
    fixture.Clip().rateScale = 1.0e-37f;
    CHECK(fixture.Build() == ErrorCode::InvalidArgument);
    // 나머지가 float로 나타낼 수 없을 만큼 짧으면 재생할 것이 없다.
    fixture.Clip().rateScale = -1.0f;
    fixture.settings.loopCount = 1.0e-20f;
    CHECK(fixture.Build() == ErrorCode::InvalidArgument);
    CHECK(fixture.out.length == 7.0f && fixture.out.clips.IsEmpty());
}

TEST(SlotClipData_AllocationFailures) {
    constexpr uint32 MaxAttempts = 1000;
    DataFixture fixture;
    REQUIRE(fixture.ready && fixture.MakeClipsAdditive() && fixture.Load());
    NFailAllocator failing(fixture.env.allocator);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationSlotClipData data(failing);
        AnimationCompositionDiagnostic failure;
        failing.FailOnAttempt(attempt);
        const auto read = ReadClip(*fixture.env.target, LoadedClip(fixture, Swing), data, &failure);
        failing.DisableFailure();
        if (read) {
            CHECK(data.clips.Size() == 2);
            break;
        }

        CHECK(read.Error() == ErrorCode::OutOfMemory && failure.error == ErrorCode::OutOfMemory);
        CHECK(failure.issue == AnimationCompositionIssue::None && data.clips.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);

    BuildFixture build;
    REQUIRE(build.ready);
    build.settings.loopCount = 1.5f;
    NFailAllocator buildFailing(build.allocator);
    failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationCompositionData out(buildFailing);
        buildFailing.FailOnAttempt(attempt);
        const auto built = BuildAnimationSlotClipComposition(build.clip, build.settings, out);
        buildFailing.DisableFailure();
        if (built) {
            CHECK(out.length == 3.0f);
            break;
        }

        CHECK(built.Error() == ErrorCode::OutOfMemory && out.clips.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

} // namespace slot_clip_data_tests_file
} // namespace rocks::test
