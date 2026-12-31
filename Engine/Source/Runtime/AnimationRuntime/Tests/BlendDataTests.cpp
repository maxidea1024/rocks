#include "BlendDataTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <TestSupport/MathTestSupport.h>
#include <TestSupport/NFailAllocator.h>
#include <TestSupport/Test.h>

// AB1 시험이다(Docs/Design/AnimationBlend 3.3, 5.2, 8.2절): 쿠킹 패키지에서 재생 자료 만들기, 가산
// 기준 클립, 본별 속도, 읽기 실패.
namespace rocks::test {
namespace blend_data_tests_file {

using namespace blend_data_fixture;

TEST(BlendData_Read) {
    BlendDataFixture fixture;
    REQUIRE(fixture.ready);
    // 허용 오차만큼 클립을 넘은 시간이다.
    fixture.scene.Blend()->samples[2].singleFrameTime = 1.00005f;
    // 쓰지 않는 시간이다.
    fixture.scene.Blend()->samples[0].singleFrameTime = -5.0f;
    REQUIRE(fixture.Load());
    AnimationBlendData data(fixture.env.allocator);
    AnimationBlendDiagnostic failure;
    REQUIRE(fixture.Read(data, &failure));

    const AnimationBlend& source = *fixture.scene.Blend();
    CHECK(data.skeleton == asset_test::FixedId(SkeletonPackageId));
    REQUIRE(data.clips.Size() == 2 && data.axes.Size() == 2 && data.samples.Size() == 3);
    CHECK(HasMarker(data.clips[Swing], 1.0f) && HasMarker(data.clips[Recover], 2.0f));
    CHECK(data.clips[Recover].data->rateScale == 2.0f &&
          data.clips[Swing].baseClip == NoSharedAnimationClip);
    CHECK(SameAxis(data.axes[0], source.axes[0]) && SameAxis(data.axes[1], source.axes[1]));
    CHECK(SameSample(data.samples[1], source.samples[1]));
    CHECK(!data.samples[0].useSingleFrame && data.samples[0].singleFrameTime == 0.0f);
    CHECK(data.samples[2].useSingleFrame && data.samples[2].singleFrameTime == 1.0f);
    REQUIRE(data.boneSpeeds.Size() == 2);
    CHECK(data.boneSpeeds[0].bone == fixture.scene.N("head") && data.boneSpeeds[0].speed == 4.0f);
    CHECK(data.boneSpeeds[1].bone == fixture.scene.N("spine") && data.boneSpeeds[1].speed == 0.0f);
    CHECK(data.additiveType == AdditiveType::None && !data.hasRootMotion);
    // 표본 셋이 삼각형 하나를 이루고, 격자는 (6 + 1) × (4 + 1)이다.
    CHECK(data.layout.positions.Size() == 3 && data.layout.triangles.Size() == 1 &&
          data.layout.gridCounts[0] == 7 && data.layout.gridCounts[1] == 5 &&
          data.layout.grid.Size() == 35);
    CHECK(data.usesGrid == source.useGrid && data.usesGrid && data.diagonal == source.diagonal);
    CHECK(data.rateAxis == AnimationBlendRateAxis::First &&
          data.eventMode == AnimationBlendEventMode::AllSamples);
    CHECK(data.weightSpeed == 2.0f && !data.weightEaseInOut && data.meshSpaceBoneBlend &&
          !data.loop && !data.markers.IsUsable() && data.matchMarkerPhases);
}

// 프로필은 두 완화 시간을 섞은 속도로 푼다. head의 scale은 0.5, spine은 0이다. 속도 2와 8의 시간은
// 1/(2e)와 1/(8e)이고, 가운데는 0.3125/e라서 속도 3.2다.
TEST(BlendData_ProfileSpeeds) {
    constexpr float Tolerance = 1.0e-5f;
    BlendDataFixture fixture;
    REQUIRE(fixture.ready);
    AnimationBlend& blend = *fixture.scene.Blend();
    blend.boneWeightSpeeds.Clear();
    blend.boneProfile = fixture.scene.N("FastHead");
    blend.boneProfileSpeed = 8.0f;
    REQUIRE(fixture.Load());
    AnimationBlendData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data) && data.boneSpeeds.Size() == 2);
    CHECK(data.boneSpeeds[0].bone == fixture.scene.N("head") &&
          Near(data.boneSpeeds[0].speed, 3.2f, Tolerance));
    CHECK(data.boneSpeeds[1].bone == fixture.scene.N("spine") &&
          Near(data.boneSpeeds[1].speed, 2.0f, Tolerance));

    // 1보다 큰 scale(1.5)은 1로 자른다. 속도 0은 "바로 바꾼다"다.
    BlendDataFixture instant;
    REQUIRE(instant.ready);
    AnimationBlend& other = *instant.scene.Blend();
    other.boneWeightSpeeds.Clear();
    other.boneProfile = instant.scene.N("SoftSpine");
    REQUIRE(instant.Load());
    AnimationBlendData immediate(instant.env.allocator);
    REQUIRE(instant.Read(immediate) && immediate.boneSpeeds.Size() == 1);
    CHECK(immediate.boneSpeeds[0].bone == instant.scene.N("other_rig_bone") &&
          immediate.boneSpeeds[0].speed == 0.0f);
}

// 움직이는 표본의 두 클립에 L과 R을 놓는다. 둘째는 순서가 반대다.
bool AddSwappedMarkers(BlendDataFixture& fixture) noexcept {
    BlendScene& scene = fixture.scene;
    constexpr float Times[] = {0.25f, 0.75f};
    const Name names[] = {scene.N("L"), scene.N("R")};
    for (uint32 at = 0; at < 2; ++at) {
        ClipSyncMarker marker;
        marker.time = Times[at];
        marker.name = names[at];
        if (!scene.Clip(scene.swing)->syncMarkers.TryPushBack(marker)) {
            return false;
        }

        marker.name = names[1 - at];
        if (!scene.Clip(scene.recover)->syncMarkers.TryPushBack(marker)) {
            return false;
        }
    }

    scene.Blend()->markerSync = true;
    return true;
}

// 클립의 마커를 사본에 담고 맞출 수 있는지 정한다. 에셋이 마커를 쓰지 않으면 만들지 않는다.
TEST(BlendData_Markers) {
    BlendDataFixture fixture;
    REQUIRE(fixture.ready && AddSwappedMarkers(fixture) && fixture.Load());
    AnimationBlendData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data));
    REQUIRE(data.clips[Recover].data->syncMarkers.Size() == 2);
    CHECK(data.clips[Recover].data->syncMarkers[1].name == fixture.scene.N("L") &&
          data.clips[Recover].data->syncMarkers[1].time == 0.75f);
    REQUIRE(data.markers.IsUsable() && data.markers.tracks.Size() == 2);
    CHECK(data.markers.period == 2 && data.markers.tracks[Swing].phase == 0 &&
          data.markers.tracks[Recover].phase == 1);

    BlendDataFixture unused;
    REQUIRE(unused.ready && AddSwappedMarkers(unused));
    unused.scene.Blend()->markerSync = false;
    REQUIRE(unused.Load());
    AnimationBlendData without(unused.env.allocator);
    REQUIRE(unused.Read(without));
    CHECK(!without.markers.IsUsable() && without.clips[Swing].data->syncMarkers.Size() == 2);
}

// 목록에 없는 기준 클립은 뒤에 붙고, 이미 있으면 그 번호를 쓴다. 기준 클립의 root motion은 세지
// 않는다.
TEST(BlendData_AdditiveAndRootMotion) {
    BlendDataFixture fixture;
    REQUIRE(fixture.ready);
    BlendScene& scene = fixture.scene;
    REQUIRE(scene.MakeAdditive(scene.swing, AdditiveBasePose::Frame, fixture.base.object) &&
            scene.MakeAdditive(scene.recover, AdditiveBasePose::Scaled, scene.swing.object));
    scene.Clip(fixture.base)->rootMotion.enable = true;
    REQUIRE(fixture.Load());
    AnimationBlendData data(fixture.env.allocator);
    REQUIRE(fixture.Read(data) && data.clips.Size() == 3);
    CHECK(data.clips[Swing].baseClip == Base && HasMarker(data.clips[Base], 3.0f) &&
          data.clips[Recover].baseClip == Swing);
    CHECK(data.additiveType == AdditiveType::LocalSpace && !data.hasRootMotion);

    BlendDataFixture moving;
    REQUIRE(moving.ready);
    moving.scene.Clip(moving.scene.recover)->rootMotion.enable = true;
    REQUIRE(moving.Load());
    AnimationBlendData motion(moving.env.allocator);
    REQUIRE(moving.Read(motion));
    CHECK(motion.hasRootMotion);
}

// 실패하면 이유를 알리고 out은 그대로다.
TEST(BlendData_ReadFailures) {
    BlendDataFixture fixture;
    REQUIRE(fixture.ready);
    AnimationBlendData data(fixture.env.allocator);
    data.weightSpeed = 7.0f;
    ObjectRegistry& source = *fixture.env.source;
    const auto readSource = [&](AnimationBlendDiagnostic& failure) noexcept {
        return ReadAnimationBlendData(source, source.OwnerAccess(), *fixture.scene.Blend(), data,
                                      &failure);
    };

    // 쿠킹 데이터가 없는 클립이다(에디터 패키지).
    fixture.scene.Clip(fixture.scene.swing)->playback.sampleCount = 0;
    fixture.scene.Clip(fixture.scene.recover)->playback.sampleCount = 0;
    AnimationBlendDiagnostic uncooked;
    CHECK(!readSource(uncooked));
    CHECK(uncooked.issue == AnimationBlendIssue::ClipPlayback && uncooked.index == Swing &&
          uncooked.clipIssue == ClipIssue::NoSamples &&
          uncooked.code == AssetDiagnosticCode::CorruptPackage);

    // 검증이 먼저 거부한다.
    fixture.scene.Blend()->samples.Clear();
    AnimationBlendDiagnostic invalid;
    const auto rejected = readSource(invalid);
    CHECK(!rejected && rejected.Error() == ErrorCode::InvalidArgument);
    CHECK(invalid.issue == AnimationBlendIssue::NoSamples);
    CHECK(data.weightSpeed == 7.0f && data.clips.IsEmpty());
}

TEST(BlendData_AllocationFailures) {
    constexpr uint32 MaxAttempts = 1000;
    BlendDataFixture fixture;
    REQUIRE(fixture.ready);
    AnimationBlend& blend = *fixture.scene.Blend();
    blend.boneWeightSpeeds.Clear();
    blend.boneProfile = fixture.scene.N("FastHead");
    REQUIRE(fixture.scene.MakeAdditive(fixture.scene.swing, AdditiveBasePose::Frame,
                                       fixture.base.object) &&
            fixture.scene.MakeAdditive(fixture.scene.recover, AdditiveBasePose::Scaled,
                                       fixture.base.object) &&
            AddSwappedMarkers(fixture) && fixture.Load());
    NFailAllocator failing(fixture.env.allocator);
    uint32 failures = 0;
    for (uint32 attempt = 1; attempt <= MaxAttempts; ++attempt) {
        AnimationBlendData data(failing);
        AnimationBlendDiagnostic failure;
        failing.FailOnAttempt(attempt);
        const auto read = fixture.Read(data, &failure);
        failing.DisableFailure();
        if (read) {
            CHECK(data.clips.Size() == 3 && data.boneSpeeds.Size() == 2 &&
                  !data.layout.grid.IsEmpty());
            break;
        }

        CHECK(read.Error() == ErrorCode::OutOfMemory && failure.error == ErrorCode::OutOfMemory);
        CHECK(failure.issue == AnimationBlendIssue::None && data.clips.IsEmpty());
        ++failures;
    }

    CHECK(failures > 0 && failures < MaxAttempts);
}

} // namespace blend_data_tests_file
} // namespace rocks::test
