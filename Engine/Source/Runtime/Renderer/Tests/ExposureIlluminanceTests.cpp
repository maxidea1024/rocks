#include <Core/Math/MathUtility.h>
#include <Renderer/ExposureIlluminance.h>
#include <Renderer/PostExposure.h>
#include <TestSupport/Test.h>

// illuminance 노출의 선택·사각형·CPU 참조 시험이다(Docs/Design/Renderer 51.4.6절 PP1f4 — UE
// GetDownscaledExtent·GetDownscaledRect, PostProcessEyeAdaptation.usf
// CalculateExposureIlluminance).
using namespace rocks;

namespace exposure_illuminance_tests_file {

namespace {

constexpr double Tolerance = 1.0e-6;

bool Near(double actual, double expected) noexcept {
    return math::Abs(actual - expected) <= Tolerance * math::Max(1.0, math::Abs(expected));
}

} // namespace

// illuminance는 설정이 켜지고 결정된 방식이 histogram인 view만 쓴다.
TEST(Renderer_ExposureIlluminanceIsUsedByHistogramExposureOnly) {
    render::ExposureIlluminanceOptions options;
    CHECK(!options.ignoreMaterials);
    CHECK(!render::UsesExposureIlluminance(options, render::AutoExposureMethod::Histogram));
    options.ignoreMaterials = true;
    CHECK(render::UsesExposureIlluminance(options, render::AutoExposureMethod::Histogram));
    CHECK(!render::UsesExposureIlluminance(options, render::AutoExposureMethod::Basic));
    CHECK(!render::UsesExposureIlluminance(options, render::AutoExposureMethod::Manual));
    // 품질 1(Basic)·show flag 끔(수동)은 결정된 방식이 바뀌어 쓰지 않는다.
    render::EyeAdaptationOptions eye;
    eye.quality = render::ExposureBasicQuality;
    CHECK(!render::UsesExposureIlluminance(
        options, render::ResolveAutoExposureMethod(render::AutoExposureMethod::Histogram, eye)));
    eye = render::EyeAdaptationOptions{};
    eye.showFlag = false;
    CHECK(!render::UsesExposureIlluminance(
        options, render::ResolveAutoExposureMethod(render::AutoExposureMethod::Histogram, eye)));
}

// 텍스처 크기는 올림, 사각형은 min 내림·끝 올림이고 배율은 [1, 16]으로 자른다.
TEST(Renderer_ExposureIlluminanceDownscalesExtentAndRect) {
    struct Case {
        IntVec2 extent;
        IntVec2 viewMin;
        IntVec2 viewSize;
        int32 factor;
        IntVec2 expectedExtent;
        IntVec2 expectedMin;
        IntVec2 expectedSize;
    };

    const Case cases[] = {{IntVec2(1920, 1080), IntVec2(0, 0), IntVec2(1920, 1080), 2,
                           IntVec2(960, 540), IntVec2(0, 0), IntVec2(960, 540)},
                          {IntVec2(9, 5), IntVec2(3, 0), IntVec2(6, 5), 2, IntVec2(5, 3),
                           IntVec2(1, 0), IntVec2(4, 3)},
                          {IntVec2(9, 5), IntVec2(3, 1), IntVec2(6, 4), 1, IntVec2(9, 5),
                           IntVec2(3, 1), IntVec2(6, 4)},
                          // 1 픽셀 view와 배율보다 작은 텍스처는 1 texel이다.
                          {IntVec2(1, 1), IntVec2(0, 0), IntVec2(1, 1), 16, IntVec2(1, 1),
                           IntVec2(0, 0), IntVec2(1, 1)},
                          // 배율 범위 밖 값은 자른다.
                          {IntVec2(64, 32), IntVec2(0, 0), IntVec2(64, 32), 0, IntVec2(64, 32),
                           IntVec2(0, 0), IntVec2(64, 32)},
                          {IntVec2(64, 32), IntVec2(0, 0), IntVec2(64, 32), 99, IntVec2(4, 2),
                           IntVec2(0, 0), IntVec2(4, 2)}};
    for (const Case& entry : cases) {
        CHECK(render::ExposureIlluminanceExtent(entry.extent, entry.factor) ==
              entry.expectedExtent);
        const render::ExposureIlluminanceRect rect =
            render::ExposureIlluminanceViewRect(entry.viewMin, entry.viewSize, entry.factor);
        CHECK(rect.min == entry.expectedMin);
        CHECK(rect.size == entry.expectedSize);
        // 사각형은 늘 텍스처 안이다.
        CHECK(rect.min.x + rect.size.x <= entry.expectedExtent.x);
        CHECK(rect.min.y + rect.size.y <= entry.expectedExtent.y);
    }
}

// texel 중심을 view 사각형으로 옮긴 장면 texel이고 늘 view 안이다.
TEST(Renderer_ExposureIlluminanceMapsTexelsIntoTheView) {
    // 배율 1은 항등이다.
    CHECK(render::ExposureIlluminanceSceneTexel(IntVec2(2, 3), IntVec2(6, 4), IntVec2(3, 1),
                                                IntVec2(6, 4)) == IntVec2(5, 4));
    // 배율 2: 중심 (0.5, 1.5, …) × 2 = 1, 3, …이다.
    CHECK(render::ExposureIlluminanceSceneTexel(IntVec2(0, 0), IntVec2(960, 540), IntVec2(0, 0),
                                                IntVec2(1920, 1080)) == IntVec2(1, 1));
    CHECK(render::ExposureIlluminanceSceneTexel(IntVec2(959, 539), IntVec2(960, 540), IntVec2(0, 0),
                                                IntVec2(1920, 1080)) == IntVec2(1919, 1079));
    // 맞아떨어지지 않는 비율(6 → 4 texel): 0.75, 2.25, 3.75, 5.25다.
    const int32 expected[] = {0, 2, 3, 5};
    for (int32 x = 0; x < 4; ++x) {
        CHECK(render::ExposureIlluminanceSceneTexel(IntVec2(x, 0), IntVec2(4, 3), IntVec2(3, 0),
                                                    IntVec2(6, 5))
                  .x == 3 + expected[x]);
    }

    // 1 픽셀 view는 늘 그 픽셀이다.
    CHECK(render::ExposureIlluminanceSceneTexel(IntVec2(0, 0), IntVec2(1, 1), IntVec2(7, 9),
                                                IntVec2(1, 1)) == IntVec2(7, 9));
}

// 재구성은 설정이 켜지고 확산 albedo 휘도가 하한보다 밝은 픽셀만이다.
TEST(Renderer_ExposureIlluminanceReconstructsBrightAlbedoOnly) {
    render::ExposureIlluminanceOptions options;
    CHECK(render::ExposureIlluminanceReconstructs(options, 0.5));
    CHECK(!render::ExposureIlluminanceReconstructs(options, 0.0));
    // 하한과 같은 값은 재구성하지 않는다(UE >).
    CHECK(!render::ExposureIlluminanceReconstructs(
        options, static_cast<double>(options.minBaseColorLuminance)));
    options.reconstructFromSceneColor = false;
    CHECK(!render::ExposureIlluminanceReconstructs(options, 0.5));
}

// 같은 조명을 받는 확산 판은 albedo와 무관하게 같은 휘도로 센다.
TEST(Renderer_ExposureIlluminanceRemovesAlbedoAndEmissive) {
    render::ExposureIlluminanceOptions options;
    constexpr double Illuminance = 3.0;
    const double bright =
        render::ReconstructExposureIlluminance(options, Illuminance * 0.5, 0.0, 0.5);
    const double dark =
        render::ReconstructExposureIlluminance(options, Illuminance * 0.25, 0.0, 0.25);
    CHECK(Near(bright, Illuminance) && Near(dark, Illuminance));
    // emissive는 빼고, 더 밝은 emissive는 0이다.
    CHECK(Near(render::ReconstructExposureIlluminance(options, Illuminance * 0.5 + 2.0, 2.0, 0.5),
               Illuminance));
    CHECK(render::ReconstructExposureIlluminance(options, 1.0, 2.0, 0.5) == 0.0);
    // 분모는 하한에서 멈춘다.
    CHECK(Near(render::ReconstructExposureIlluminance(options, 1.0, 0.0, 0.001),
               1.0 / static_cast<double>(options.minBaseColorLuminance)));
    // × lerp(배율, 1, 하한) = 0.18 + 0.82 × 0.01이다.
    CHECK(Near(render::ExposureIlluminanceToLuminance(options, Illuminance),
               Illuminance * (0.18 + 0.82 * 0.01)));
    options.luminanceScale = 0.5f;
    options.minBaseColorLuminance = 1.0f;
    CHECK(Near(render::ExposureIlluminanceToLuminance(options, Illuminance), Illuminance));
    options.minBaseColorLuminance = 0.0f;
    CHECK(Near(render::ExposureIlluminanceToLuminance(options, Illuminance), Illuminance * 0.5));
}

} // namespace exposure_illuminance_tests_file
