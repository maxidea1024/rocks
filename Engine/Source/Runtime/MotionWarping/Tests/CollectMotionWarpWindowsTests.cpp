#include "MotionWarpSettingsTestSupport.h"

#include <AnimationRuntime/Tests/CompositionClipTestSupport.h>
#include <AnimationRuntime/Tests/CompositionDataTestSupport.h>
#include <Base/InitializerList.h>
#include <Core/Math/MathUtility.h>
#include <MotionWarping/CollectMotionWarpWindows.h>
#include <MotionWarping/MotionWarpWindowProblem.h>
#include <TestSupport/NFailAllocator.h>

// 타임라인의 구간을 모으는 시험이다(Docs/Design/MotionWarping 2.1절).
namespace rocks::motion_warp_test {
namespace collect_windows_tests_file {

using composition_test::EditClip;
using composition_test::NewCompositionClip;

struct CollectScene {
    CollectScene() noexcept : data(env.allocator), windows(env.allocator) {
        ready = env.Ready() && RegisterAnimationTypes(env.modules).IsOk() &&
                RegisterMotionWarpingTypes(env.modules).IsOk();
    }

    bool AddClip(float length, bool hasRootMotion = true) noexcept {
        SharedAnimationClip clip = NewCompositionClip(env.allocator);
        if (!clip.data) {
            return false;
        }

        EditClip(clip).playLength = length;
        EditClip(clip).rootMotion.enable = hasRootMotion;
        return data.clips.TryPushBack(Move(clip)).IsOk();
    }

    bool AddTrack() noexcept {
        return data.tracks.TryPushBack(AnimationCompositionTrack(env.allocator)).IsOk();
    }

    bool AddSegment(uint32 clip, float clipStart, float clipEnd, double rate,
                    uint32 loops) noexcept {
        AnimationCompositionTrack& track = data.tracks.Last();
        AnimationCompositionPlacedSegment segment;
        segment.clip = clip;
        segment.loopCount = loops;
        segment.clipStartTime = clipStart;
        segment.clipEndTime = clipEnd;
        segment.rate = rate;
        segment.start = track.length;
        segment.length = static_cast<double>(loops) *
                         (static_cast<double>(clipEnd) - static_cast<double>(clipStart)) /
                         math::Abs(rate);
        track.length += segment.length;
        data.length = math::Max(data.length, static_cast<float>(track.length));
        return track.segments.TryPushBack(segment).IsOk();
    }

    bool AddSection(float start) noexcept {
        AnimationCompositionSection section;
        section.startTime = start;
        return data.sections.TryPushBack(section).IsOk();
    }

    // events의 뒤에 이름이 target인 목표의 구간을 붙인다.
    bool AddWarpEvent(Array<ClipEvent>& events, float time, float duration,
                      StringView target) noexcept {
        ClipEvent event;
        event.time = time;
        event.duration = duration;
        return AddWarp(env.types, env.allocator, event,
                       animation_test::Intern(env.names, target)) != nullptr &&
               events.TryPushBack(Move(event)).IsOk();
    }

    bool AddOwn(float time, float duration, StringView target) noexcept {
        data.hasEventSettings = true;
        return AddWarpEvent(data.events, time, duration, target);
    }

    bool AddInClip(uint32 clip, float time, float duration, StringView target) noexcept {
        AnimationClipData& edited = EditClip(data.clips[clip]);
        edited.hasEventSettings = true;
        return AddWarpEvent(edited.events, time, duration, target);
    }

    bool Collect(bool usesClipWindows) noexcept {
        windows.Clear();
        return CollectMotionWarpWindows(data, usesClipWindows, windows).IsOk();
    }

    bool IsWarp(usize index, float start, float end, StringView target) noexcept {
        const MotionWarpWindow& window = windows[index];
        return window.start == start && window.end == end && window.scale == nullptr &&
               window.warp != nullptr &&
               window.warp->target == animation_test::Intern(env.names, target);
    }

    asset_test::AssetEnv env;
    AnimationCompositionData data;
    Array<MotionWarpWindow> windows;
    bool ready = false;
};

// 자체 이벤트: 설정이 없거나 다른 것, 길이가 없는 것은 건너뛰고 배율 구간은 scale에 담는다.
TEST(MotionWarpWindows_OwnEvents) {
    CollectScene scene;
    REQUIRE(scene.ready && scene.AddClip(2.0f) && scene.AddTrack() &&
            scene.AddSegment(0, 0.0f, 2.0f, 1.0, 1) && scene.AddSection(0.0f));
    CHECK(scene.Collect(true) && scene.windows.IsEmpty());
    ClipEvent plain;
    plain.time = 0.1f;
    plain.duration = 0.2f;
    ClipEvent scaled;
    scaled.time = 1.0f;
    scaled.duration = 0.5f;
    REQUIRE(scene.data.events.TryPushBack(Move(plain)) && scene.AddOwn(0.25f, 0.5f, "Ledge") &&
            scene.AddOwn(0.75f, 0.0f, "Moment") &&
            AddScale(scene.env.types, scene.env.allocator, scaled, Vec3(2.0f, 1.0f, 1.0f)) !=
                nullptr &&
            scene.data.events.TryPushBack(Move(scaled)));
    REQUIRE(scene.Collect(false) && scene.windows.Size() == 2);
    CHECK(scene.IsWarp(0, 0.25f, 0.75f, "Ledge"));
    const MotionWarpWindow& scale = scene.windows[1];
    CHECK(scale.start == 1.0f && scale.end == 1.5f && scale.warp == nullptr);
    REQUIRE(scale.scale != nullptr);
    CHECK(scale.scale->scale.x == 2.0f);

    // 뒤에 덧붙인다.
    REQUIRE(CollectMotionWarpWindows(scene.data, false, scene.windows));
    CHECK(scene.windows.Size() == 4 && scene.IsWarp(2, 0.25f, 0.75f, "Ledge"));

    // 설정이 없다고 적힌 자료는 이벤트를 훑지 않는다.
    scene.data.hasEventSettings = false;
    CHECK(scene.Collect(false) && scene.windows.IsEmpty());
}

// 끝의 반올림이 섹션의 시작을 넘거나 모자라도 섹션의 시작에서 끝난다. 컴포지션의 길이도 넘지
// 않는다.
TEST(MotionWarpWindows_SnapsToSections) {
    constexpr float Slight = 0.00005f;
    constexpr float Clear = 0.001f;
    CollectScene scene;
    REQUIRE(scene.ready && scene.AddClip(2.0f) && scene.AddTrack() &&
            scene.AddSegment(0, 0.0f, 2.0f, 1.0, 1) && scene.AddSection(0.0f) &&
            scene.AddSection(1.0f));
    REQUIRE(
        scene.AddOwn(0.25f, 0.75f + Slight, "Over") && scene.AddOwn(0.5f, 0.5f - Slight, "Under") &&
        scene.AddOwn(0.625f, 0.375f + Clear, "Past") &&
        scene.AddOwn(1.0f - Slight, 0.5f, "Early") && scene.AddOwn(1.5f, 0.5f + Slight, "End") &&
        // 두 끝이 같은 섹션의 시작에 가까우면 그대로 둔다.
        scene.AddOwn(1.5f, 0.25f, "Tie"));
    ClipEvent tiny;
    tiny.time = 1.0f - Slight;
    tiny.duration = Slight + Slight;
    REQUIRE(AddWarp(scene.env.types, scene.env.allocator, tiny,
                    animation_test::Intern(scene.env.names, "Tiny")) != nullptr &&
            scene.data.events.TryPushBack(Move(tiny)));
    REQUIRE(scene.Collect(false) && scene.windows.Size() == 7);
    CHECK(scene.IsWarp(0, 0.25f, 1.0f, "Over"));
    CHECK(scene.IsWarp(1, 0.5f, 1.0f, "Under"));
    CHECK(scene.IsWarp(2, 0.625f, 0.625f + (0.375f + Clear), "Past"));
    CHECK(scene.windows[3].warp->target == animation_test::Intern(scene.env.names, "Tiny") &&
          scene.windows[3].start < scene.windows[3].end);
    CHECK(scene.IsWarp(4, 1.0f, 1.0f - Slight + 0.5f, "Early"));
    // 같은 순간에 시작하면 목록의 차례다.
    CHECK(scene.IsWarp(5, 1.5f, 2.0f, "End"));
    CHECK(scene.IsWarp(6, 1.5f, 1.75f, "Tie"));
}

// 클립의 구간: 첫 트랙만, 세그먼트의 시작과 배율, 반복, 역재생, 쓰는 범위를 넣은 자리다.
TEST(MotionWarpWindows_ClipEvents) {
    CollectScene scene;
    REQUIRE(scene.ready && scene.AddClip(1.0f) && scene.AddClip(1.0f) && scene.AddTrack() &&
            scene.AddSegment(0, 0.0f, 1.0f, 1.0, 1) && scene.AddSegment(1, 0.25f, 0.75f, -2.0, 2) &&
            scene.AddTrack() && scene.AddSegment(0, 0.0f, 1.0f, 1.0, 1) && scene.AddSection(0.0f));
    REQUIRE(scene.AddInClip(0, 0.5f, 0.25f, "First") &&
            scene.AddInClip(1, 0.0f, 0.125f, "Unused") &&
            scene.AddInClip(1, 0.125f, 0.25f, "Cut") && scene.AddInClip(1, 0.5f, 0.125f, "Loop") &&
            scene.AddOwn(0.5f, 0.5f, "Own"));
    REQUIRE(scene.Collect(false) && scene.windows.Size() == 1);
    CHECK(scene.IsWarp(0, 0.5f, 1.0f, "Own"));

    REQUIRE(scene.Collect(true) && scene.windows.Size() == 6);
    // 자체 이벤트가 먼저다.
    CHECK(scene.IsWarp(0, 0.5f, 1.0f, "Own"));
    CHECK(scene.IsWarp(1, 0.5f, 0.75f, "First"));
    // 두 배로 거꾸로 재생하므로 클립 시간 0.625에서 0.5까지가 1.0625에서 1.125까지다.
    CHECK(scene.IsWarp(2, 1.0625f, 1.125f, "Loop"));
    // 클립 시간 0.25보다 앞은 쓰지 않으므로 반복의 끝에서 잘린다.
    CHECK(scene.IsWarp(3, 1.1875f, 1.25f, "Cut"));
    CHECK(scene.IsWarp(4, 1.3125f, 1.375f, "Loop"));
    CHECK(scene.IsWarp(5, 1.4375f, 1.5f, "Cut"));
}

// 세그먼트가 쓰는 범위의 바로 밖에서 끝나거나 시작하는 구간은 반올림만큼 겹쳐도 없는 것이다. 한
// 순간에 목표까지 옮기게 된다. 범위 안에 든 만큼이 충분하면 잘라 쓴다.
TEST(MotionWarpWindows_ClipEventsBesideRange) {
    for (const double rate : {1.0, -1.0, 0.5}) {
        CollectScene scene;
        REQUIRE(scene.ready && scene.AddClip(2.0f) && scene.AddTrack() &&
                scene.AddSegment(0, 0.65f, 1.3f, rate, 2) && scene.AddSection(0.0f));
        // 0.05f + 0.6f는 0.65f보다 한 ulp 크다.
        REQUIRE(0.05f + 0.6f > 0.65f && scene.AddInClip(0, 0.05f, 0.6f, "Before") &&
                scene.AddInClip(0, 0.05f, 0.7f, "Cut") &&
                scene.AddInClip(0, 1.2999999f, 0.5f, "After"));
        REQUIRE(scene.Collect(true) && scene.windows.Size() == 2);
        for (const MotionWarpWindow& window : scene.windows) {
            CHECK(window.warp->target == animation_test::Intern(scene.env.names, "Cut") &&
                  window.end - window.start > 0.05f);
        }
    }
}

// 세그먼트가 클립의 길이를 허용 오차만큼 넘어도 구간은 클립의 끝에서 끝난다.
TEST(MotionWarpWindows_ClipEventEndsWithClip) {
    CollectScene scene;
    REQUIRE(scene.ready && scene.AddClip(1.0f) && scene.AddTrack() &&
            scene.AddSegment(0, 0.0f, 1.00005f, 1.0, 1) && scene.AddSection(0.0f) &&
            scene.AddInClip(0, 0.5f, 0.50001f, "End"));
    REQUIRE(scene.Collect(true) && scene.windows.Size() == 1);
    CHECK(scene.IsWarp(0, 0.5f, 1.0f, "End"));
}

// 클립의 길이를 허용 오차만큼 넘어 시작하는 이벤트는 구간이 아니다. 끝을 길이로 자르면 시작보다
// 앞선다.
TEST(MotionWarpWindows_ClipEventStartsAfterClip) {
    CollectScene scene;
    REQUIRE(scene.ready && scene.AddClip(1.0f) && scene.AddTrack() &&
            scene.AddSegment(0, 0.0f, 1.00005f, 1.0, 1) && scene.AddSection(0.0f) &&
            scene.AddInClip(0, 1.00003f, 0.00001f, "Late"));
    CHECK(scene.Collect(true) && scene.windows.IsEmpty());
}

// 할당하지 못하면 앞에 있던 것만 남는다.
TEST(MotionWarpWindows_AllocationFailure) {
    CollectScene scene;
    REQUIRE(scene.ready && scene.AddClip(1.0f) && scene.AddTrack() &&
            scene.AddSegment(0, 0.0f, 1.0f, 1.0, 40) && scene.AddSection(0.0f) &&
            scene.AddInClip(0, 0.25f, 0.5f, "Loop"));
    test::NFailAllocator failing(scene.env.allocator);
    constexpr uint32 MaxAttempts = 50;
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        Array<MotionWarpWindow> out(failing);
        REQUIRE(out.TryPushBack(MotionWarpWindow{}));
        failing.FailOnAttempt(attempt);
        const auto collected = CollectMotionWarpWindows(scene.data, true, out);
        failing.DisableFailure();
        if (collected) {
            CHECK(out.Size() == 41);
            break;
        }

        CHECK(collected.Error() == ErrorCode::OutOfMemory && out.Size() == 1);
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

// 저장하고 쿠킹한 설정을 재생 자료에서 그대로 읽는다.
TEST(MotionWarpWindows_CookedSettings) {
    test::composition_data_fixture::DataFixture fixture;
    REQUIRE(fixture.ready && RegisterMotionWarpingTypes(fixture.env.modules));
    ClipEvent& event = fixture.scene.Value()->events[1];
    MotionWarpEventSettings* const settings = AddWarp(
        fixture.env.types, fixture.env.source->ObjectAllocator(), event, fixture.scene.N("Ledge"));
    REQUIRE(settings != nullptr);
    settings->pointSource = MotionWarpPointSource::Bone;
    settings->pointTransform.translation = Vec3(1.0f, 2.0f, 3.0f);
    settings->pointBone = fixture.scene.N("spine");
    settings->warpTranslation = false;
    settings->ignoreHeight = false;
    settings->alignFeet = false;
    settings->translationPace.easing = BlendEasing::Custom;
    REQUIRE(settings->translationPace.curve.TryAddKey(0.0f, 0.0f) &&
            settings->translationPace.curve.TryAddKey(1.0f, 1.0f));
    settings->separatesSideways = true;
    settings->sidewaysPace.source = MotionWarpPaceSource::PathLength;
    settings->sidewaysPace.startRatio = 0.25f;
    settings->maxSpeedRatio = 3.0f;
    settings->warpRotation = false;
    settings->rotationType = MotionWarpRotationType::Facing;
    settings->rotationMethod = MotionWarpRotationMethod::ConstantRate;
    settings->rotationPace.endRatio = 0.5f;
    settings->maxRotationRate = 90.0f;
    settings->rotationOffset = Rotator<double>(10.0, 20.0, 30.0);
    settings->ignoresTilt = true;
    settings->turnSmoothingMs = 50.0f;
    settings->maxTurnAngle = 90.0f;
    settings->arriveAtAnimationEnd = true;
    REQUIRE(fixture.Load());
    AnimationCompositionData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    Array<MotionWarpWindow> windows(fixture.env.allocator);
    REQUIRE(CollectMotionWarpWindows(data, false, windows) && windows.Size() == 1);
    CHECK(windows[0].start == 1.0f && windows[0].end == 1.5f);
    REQUIRE(windows[0].warp != nullptr);
    const MotionWarpEventSettings& read = *windows[0].warp;
    CHECK(read.target == fixture.scene.N("Ledge") &&
          read.pointSource == MotionWarpPointSource::Bone &&
          read.pointTransform.translation == Vec3(1.0f, 2.0f, 3.0f) &&
          read.pointBone == fixture.scene.N("spine"));
    CHECK(!read.warpTranslation && !read.ignoreHeight && !read.alignFeet &&
          read.translationPace.easing == BlendEasing::Custom &&
          read.translationPace.curve.Keys().Size() == 2 && read.maxSpeedRatio == 3.0f);
    CHECK(read.separatesSideways && read.sidewaysPace.source == MotionWarpPaceSource::PathLength &&
          read.sidewaysPace.startRatio == 0.25f && read.sidewaysPace.endRatio == 1.0f);
    CHECK(read.rotationPace.source == MotionWarpPaceSource::Easing &&
          read.rotationPace.easing == BlendEasing::Linear && read.ignoresTilt &&
          read.turnSmoothingMs == 50.0f && read.maxTurnAngle == 90.0f);
    CHECK(!read.warpRotation && read.rotationType == MotionWarpRotationType::Facing &&
          read.rotationMethod == MotionWarpRotationMethod::ConstantRate &&
          read.rotationPace.endRatio == 0.5f && read.maxRotationRate == 90.0f &&
          read.rotationOffset.pitch == 10.0 && read.rotationOffset.yaw == 20.0 &&
          read.rotationOffset.roll == 30.0 && read.arriveAtAnimationEnd);
}

// 움직임이 끝나는 자리: 자동 블렌드 아웃이 시작하는 위치이고, 재생 배율이 크면 같은 시간에 더 많이
// 지나므로 앞당겨진다.
TEST(MotionWarpWindows_MotionEnd) {
    CollectScene scene;
    REQUIRE(scene.ready && scene.AddClip(2.0f) && scene.AddTrack() &&
            scene.AddSegment(0, 0.0f, 2.0f, 1.0, 1) && scene.AddSection(0.0f) &&
            scene.AddSection(1.0f));
    scene.data.blendOut.time = 0.25f;
    CHECK(FindMotionWarpMotionEnd(scene.data, 1.0, false) == 2.0f);
    CHECK(FindMotionWarpMotionEnd(scene.data, 0.0, true) == 2.0f);
    CHECK(FindMotionWarpMotionEnd(scene.data, 1.0, true) == 1.75f);
    CHECK(FindMotionWarpMotionEnd(scene.data, 2.0, true) == 1.5f);
    CHECK(FindMotionWarpMotionEnd(scene.data, 0.5, true) == 1.875f);
    // 마지막 섹션보다 앞에서는 시작하지 않는다.
    scene.data.blendOutTriggerTime = 1.5f;
    CHECK(FindMotionWarpMotionEnd(scene.data, 1.0, true) == 1.0f);
    scene.data.blendOutTriggerTime = 0.0f;
    CHECK(FindMotionWarpMotionEnd(scene.data, 1.0, true) == 2.0f);
}

TEST(MotionWarpWindows_Problems) {
    CollectScene scene;
    REQUIRE(scene.ready && scene.AddClip(1.0f) && scene.AddClip(1.0f, false) && scene.AddTrack() &&
            scene.AddSegment(0, 0.0f, 1.0f, 1.0, 1) && scene.AddSegment(1, 0.0f, 1.0f, 1.0, 1) &&
            scene.AddSection(0.0f));
    ClipEvent scaled;
    REQUIRE(scene.AddOwn(0.0f, 0.5f, "Good") && scene.AddOwn(0.5f, 1.0f, "Late") &&
            scene.AddOwn(1.0f, 0.5f, "Still") &&
            AddScale(scene.env.types, scene.env.allocator, scaled, Vec3(2.0f, 1.0f, 1.0f)) !=
                nullptr);
    scaled.time = 0.75f;
    scaled.duration = 1.0f;
    REQUIRE(scene.data.events.TryPushBack(Move(scaled)) && scene.Collect(false) &&
            scene.windows.Size() == 4);
    constexpr float MotionEnd = 1.25f;
    const auto find = [&](usize index) noexcept {
        return FindMotionWarpWindowProblem(scene.data, scene.windows[index], MotionEnd);
    };
    CHECK(find(0) == MotionWarpWindowProblem::None);
    CHECK(find(1) == MotionWarpWindowProblem::EndsAfterMotion);
    // 배율 구간은 늦게 끝나도 된다.
    CHECK(find(2) == MotionWarpWindowProblem::None && scene.windows[2].scale != nullptr);
    CHECK(find(3) == MotionWarpWindowProblem::NoRootMotion);
    // 다음 세그먼트에 반올림만큼만 걸친 구간은 그 세그먼트의 움직임을 쓰지 않는다.
    CollectScene third;
    REQUIRE(third.ready && third.AddClip(1.0f, false) && third.AddClip(1.0f) && third.AddTrack() &&
            third.AddSegment(0, 0.0f, 1.0f, 3.0, 1) && third.AddSegment(1, 0.0f, 1.0f, 1.0, 1) &&
            third.AddSection(0.0f));
    MotionWarpWindow edge = scene.windows[0];
    edge.start = 0.1f;
    edge.end = static_cast<float>(1.0 / 3.0);
    CHECK(FindMotionWarpWindowProblem(third.data, edge, MotionEnd) ==
          MotionWarpWindowProblem::NoRootMotion);
    // 끝이 딱 맞으면 닿는다.
    CHECK(FindMotionWarpWindowProblem(scene.data, scene.windows[1], 1.5f) ==
          MotionWarpWindowProblem::None);
}

} // namespace collect_windows_tests_file
} // namespace rocks::motion_warp_test
