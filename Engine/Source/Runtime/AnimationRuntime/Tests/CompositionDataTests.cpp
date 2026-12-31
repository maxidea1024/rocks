#include "CompositionDataTestSupport.h"

#include <AnimationRuntime/AdditiveEvaluation.h>
#include <AnimationRuntime/Composition/AnimationCompositionBinding.h>
#include <AnimationRuntime/Composition/AnimationCompositionData.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimeline.h>
#include <AnimationRuntime/PoseSkeleton.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Math/MathUtility.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

#include <Base/InitializerList.h>

// ACM2b 시험이다(Docs/Design/AnimationComposition 4.5, 11.2절): 쿠킹 패키지에서 재생 자료 만들기,
// 가산 기준 클립, 메시 연결.
namespace rocks::test {
namespace composition_data_tests_file {

using namespace composition_data_fixture;

TEST(CompositionData_Read) {
    DataFixture fixture;
    REQUIRE(fixture.ready);
    fixture.scene.Value()->blendIn.boneProfile = fixture.scene.N("FastHead");
    fixture.scene.Value()->blendOut.boneProfile = fixture.scene.N("SoftSpine");
    fixture.scene.Value()->blendOut.mode = CompositionBlendMode::Inertial;
    fixture.scene.Value()->timeStretchCurve = fixture.scene.N("heat");
    REQUIRE(fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    AnimationCompositionDiagnostic failure;
    REQUIRE(fixture.Read(data, &failure));

    CHECK(data.skeleton == asset_test::FixedId(SkeletonPackageId));
    CHECK(data.slotGroup == fixture.scene.N("DefaultGroup"));
    REQUIRE(data.clips.Size() == 2);
    CHECK(HasMarker(data.clips[Swing], 1.0f) && HasMarker(data.clips[Recover], 2.0f));
    CHECK(data.clips[Swing].data->playLength == 1.0f &&
          data.clips[Recover].data->playLength == 0.5f);
    CHECK(data.clips[Recover].data->rateScale == 2.0f);
    CHECK(data.clips[Swing].data->skeleton == data.skeleton);
    CHECK(data.clips[Swing].baseClip == NoSharedAnimationClip);

    REQUIRE(data.tracks.Size() == 2);
    const AnimationCompositionTrack& first = data.tracks[0];
    const AnimationCompositionTrack& second = data.tracks[1];
    CHECK(first.slot == fixture.scene.N("DefaultSlot") && first.length == 1.5);
    REQUIRE(first.segments.Size() == 2);
    CHECK(SameSegment(first.segments[0], Swing, 1.0, 1, 0.0, 1.0));
    // 클립 배율 2 × 재생 배율 −1이다.
    CHECK(SameSegment(first.segments[1], Recover, -2.0, 2, 1.0, 0.5));
    CHECK(second.slot == fixture.scene.N("UpperBody") && second.length == 1.0);
    REQUIRE(second.segments.Size() == 1);
    CHECK(SameSegment(second.segments[0], Swing, 0.5, 1, 0.0, 1.0));
    CHECK(second.segments[0].clipStartTime == 0.25f && second.segments[0].clipEndTime == 0.75f);
    CHECK(data.length == CompositionLength && !data.hasRootMotion);

    REQUIRE(data.sections.Size() == 3 && data.events.Size() == 2 && data.curves.Size() == 2);
    CHECK(data.sections[1].name == fixture.scene.N("Loop") && data.sections[1].startTime == 0.5f);
    CHECK(data.events[0].immediate && data.events[1].duration == 0.5f);
    CHECK(SameCurve(data.curves[0], fixture.loaded->curves[0]) &&
          SameCurve(data.curves[1], fixture.loaded->curves[1]));
    CHECK(data.blendIn.time == 0.125f && data.blendIn.easing == BlendEasing::Linear);
    CHECK(data.blendIn.customCurve.Keys().IsEmpty());
    CHECK(data.blendOut.time == 0.5f && data.blendOut.easing == BlendEasing::Custom);
    CHECK(data.blendOut.customCurve.Keys().Size() == 2 &&
          data.blendOut.customCurve.Evaluate(1.0f) == 1.0f);
    CHECK(data.blendIn.boneProfile == fixture.scene.N("FastHead") &&
          data.blendOut.boneProfile == fixture.scene.N("SoftSpine"));
    CHECK(data.blendIn.mode == CompositionBlendMode::Standard &&
          data.blendOut.mode == CompositionBlendMode::Inertial);
    CHECK(data.blendOutTriggerTime == 0.75f && !data.autoBlendOut && data.rateScale == 1.5f);
    // Heat는 0초의 1에서 1초의 2까지 곧게 오른다. 세기는 0.5에서 1이고, 이웃한 표본은 0.0083 차이라
    // 하나씩 걸러 남는다.
    REQUIRE(data.stretchMarkers.Size() == 31);
    CHECK(data.stretchMarkers[0].position == 0.0 &&
          Near(data.stretchMarkers[0].strength, 0.5f, 1.0e-3f));
    CHECK(Near(data.stretchMarkers[1].position, 2.0 / 60.0, 1.0e-9) &&
          data.stretchMarkers[30].position == 1.0 && data.stretchMarkers[30].strength == 1.0f);

    // 재생 자료만으로 타임라인을 만든다.
    AnimationCompositionTimeline timeline(fixture.env.allocator);
    REQUIRE(BuildAnimationCompositionTimeline(data.sections.View(), data.length, {}, timeline));
    CHECK(timeline.SectionCount() == 3 && timeline.Length() == CompositionLength);
}

// 동기 마커는 고른 트랙의 클립에서 나온다. 반복마다 하나씩이고, 거꾸로 재생하면 뒤의 마커가 먼저다.
TEST(CompositionData_SyncMarkers) {
    struct Expected {
        StringView name;
        float time = 0.0f;
    };

    const auto addMarkers = [](DataFixture& fixture, const SceneAsset& clip, float left,
                               float right) noexcept {
        ClipSyncMarker marker;
        marker.name = fixture.scene.N("L");
        marker.time = left;
        Array<ClipSyncMarker>& markers = fixture.scene.Clip(clip)->syncMarkers;
        const bool added = markers.TryPushBack(marker).IsOk();
        marker.name = fixture.scene.N("R");
        marker.time = right;
        return added && markers.TryPushBack(marker).IsOk();
    };
    const auto check = [&](StringView group, StringView slot,
                           Span<const Expected> expected) noexcept {
        DataFixture fixture;
        REQUIRE(fixture.ready && addMarkers(fixture, fixture.scene.swing, 0.25f, 0.75f) &&
                addMarkers(fixture, fixture.scene.recover, 0.125f, 0.375f));
        AnimationComposition& value = *fixture.scene.Value();
        value.syncGroup = group.IsEmpty() ? Name() : fixture.scene.N(group);
        value.syncSlot = slot.IsEmpty() ? Name() : fixture.scene.N(slot);
        REQUIRE(fixture.Load());
        AnimationCompositionData data(fixture.env.allocator);
        REQUIRE(fixture.Read(data));
        CHECK(data.syncGroup == value.syncGroup);
        REQUIRE(data.syncMarkers.Size() == expected.Size());
        for (usize index = 0; index < expected.Size(); ++index) {
            CHECK(data.syncMarkers[index].name == fixture.scene.N(expected[index].name) &&
                  Near(data.syncMarkers[index].time, expected[index].time, 1.0e-6f));
        }
    };
    // Swing 다음에 Recover를 배율 −2로 두 번 재생한다.
    const Expected first[] = {{"L", 0.25f},   {"R", 0.75f},   {"R", 1.0625f},
                              {"L", 1.1875f}, {"R", 1.3125f}, {"L", 1.4375f}};
    // Swing의 0.25초부터 0.75초까지를 절반의 빠르기로 재생한다. 범위의 양 끝도 든다.
    const Expected second[] = {{"L", 0.0f}, {"R", 1.0f}};
    check("Feet", "", first);
    check("Feet", "DefaultSlot", first);
    check("Feet", "UpperBody", second);
    check("", "UpperBody", {});
}

// 이끌 수 없는 까닭의 기록을 센다.
class SyncWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        const StringView message(event.message);
        constexpr StringComparison Exact = StringComparison::CaseSensitive;
        withoutMarkers += message.Contains("have no sync markers", Exact) ? 1 : 0;
        tooMany += message.Contains("sync markers in its sync slot", Exact) ? 1 : 0;
        blendsOutLate += message.Contains("after its last sync marker", Exact) ? 1 : 0;
        return Result<void>::Success();
    }

    uint32 withoutMarkers = 0;
    uint32 tooMany = 0;
    uint32 blendsOutLate = 0;
};

TEST(CompositionData_SyncGroupWarnings) {
    struct Case {
        bool hasMarkers = true;
        uint32 loops = 1;
        bool autoBlendOut = true;
        float triggerTime = -1.0f;
        uint32 withoutMarkers = 0;
        uint32 tooMany = 0;
        uint32 blendsOutLate = 0;
    };

    // Swing의 마커는 0.25초와 0.75초이고, 마지막 섹션은 1.25초부터 1.5초까지다. 반복하면 섹션이
    // 길어진다.
    constexpr uint32 TooManyLoops = 2049;
    const Case cases[] = {
        {false, 1, true, -1.0f, 1, 0, 0}, {true, TooManyLoops, true, -1.0f, 0, 1, 0},
        {true, 1, true, 0.125f, 0, 0, 1}, {true, 1, false, 0.125f, 0, 0, 0},
        {true, 2, true, 1.0f, 0, 0, 0},
    };
    for (const Case& each : cases) {
        DataFixture fixture;
        REQUIRE(fixture.ready);
        if (each.hasMarkers) {
            for (const float time : {0.25f, 0.75f}) {
                ClipSyncMarker marker;
                marker.name = fixture.scene.N(time < 0.5f ? "L" : "R");
                marker.time = time;
                REQUIRE(fixture.scene.Clip(fixture.scene.swing)->syncMarkers.TryPushBack(marker));
            }
        }

        AnimationComposition& value = *fixture.scene.Value();
        value.syncGroup = fixture.scene.N("Feet");
        value.autoBlendOut = each.autoBlendOut;
        value.blendOutTriggerTime = each.triggerTime;
        value.slotTracks[0].segments[0].loopCount = each.loops;
        REQUIRE(fixture.Load());

        SyncWarnings warnings;
        LogSystemConfig config;
        config.mode = LogMode::Manual;
        LogSystem system(fixture.env.allocator, config);
        REQUIRE(system.Start() && system.AddSink(warnings));
        AnimationCompositionData data(fixture.env.allocator);
        {
            LogInstallScope scope(system);
            REQUIRE(fixture.Read(data));
        }

        (void)system.Pump();
        CHECK(warnings.withoutMarkers == each.withoutMarkers && warnings.tooMany == each.tooMany &&
              warnings.blendsOutLate == each.blendsOutLate);
        CHECK(data.syncGroup == value.syncGroup);
        CHECK(data.syncMarkers.IsEmpty() == (each.withoutMarkers + each.tooMany > 0));
    }
}

// 길이를 조금 넘는 이벤트는 길이에 맞춘다.
TEST(CompositionData_EventsAndRootMotion) {
    DataFixture fixture;
    REQUIRE(fixture.ready);
    AnimationComposition& value = *fixture.scene.Value();
    value.events[1].duration = 0.5f + SmallExcess;
    auto copied = CloneClipEvent(value.events[0], fixture.env.allocator);
    REQUIRE(copied);
    ClipEvent last = Move(copied.Value());
    last.time = CompositionLength + SmallExcess;
    REQUIRE(value.events.TryPushBack(Move(last)));
    fixture.scene.Clip(fixture.scene.recover)->rootMotion.enable = true;
    REQUIRE(fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    REQUIRE(data.events.Size() == 3);
    CHECK(data.events[1].time == 1.0f && data.events[1].duration == 0.5f);
    // 커브를 고르지 않았다.
    CHECK(data.stretchMarkers.IsEmpty());
    CHECK(data.events[2].time == CompositionLength && data.events[2].duration == 0.0f);
    CHECK(data.hasRootMotion);
}

// 구간의 끝은 반올림을 거쳐도 길이를 넘지 않는다. 0.41 − 0.11은 float로 0.3이 되고, 다시 더하면
// 0.41을 넘는다.
TEST(CompositionData_EventEndRounding) {
    constexpr float Length = 0.41f;
    constexpr float Time = 0.11f;
    constexpr float Duration = 0.30f;
    REQUIRE(static_cast<double>(Time) + static_cast<double>(Duration) >
            static_cast<double>(Length));
    DataFixture fixture;
    REQUIRE(fixture.ready);
    AnimationComposition& value = *fixture.scene.Value();
    REQUIRE(value.slotTracks[0].segments.TryRemoveAt(1));
    value.slotTracks[0].segments[0].clipEndTime = Length;
    // 둘째 트랙은 첫 트랙보다 짧은 0.25초다.
    value.slotTracks[1].segments[0] = CompositionScene::Segment(Recover, 0.0f, 0.5f, 1.0f, 1);
    value.sections.Clear();
    REQUIRE(value.sections.TryPushBack(fixture.scene.Section("Only", 0.0f, "")));
    ClipEvent event = Move(value.events[0]);
    event.immediate = false;
    event.time = Time;
    event.duration = Duration;
    value.events.Clear();
    value.curves.Clear();
    REQUIRE(value.events.TryPushBack(Move(event)));
    REQUIRE(fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    REQUIRE(data.length == Length && data.events.Size() == 1);
    CHECK(data.events[0].time == Time && data.events[0].duration == math::NextDown(Duration));
    CHECK(static_cast<double>(data.events[0].time) + static_cast<double>(data.events[0].duration) <=
          static_cast<double>(Length));
}

// root motion 클립이 둘째 트랙에만 있어도 root motion이 있는 컴포지션이다(UE와 같다). 스켈레톤이
// 기본 그룹을 적지 않아도 그룹 이름이 나온다.
TEST(CompositionData_SecondTrackAndImplicitGroup) {
    DataFixture fixture;
    REQUIRE(fixture.ready);
    AnimationComposition& value = *fixture.scene.Value();
    value.slotTracks[1].segments[0].clip = Recover;
    value.slotTracks[1].segments[0].clipEndTime = 0.5f;
    REQUIRE(value.slotTracks[0].segments.TryRemoveAt(1));
    value.sections.Clear();
    REQUIRE(value.sections.TryPushBack(fixture.scene.Section("Only", 0.0f, "")));
    value.events.Clear();
    fixture.scene.Clip(fixture.scene.recover)->rootMotion.enable = true;
    REQUIRE(fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    CHECK(data.hasRootMotion && data.length == 1.0f);

    DataFixture implicit;
    REQUIRE(implicit.ready);
    REQUIRE(implicit.scene.Value()->slotTracks.TryRemoveAt(1));
    implicit.scene.SkeletonValue()->slotGroups.Clear();
    REQUIRE(implicit.Load());
    AnimationCompositionData grouped(implicit.env.allocator);
    REQUIRE(implicit.Read(grouped));
    CHECK(grouped.slotGroup == implicit.scene.N("DefaultGroup"));
}

// 목록에 없는 기준 클립은 뒤에 붙고, 이미 있으면 그 번호를 쓴다.
TEST(CompositionData_AdditiveBaseClips) {
    DataFixture fixture;
    REQUIRE(fixture.ready && fixture.MakeClipsAdditive() && fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    REQUIRE(data.clips.Size() == 3);
    CHECK(data.clips[Swing].baseClip == Base && HasMarker(data.clips[Base], 3.0f));
    CHECK(data.clips[Recover].baseClip == Swing);
    CHECK(data.clips[Base].baseClip == NoSharedAnimationClip);
    CHECK(data.clips[Swing].data->additiveType == AdditiveType::LocalSpace &&
          data.clips[Swing].data->additiveBasePose == AdditiveBasePose::Frame);
    CHECK(data.tracks[0].additiveType == AdditiveType::LocalSpace);

    PoseSkeleton bones(fixture.env.allocator);
    AnimationCompositionBinding binding(fixture.env.allocator);
    Array<SharedAnimationClipWarning> warnings(fixture.env.allocator);
    REQUIRE(BuildBones(fixture, bones));
    REQUIRE(BuildAnimationCompositionBinding(bones, data, binding, warnings));
    REQUIRE(binding.clips.Size() == 3);
    CHECK(binding.clips[Base].TrackCount() == 1 && warnings.IsEmpty());
    const AdditiveClipInput swing = AnimationCompositionAdditiveInput(data, binding, Swing);
    CHECK(IsValidAdditive(swing) && swing.basePose == AdditiveBasePose::Frame);
    CHECK(swing.baseBinding == &binding.clips[Base] &&
          swing.basePlayback == &data.clips[Base].data->playback);
    const AdditiveClipInput recover = AnimationCompositionAdditiveInput(data, binding, Recover);
    CHECK(IsValidAdditive(recover) && recover.baseBinding == &binding.clips[Swing]);

    // 기준 클립이 비어 있으면 읽기는 되고 평가 입력이 유효하지 않다.
    DataFixture empty;
    REQUIRE(empty.ready && empty.MakeClipsAdditive() &&
            empty.scene.MakeAdditive(empty.scene.swing, AdditiveBasePose::Scaled, ObjectHandle{}) &&
            empty.Load());
    AnimationCompositionData missing(empty.env.allocator);
    AnimationCompositionBinding missingBinding(empty.env.allocator);
    PoseSkeleton missingBones(empty.env.allocator);
    REQUIRE(empty.Read(missing) && missing.clips.Size() == 2);
    CHECK(missing.clips[Swing].baseClip == NoSharedAnimationClip);
    REQUIRE(BuildBones(empty, missingBones) &&
            BuildAnimationCompositionBinding(missingBones, missing, missingBinding, warnings));
    CHECK(!IsValidAdditive(AnimationCompositionAdditiveInput(missing, missingBinding, Swing)));
}

// 두 가산 클립이 같은 기준 클립을 쓰면 하나만 붙고, 기준 클립이 목록의 뒤에 있어도 찾는다. 기준
// 클립을 읽지 못하면 그것을 쓰는 가산 클립을 알린다.
TEST(CompositionData_SharedAndBrokenBaseClips) {
    DataFixture shared;
    REQUIRE(shared.ready);
    REQUIRE(shared.scene.MakeAdditive(shared.scene.swing, AdditiveBasePose::Frame,
                                      shared.base.object) &&
            shared.scene.MakeAdditive(shared.scene.recover, AdditiveBasePose::Scaled,
                                      shared.base.object) &&
            shared.Load());
    AnimationCompositionData data(shared.env.allocator);
    REQUIRE(shared.Read(data) && data.clips.Size() == 3);
    CHECK(data.clips[Swing].baseClip == Base && data.clips[Recover].baseClip == Base);

    DataFixture later;
    REQUIRE(later.ready);
    REQUIRE(
        later.scene.MakeAdditive(later.scene.swing, AdditiveBasePose::Scaled,
                                 later.scene.recover.object) &&
        later.scene.MakeAdditive(later.scene.recover, AdditiveBasePose::RefPose, ObjectHandle{}) &&
        later.Load());
    AnimationCompositionData listed(later.env.allocator);
    REQUIRE(later.Read(listed) && listed.clips.Size() == 2);
    CHECK(listed.clips[Swing].baseClip == Recover &&
          listed.clips[Recover].baseClip == NoSharedAnimationClip);

    DataFixture broken;
    REQUIRE(broken.ready);
    REQUIRE(
        broken.scene.MakeAdditive(broken.scene.swing, AdditiveBasePose::RefPose, ObjectHandle{}) &&
        broken.scene.MakeAdditive(broken.scene.recover, AdditiveBasePose::Scaled,
                                  broken.base.object));
    broken.scene.Clip(broken.base)->playback.sampleCount = 0;
    REQUIRE(broken.Load());
    AnimationCompositionData unread(broken.env.allocator);
    AnimationCompositionDiagnostic failure;
    CHECK(!broken.Read(unread, &failure));
    CHECK(failure.issue == AnimationCompositionIssue::ClipPlayback && failure.index == Recover &&
          failure.clipIssue == ClipIssue::NoSamples && unread.clips.IsEmpty());
}

TEST(CompositionData_BindingWarningsAndFailure) {
    DataFixture fixture;
    REQUIRE(fixture.ready);
    fixture.scene.Clip(fixture.scene.recover)->retargetSource = fixture.scene.N("MissingPose");
    REQUIRE(fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    PoseSkeleton bones(fixture.env.allocator);
    AnimationCompositionBinding binding(fixture.env.allocator);
    Array<SharedAnimationClipWarning> warnings(fixture.env.allocator);
    REQUIRE(BuildBones(fixture, bones) &&
            BuildAnimationCompositionBinding(bones, data, binding, warnings));
    REQUIRE(warnings.Size() == 1);
    CHECK(warnings[0].clip == Recover &&
          warnings[0].warning.kind == ClipBindingWarningKind::RetargetSourceMissing);

    // 다른 스켈레톤으로 만든 연결이면 실패하고 앞의 결과가 그대로다.
    const PoseSkeleton other(fixture.env.allocator);
    const auto rejected = BuildAnimationCompositionBinding(other, data, binding, warnings);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(binding.clips.Size() == 2 && warnings.IsEmpty());
}

// 실패하면 이유를 알리고 out은 그대로다.
TEST(CompositionData_ReadFailures) {
    DataFixture fixture;
    REQUIRE(fixture.ready);
    AnimationCompositionData data(fixture.env.allocator);
    data.length = 7.0f;
    ObjectRegistry& source = *fixture.env.source;
    const auto readSource = [&](AnimationCompositionDiagnostic& failure) noexcept {
        return ReadAnimationCompositionData(source, source.OwnerAccess(), *fixture.scene.Value(),
                                            data, &failure);
    };

    // 쿠킹 데이터가 없는 클립이다(에디터 패키지).
    fixture.scene.Clip(fixture.scene.recover)->playback.sampleCount = 0;
    fixture.scene.Clip(fixture.scene.swing)->playback.sampleCount = 0;
    AnimationCompositionDiagnostic uncooked;
    CHECK(!readSource(uncooked));
    CHECK(uncooked.issue == AnimationCompositionIssue::ClipPlayback && uncooked.index == Swing &&
          uncooked.clipIssue == ClipIssue::NoSamples &&
          uncooked.code == AssetDiagnosticCode::CorruptPackage);

    // 검증이 먼저 거부한다.
    fixture.scene.Value()->sections.Clear();
    AnimationCompositionDiagnostic invalid;
    const auto rejected = readSource(invalid);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(invalid.issue == AnimationCompositionIssue::NoSections);
    CHECK(data.length == 7.0f && data.clips.IsEmpty());
}

TEST(CompositionData_AllocationFailures) {
    constexpr uint32 MaxAttempts = 1000;
    DataFixture fixture;
    REQUIRE(fixture.ready && fixture.MakeClipsAdditive());
    fixture.scene.Value()->timeStretchCurve = fixture.scene.N("Heat");
    REQUIRE(fixture.Load());
    NFailAllocator failing(fixture.env.allocator);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationCompositionData data(failing);
        AnimationCompositionDiagnostic failure;
        failing.FailOnAttempt(attempt);
        const auto read = fixture.Read(data, &failure);
        failing.DisableFailure();
        if (read) {
            CHECK(data.clips.Size() == 3 && !data.stretchMarkers.IsEmpty());
            break;
        }

        CHECK(read.Error() == ErrorCode::OutOfMemory && failure.error == ErrorCode::OutOfMemory);
        CHECK(failure.issue == AnimationCompositionIssue::None && data.clips.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);

    AnimationCompositionData data(fixture.env.allocator);
    PoseSkeleton bones(fixture.env.allocator);
    REQUIRE(fixture.Read(data) && BuildBones(fixture, bones));
    failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationCompositionBinding binding(failing);
        Array<SharedAnimationClipWarning> warnings(fixture.env.allocator);
        failing.FailOnAttempt(attempt);
        const auto built = BuildAnimationCompositionBinding(bones, data, binding, warnings);
        failing.DisableFailure();
        if (built) {
            CHECK(binding.clips.Size() == 3);
            break;
        }

        CHECK(built.Error() == ErrorCode::OutOfMemory && binding.clips.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

} // namespace composition_data_tests_file
} // namespace rocks::test
