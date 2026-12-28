#include "AnimationBlendWindowTestBench.h"

// 클립에서 잰 값을 기억하는 시험이다(Docs/Design/AnimationBlend 10.4, 10.5.5, 10.10절).
namespace rocks::editor::animation_blend_measurements_tests {

using namespace animation_blend_window_test_support;

ErrorCode FailureOf(const Result<float>& measured) noexcept {
    return measured ? ErrorCode::None : measured.Error();
}

struct MeasureBench : BlendWindowBench {
    bool ReadsSpeed(uint64 clip, float expected, float rateScale = 1.0f) noexcept {
        const auto measured = measurements.Measure(assets.Asset(clip), 0, rateScale);
        return measured && Near(measured.Value(), expected, 0.05);
    }
};

TEST(EditorAnimation_BlendMeasurementsNeedAnalysis) {
    MeasureBench bench;
    REQUIRE(bench.ready);
    const ObjectHandle jog = bench.assets.Asset(JogId);
    CHECK(!bench.measurements.UsesAnalysis(0));
    CHECK(FailureOf(bench.measurements.Measure(jog, 0, 1.0f)) == ErrorCode::NotReady);
    REQUIRE(bench.AnalyzeSpeed() && bench.SetSpeed(JogId, 150.0f));
    CHECK(bench.measurements.UsesAnalysis(0) && !bench.measurements.UsesAnalysis(1));
    CHECK(bench.ReadsSpeed(JogId, 150.0f) && bench.ReadsSpeed(JogId, 300.0f, 2.0f));
    // 기억한 값도 같다.
    CHECK(bench.ReadsSpeed(JogId, 150.0f) && bench.ReadsSpeed(JogId, 300.0f, 2.0f));

    // 한 장 표본이 있으면 분석을 쓰지 않는다.
    const auto setSingle = [&](bool value) noexcept {
        return bench.assets.Change<AnimationBlend>(bench.assets.Asset(BlendId),
                                                   [value](AnimationBlend& blend) noexcept {
                                                       blend.samples[1].useSingleFrame = value;
                                                       return true;
                                                   });
    };
    REQUIRE(setSingle(true));
    CHECK(!bench.measurements.UsesAnalysis(0));
    REQUIRE(setSingle(false));
    CHECK(bench.ReadsSpeed(JogId, 150.0f));

    bench.measurements.Release();
    CHECK(!bench.measurements.UsesAnalysis(0));
    CHECK(FailureOf(bench.measurements.Measure(jog, 0, 1.0f)) == ErrorCode::NotReady);
}

TEST(EditorAnimation_BlendMeasurementsFollowChanges) {
    MeasureBench bench;
    REQUIRE(bench.ready && bench.AnalyzeSpeed() && bench.SetSpeed(JogId, 150.0f));
    CHECK(bench.ReadsSpeed(JogId, 150.0f));
    // 클립이 바뀌었다.
    REQUIRE(bench.SetSpeed(JogId, 240.0f));
    CHECK(bench.ReadsSpeed(JogId, 240.0f));

    // 블렌드의 설정이 바뀌었다.
    const auto setAxis = [&](AnimationBlendAnalysisAxis axis) noexcept {
        return bench.assets.Change<AnimationBlend>(bench.assets.Asset(BlendId),
                                                   [axis](AnimationBlend& blend) noexcept {
                                                       blend.analysis[0].axis = axis;
                                                       return true;
                                                   });
    };
    REQUIRE(setAxis(AnimationBlendAnalysisAxis::MinusX));
    CHECK(bench.ReadsSpeed(JogId, -240.0f));
    REQUIRE(setAxis(AnimationBlendAnalysisAxis::PlusX));

    // 스켈레톤에서 잴 본이 없어졌다.
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.Asset(SkeletonId),
                                          [&](Skeleton& skeleton) noexcept {
                                              skeleton.bones.bones.Clear();
                                              skeleton.bones.referencePose.Clear();
                                              skeleton.retargetModes.Clear();
                                              return bench.AddBone(skeleton, "root", NoParentBone);
                                          }));
    CHECK(FailureOf(bench.measurements.Measure(bench.assets.Asset(JogId), 0, 1.0f)) ==
          ErrorCode::NotFound);
    REQUIRE(bench.AddBones());
    CHECK(bench.ReadsSpeed(JogId, 240.0f));
}

TEST(EditorAnimation_BlendMeasurementsFailures) {
    MeasureBench bench;
    REQUIRE(bench.ready && bench.AnalyzeSpeed());
    // 프레임이 하나뿐이면 속도를 잴 수 없다.
    const auto setFrames = [&](uint32 frames) noexcept {
        return bench.assets.Change<AnimationClip>(bench.assets.Asset(JogId),
                                                  [frames](AnimationClip& clip) noexcept {
                                                      clip.source.frameCount = frames;
                                                      return true;
                                                  });
    };
    const ObjectHandle jog = bench.assets.Asset(JogId);
    REQUIRE(setFrames(0));
    CHECK(FailureOf(bench.measurements.Measure(jog, 0, 1.0f)) == ErrorCode::NotReady);
    CHECK(FailureOf(bench.measurements.Measure(jog, 0, 1.0f)) == ErrorCode::NotReady);

    // 원본의 배치가 프레임 수와 맞지 않는다. 고치면 다시 잰다.
    REQUIRE(bench.SetSpeed(JogId, 150.0f) && setFrames(12));
    CHECK(FailureOf(bench.measurements.Measure(jog, 0, 1.0f)) == ErrorCode::CorruptData);
    REQUIRE(setFrames(30));
    CHECK(bench.ReadsSpeed(JogId, 150.0f));

    // 스켈레톤의 배열이 어긋났다.
    REQUIRE(bench.assets.Change<Skeleton>(bench.assets.Asset(SkeletonId),
                                          [](Skeleton& skeleton) noexcept {
                                              skeleton.retargetModes.Clear();
                                              return true;
                                          }));
    CHECK(FailureOf(bench.measurements.Measure(jog, 0, 1.0f)) == ErrorCode::CorruptData);
}

} // namespace rocks::editor::animation_blend_measurements_tests
