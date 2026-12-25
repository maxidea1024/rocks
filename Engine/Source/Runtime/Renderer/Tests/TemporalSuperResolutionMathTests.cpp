#include <Base/InitializerList.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector4.h>
#include <Graphics/DeviceCaps.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererGpu.h>
#include <Renderer/RendererSettings.h>
#include <Renderer/TemporalSuperResolutionMath.h>
#include <TestSupport/Test.h>

// temporal super resolution의 CPU 계산과 설정 시험이다(Docs/Design/Renderer 54.1절 TS1). 기대값은
// 54.1절 4항의 식에서 손으로 구한다.
using namespace rocks;

namespace temporal_super_resolution_math_tests_file {

namespace {

constexpr float Tolerance = 1.0e-5f;

bool Near(float actual, double expected) noexcept {
    return math::Abs(static_cast<double>(actual) - expected) <=
           static_cast<double>(Tolerance) * math::Max(1.0, math::Abs(expected));
}

render::SuperResolutionFrame NativeFrame() noexcept {
    render::SuperResolutionFrame frame;
    frame.renderSize = IntVec2(1920, 1080);
    frame.outputSize = IntVec2(1920, 1080);
    frame.deltaTime = 1.0f / 60.0f;
    frame.preExposure = 1.0f;
    frame.historyPreExposure = 2.0f;
    frame.maxTextureSize = 16384;
    return frame;
}

render::ViewDesc BasicView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(640, 360);
    desc.bufferSize = IntVec2(640, 360);
    desc.outputSize = IntVec2(640, 360);
    return desc;
}

} // namespace

// 원본 해상도와 기본 설정: 이력 표본 16, 버림 뒤 2, 속도 상한 4.
TEST(TemporalSuperResolutionMath_NativePlan) {
    auto made =
        render::MakeSuperResolutionPlan(render::PostSuperResolutionSettings{}, NativeFrame());
    REQUIRE(made);
    const render::SuperResolutionPlan& plan = made.Value();
    CHECK(plan.historySize == IntVec2(1920, 1080));
    CHECK(plan.inputToHistory == 1.0f && plan.outputToHistory == 1.0f &&
          plan.outputToInput == 1.0f);
    CHECK(Near(plan.historySamples, 16.0));
    CHECK(Near(plan.hysteresis, 1.0 / 16.0));
    CHECK(Near(plan.theoreticalBlend, 1.0 / 17.0));
    CHECK(Near(plan.rejectionClamp, 0.875));
    CHECK(Near(plan.velocityClamp, 0.75));
    CHECK(Near(plan.inversePixelSpeed, 1.0));
    CHECK(Near(plan.historyExposureScale, 0.5));
    // 60 fps는 상한과 같아 주기가 2프레임 그대로다: 1 − 0.95², 1 − 0.95⁶.
    CHECK(Near(plan.flickeringPeriod, 2.0));
    CHECK(Near(plan.variationThreshold.x, 0.0975));
    CHECK(Near(plan.variationThreshold.y, 0.264908109375));
    CHECK(Near(plan.inverseMaxParallax, 0.1));
    CHECK(plan.antiAliasingQuality == 2);
}

// 절반 해상도와 이력 200%: 이력 화소가 출력 화소의 1/4 넓이라 표본 수도 1/4이다.
TEST(TemporalSuperResolutionMath_UpsampledPlan) {
    render::PostSuperResolutionSettings settings;
    settings.historyScreenPercentage = 200.0f;
    render::SuperResolutionFrame frame = NativeFrame();
    frame.renderSize = IntVec2(960, 540);
    frame.deltaTime = 1.0f / 120.0f;
    frame.historyPreExposure = 0.0f;
    auto made = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(made);
    const render::SuperResolutionPlan& plan = made.Value();
    CHECK(plan.historySize == IntVec2(3840, 2160));
    CHECK(plan.inputToHistory == 4.0f && plan.outputToHistory == 2.0f &&
          plan.outputToInput == 0.5f);
    CHECK(Near(plan.historySamples, 4.0));
    CHECK(Near(plan.hysteresis, 0.25));
    CHECK(Near(plan.theoreticalBlend, 1.0 / 65.0));
    CHECK(Near(plan.rejectionClamp, 0.875));
    CHECK(Near(plan.velocityClamp, 0.0));
    CHECK(Near(plan.inversePixelSpeed, 0.5));
    // 이력이 없으면 배율이 없다.
    CHECK(plan.historyExposureScale == 1.0f);
    // 상한보다 빠르면 주기는 그대로이고 시차 문턱만 프레임 시간을 따른다.
    CHECK(Near(plan.flickeringPeriod, 2.0));
    CHECK(Near(plan.inverseMaxParallax, 0.4));

    // 장치 한도를 넘으면 100%다.
    frame.maxTextureSize = 2048;
    auto limited = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(limited);
    CHECK(limited.Value().historySize == IntVec2(1920, 1080));
    CHECK(limited.Value().outputToHistory == 1.0f);

    // 이력 크기는 올림이다: 1921 × 1.5 = 2881.5.
    settings.historyScreenPercentage = 150.0f;
    frame.outputSize = IntVec2(1921, 1080);
    frame.maxTextureSize = 16384;
    auto rounded = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(rounded);
    CHECK(rounded.Value().historySize == IntVec2(2882, 1620));
}

// 재투영 field를 쓰는 속도 문턱(render 화소)의 제곱이다. 아주 느린 움직임은 언제나 보통 이력이다.
TEST(TemporalSuperResolutionMath_FieldThreshold) {
    render::PostSuperResolutionSettings settings;
    auto native = render::MakeSuperResolutionPlan(settings, NativeFrame());
    REQUIRE(native);
    CHECK(Near(native.Value().fieldThreshold, 0.125 * 0.125));
    render::SuperResolutionFrame frame = NativeFrame();
    frame.renderSize = IntVec2(960, 540);
    auto upsampled = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(upsampled);
    CHECK(Near(upsampled.Value().fieldThreshold, 0.25 * 0.25));
    settings.reprojectionFieldAntiAliasPixelSpeed = 0.0f;
    auto slowest = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(slowest);
    CHECK(Near(slowest.Value().fieldThreshold, 1.0 / 4096.0));
}

// 넓은 범위로 찾을 때만 깊이 문턱을 1/20로 줄인다. 깜박임 판정도 밝기 선도 없으면 잎만 찾는다.
TEST(TemporalSuperResolutionMath_ThinGeometryRange) {
    render::PostSuperResolutionSettings settings;
    auto varying = render::MakeSuperResolutionPlan(settings, NativeFrame());
    REQUIRE(varying);
    CHECK(varying.Value().thinVarying);
    CHECK(Near(varying.Value().thinDepthScale, 10.0));
    settings.thinGeometryErrorMultiplier = 8.0f;
    auto lowest = render::MakeSuperResolutionPlan(settings, NativeFrame());
    REQUIRE(lowest);
    CHECK(lowest.Value().thinDepthScale == 1.0f);
    settings.thinGeometryRange = render::SuperResolutionThinRange::All;
    auto all = render::MakeSuperResolutionPlan(settings, NativeFrame());
    REQUIRE(all);
    CHECK(!all.Value().thinVarying);
    CHECK(all.Value().thinDepthScale == 8.0f);
    settings.thinGeometryRange = render::SuperResolutionThinRange::Varying;
    settings.flickering = false;
    auto lines = render::MakeSuperResolutionPlan(settings, NativeFrame());
    REQUIRE(lines);
    CHECK(lines.Value().thinVarying);
    settings.thinGeometryMinLineContrast = 0.0f;
    auto foliage = render::MakeSuperResolutionPlan(settings, NativeFrame());
    REQUIRE(foliage);
    CHECK(!foliage.Value().thinVarying);
    CHECK(foliage.Value().thinDepthScale == 8.0f);
}

// 깜박임 주기: 느린 프레임은 줄고, 맞추기를 끄거나 시간이 0이면 그대로, 끄면 0이다.
TEST(TemporalSuperResolutionMath_FlickeringPeriod) {
    render::PostSuperResolutionSettings settings;
    render::SuperResolutionFrame frame = NativeFrame();
    frame.renderSize = IntVec2(960, 540);
    frame.deltaTime = 1.0f / 30.0f;
    auto slow = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(slow);
    CHECK(Near(slow.Value().flickeringPeriod, 1.0));
    CHECK(Near(slow.Value().variationThreshold.x, 0.05));
    CHECK(Near(slow.Value().variationThreshold.y, 0.142625));
    CHECK(Near(slow.Value().inverseMaxParallax, 0.1));

    settings.flickeringAdjustToFrameRate = false;
    auto fixed = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(fixed);
    CHECK(Near(fixed.Value().flickeringPeriod, 2.0));
    CHECK(Near(fixed.Value().inverseMaxParallax, 0.2));

    settings.flickeringAdjustToFrameRate = true;
    frame.deltaTime = 0.0f;
    auto first = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(first);
    CHECK(Near(first.Value().flickeringPeriod, 2.0));
    CHECK(Near(first.Value().inverseMaxParallax, 0.2));

    settings.flickering = false;
    auto off = render::MakeSuperResolutionPlan(settings, frame);
    REQUIRE(off);
    CHECK(off.Value().flickeringPeriod == 0.0f);
    CHECK(off.Value().variationThreshold.x == 0.0f);
}

// 갱신 품질 0은 공간 anti-aliasing을 끄고, 나머지는 1–2로 자른다.
TEST(TemporalSuperResolutionMath_SpatialQuality) {
    const struct {
        uint32 update;
        uint32 antiAliasing;
        uint32 expected;
    } rows[] = {{0, 3, 0}, {1, 0, 1}, {1, 1, 1}, {2, 2, 2}, {3, 3, 2}};
    for (const auto& row : rows) {
        render::PostSuperResolutionSettings settings;
        settings.historyUpdateQuality = row.update;
        settings.rejectionAntiAliasingQuality = row.antiAliasing;
        auto plan = render::MakeSuperResolutionPlan(settings, NativeFrame());
        REQUIRE(plan);
        CHECK(plan.Value().antiAliasingQuality == row.expected);
    }
}

// 틀린 크기·노출·설정은 InvalidArgument다.
TEST(TemporalSuperResolutionMath_RejectsInvalidInput) {
    const float nan = platform::PlatformMath::QuietNaN<float>();
    const render::PostSuperResolutionSettings defaults;
    const auto fails = [](const render::PostSuperResolutionSettings& settings,
                          const render::SuperResolutionFrame& frame) noexcept {
        auto plan = render::MakeSuperResolutionPlan(settings, frame);
        return !plan && plan.Error() == ErrorCode::InvalidArgument;
    };
    render::SuperResolutionFrame frame = NativeFrame();
    frame.renderSize = IntVec2(0, 1080);
    CHECK(fails(defaults, frame));
    frame = NativeFrame();
    frame.outputSize = IntVec2(1920, 0);
    CHECK(fails(defaults, frame));
    frame = NativeFrame();
    frame.maxTextureSize = 1024;
    CHECK(fails(defaults, frame));
    frame = NativeFrame();
    frame.deltaTime = nan;
    CHECK(fails(defaults, frame));
    frame = NativeFrame();
    frame.preExposure = 0.0f;
    CHECK(fails(defaults, frame));
    frame = NativeFrame();
    frame.historyPreExposure = nan;
    CHECK(fails(defaults, frame));
    render::PostSuperResolutionSettings settings;
    settings.historySampleCount = 7.0f;
    CHECK(fails(settings, NativeFrame()));
    settings = defaults;
    settings.reprojectionFieldAntiAliasPixelSpeed = nan;
    CHECK(fails(settings, NativeFrame()));
    settings = defaults;
    settings.resurrectionPersistentFrameCount = render::SuperResolutionMaxPersistentFrames + 1;
    CHECK(fails(settings, NativeFrame()));
    settings = defaults;
    settings.resurrectionPersistentFrameInterval = 0;
    CHECK(fails(settings, NativeFrame()));
    settings = defaults;
    settings.thinGeometryRange = static_cast<render::SuperResolutionThinRange>(4);
    CHECK(fails(settings, NativeFrame()));
    settings = defaults;
    settings.thinGeometryErrorMultiplier = 0.5f;
    CHECK(fails(settings, NativeFrame()));
    settings = defaults;
    settings.thinGeometryLineWeight = nan;
    CHECK(fails(settings, NativeFrame()));
}

// jitter 표본 수는 round(8 ÷ f²)를 11 이상의 소수로 올린 값이다. 표를 넘으면 그대로다.
TEST(TemporalSuperResolution_SampleCountIsPrime) {
    CHECK(render::SuperResolutionSampleCount(1.0) == 11);
    CHECK(render::SuperResolutionSampleCount(1.5) == 11);
    CHECK(render::SuperResolutionSampleCount(1.0 / 1.5) == 19);
    CHECK(render::SuperResolutionSampleCount(0.5) == 37);
    CHECK(render::SuperResolutionSampleCount(1.0 / 3.0) == 73);
    CHECK(render::SuperResolutionSampleCount(0.1) == 800);
}

// 회전만의 재투영: 카메라가 옮겨 가도 같은 카메라 상대 점은 같은 화면 자리다.
TEST(TemporalSuperResolution_RotationalClipToPrevClip) {
    render::ViewDesc desc = BasicView();
    desc.cameraLocation = Vec3d(100.0, 20.0, -5.0);
    auto previous = render::MakeRenderView(desc);
    desc.cameraLocation = Vec3d(400.0, -80.0, 15.0);
    auto translated = render::MakeRenderView(desc);
    desc.cameraRotation = Rotator<double>(4.0, 10.0, 0.0);
    auto turned = render::MakeRenderView(desc);
    REQUIRE(previous && translated && turned);
    const Mat4d identity =
        render::ComputeRotationalClipToPrevClip(translated.Value(), previous.Value());
    for (int row = 0; row < 4; ++row) {
        for (int column = 0; column < 4; ++column) {
            CHECK(math::Abs(identity.At(row, column) - (row == column ? 1.0 : 0.0)) <= 1.0e-9);
        }
    }

    const Vec4d point(900.0, 120.0, -60.0, 1.0);
    const Vec4d mapped =
        render::ComputeRotationalClipToPrevClip(turned.Value(), previous.Value())
            .TransformVector4(turned.Value().translatedWorldToClipNoJitter.TransformVector4(point));
    const Vec4d expected = previous.Value().translatedWorldToClipNoJitter.TransformVector4(point);
    CHECK(math::Abs(mapped.x - expected.x) <= 1.0e-6);
    CHECK(math::Abs(mapped.y - expected.y) <= 1.0e-6);
    CHECK(math::Abs(mapped.w - expected.w) <= 1.0e-6);
}

// 품질 묶음(54.10절 TS5e): 기본 등급은 3(Epic)이고, 묶음이 정하지 않는 값은
// PostSuperResolutionSettings의 기본값이다. 직접 준 값이 묶음보다 강하다.
TEST(RendererSettings_AntiAliasingQualityGroup) {
    struct Level {
        bool compact;
        float percentage;
        uint32 update;
        bool flickering;
        uint32 antiAliasing;
        bool field;
        bool resurrection;
    };
    // UE BaseScalability.ini [AntiAliasingQuality@0..Cine]이다.
    const Level levels[render::AntiAliasingQualityLevels] = {
        {true, 100.0f, 0, false, 0, false, false},
        {true, 100.0f, 1, false, 1, false, true},
        {true, 100.0f, 2, true, 1, true, true},
        {true, 200.0f, 3, true, 2, true, true},
        {false, 200.0f, 3, true, 2, true, true}};
    // −1은 등급을 주지 않는다.
    for (int32 level = -1; level < render::AntiAliasingQualityLevels; ++level) {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        if (level >= 0) {
            const char value[2] = {static_cast<char>('0' + level), '\0'};
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                          "quality.anti_aliasing", value));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const Level& expected = levels[level < 0 ? render::DefaultAntiAliasingQualityLevel : level];
        render::PostSuperResolutionSettings wanted;
        wanted.historyR11G11B10 = expected.compact;
        wanted.historyScreenPercentage = expected.percentage;
        wanted.historyUpdateQuality = expected.update;
        wanted.flickering = expected.flickering;
        wanted.rejectionAntiAliasingQuality = expected.antiAliasing;
        wanted.reprojectionField = expected.field;
        wanted.resurrection = expected.resurrection;
        render::PostSettings filled;
        render::FillPostAntiAliasingSettings(filled);
        CHECK(filled.superResolution == wanted);
        CHECK(render::IsValidSuperResolutionSettings(filled.superResolution));
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    CHECK(
        !context.AddAssignment(config::ConfigLayer::Session, "test", "quality.anti_aliasing", "5"));
    REQUIRE(
        context.AddAssignment(config::ConfigLayer::Session, "test", "quality.anti_aliasing", "0"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.tsr.history.screen_percentage", "150"));
    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    render::PostSettings filled;
    render::FillPostAntiAliasingSettings(filled);
    CHECK(filled.superResolution.historyScreenPercentage == 150.0f);
    CHECK(filled.superResolution.historyUpdateQuality == 0u);
}

// 묶음이 정하지 않는 render.tsr.* 값의 기본은 PostSuperResolutionSettings의 기본값이고, 준 값이
// 그대로 들어간다.
TEST(RendererSettings_SuperResolutionDefaultsAndValues) {
    const render::PostSuperResolutionSettings defaults;
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::PostSettings filled;
        filled.superResolution.historySampleCount = 9.0f;
        filled.superResolution.thinGeometry = true;
        filled.superResolution.thinGeometryMaxRelaxation = 1.0f;
        filled.superResolution.rejectionMode = render::SuperResolutionRejectionMode::Responsive;
        render::FillPostAntiAliasingSettings(filled);
        CHECK(filled.superResolution.historySampleCount == defaults.historySampleCount);
        CHECK(filled.superResolution.rejectionMode == defaults.rejectionMode);
        CHECK(filled.superResolution.thinGeometry == defaults.thinGeometry);
        CHECK(filled.superResolution.thinGeometryMaxRelaxation ==
              defaults.thinGeometryMaxRelaxation);
        CHECK(render::IsValidSuperResolutionSettings(filled.superResolution));
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const assignments[][2] = {
        {"render.anti_aliasing.method", "4"},
        {"render.tsr.history.sample_count", "24"},
        {"render.tsr.history.screen_percentage", "200"},
        {"render.tsr.history.r11g11b10", "false"},
        {"render.tsr.history.update_quality", "1"},
        {"render.tsr.rejection.mode", "0"},
        {"render.tsr.rejection.sample_count", "3"},
        {"render.tsr.rejection.exposure_offset", "-1.5"},
        {"render.tsr.rejection.anti_aliasing_quality", "1"},
        {"render.tsr.flickering.enabled", "false"},
        {"render.tsr.flickering.frame_rate_cap", "30"},
        {"render.tsr.flickering.adjust_to_frame_rate", "false"},
        {"render.tsr.flickering.period", "4"},
        {"render.tsr.flickering.max_parallax_velocity", "20"},
        {"render.tsr.reprojection_field.enabled", "true"},
        {"render.tsr.reprojection_field.anti_alias_pixel_speed", "0.5"},
        {"render.tsr.resurrection.enabled", "true"},
        {"render.tsr.resurrection.persistent_frame_count", "6"},
        {"render.tsr.resurrection.persistent_frame_interval", "15"},
        {"render.tsr.thin_geometry.enabled", "true"},
        {"render.tsr.thin_geometry.shading_range", "1"},
        {"render.tsr.thin_geometry.max_relaxation_weight", "0.25"},
        {"render.tsr.thin_geometry.min_line_contrast", "0.5"},
        {"render.tsr.thin_geometry.line_fade_rate", "0.125"},
        {"render.tsr.thin_geometry.line_fade_rate_inside", "0.0625"},
        {"render.tsr.thin_geometry.line_weight", "0.75"},
        {"render.tsr.thin_geometry.trim_relaxation", "false"},
        {"render.tsr.thin_geometry.error_multiplier", "100"},
        {"render.tsr.thin_geometry.affect_flickering", "false"},
        {"render.tsr.thin_geometry.reject_translucency", "0.375"},
        {"render.tsr.velocity.weight_clamping_sample_count", "8"},
        {"render.tsr.velocity.weight_clamping_pixel_speed", "2"},
        {"render.tsr.visualization_mode", "-3"}};
    for (const auto& assignment : assignments) {
        REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                      assignment[1]));
    }

    const char* const rejected[][2] = {
        {"render.tsr.history.sample_count", "7"},
        {"render.tsr.history.sample_count", "33"},
        {"render.tsr.history.screen_percentage", "99"},
        {"render.tsr.history.screen_percentage", "201"},
        {"render.tsr.history.update_quality", "4"},
        {"render.tsr.rejection.mode", "2"},
        {"render.tsr.rejection.anti_aliasing_quality", "4"},
        {"render.tsr.flickering.frame_rate_cap", "0"},
        {"render.tsr.flickering.period", "-1"},
        {"render.tsr.flickering.max_parallax_velocity", "0"},
        {"render.tsr.reprojection_field.anti_alias_pixel_speed", "-0.1"},
        {"render.tsr.resurrection.persistent_frame_count", "1"},
        {"render.tsr.resurrection.persistent_frame_count", "17"},
        {"render.tsr.resurrection.persistent_frame_interval", "0"},
        {"render.tsr.resurrection.persistent_frame_interval", "1025"},
        {"render.tsr.thin_geometry.shading_range", "4"},
        {"render.tsr.thin_geometry.max_relaxation_weight", "1.1"},
        {"render.tsr.thin_geometry.line_fade_rate", "-0.1"},
        {"render.tsr.thin_geometry.error_multiplier", "0"},
        {"render.tsr.thin_geometry.reject_translucency", "2"},
        {"render.tsr.velocity.weight_clamping_pixel_speed", "0"},
        {"render.tsr.visualization_mode", "-4"},
        {"render.tsr.visualization_mode", "16"}};
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.tsr.force_separate_translucency", "false"));
    REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test",
                                  "render.tsr.lens_distortion", "false"));
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }

    REQUIRE(context.Sync());
    REQUIRE(context.CompleteStartup());
    render::PostSettings filled;
    render::FillPostAntiAliasingSettings(filled);
    const render::PostSuperResolutionSettings& read = filled.superResolution;
    CHECK(filled.antiAliasing == render::AntiAliasingMethod::TemporalSuperResolution);
    CHECK(read.historySampleCount == 24.0f && read.historyScreenPercentage == 200.0f);
    CHECK(!read.historyR11G11B10 && read.historyUpdateQuality == 1u);
    CHECK(read.rejectionMode == render::SuperResolutionRejectionMode::Responsive);
    CHECK(read.rejectionSampleCount == 3.0f && read.rejectionExposureOffset == -1.5f);
    CHECK(read.rejectionAntiAliasingQuality == 1u);
    CHECK(!read.flickering && read.flickeringFrameRateCap == 30.0f);
    CHECK(!read.flickeringAdjustToFrameRate && read.flickeringPeriod == 4.0f);
    CHECK(read.flickeringMaxParallaxVelocity == 20.0f);
    CHECK(read.velocityWeightClampingSampleCount == 8.0f);
    CHECK(read.velocityWeightClampingPixelSpeed == 2.0f);
    CHECK(read.reprojectionField && read.reprojectionFieldAntiAliasPixelSpeed == 0.5f);
    CHECK(read.resurrection && read.resurrectionPersistentFrameCount == 6u);
    CHECK(read.resurrectionPersistentFrameInterval == 15u);
    CHECK(!read.forceSeparateTranslucency && !read.lensDistortion);
    CHECK(read.thinGeometry);
    CHECK(read.thinGeometryRange == render::SuperResolutionThinRange::FoliageAndHair);
    CHECK(read.thinGeometryMaxRelaxation == 0.25f && read.thinGeometryMinLineContrast == 0.5f);
    CHECK(read.thinGeometryLineFadeRate == 0.125f &&
          read.thinGeometryLineFadeRateInside == 0.0625f);
    CHECK(read.thinGeometryLineWeight == 0.75f && !read.thinGeometryTrimRelaxation);
    CHECK(read.thinGeometryErrorMultiplier == 100.0f && !read.thinGeometryAffectFlickering);
    CHECK(read.thinGeometryTranslucencyThreshold == 0.375f);
    CHECK(read.visualizationMode == -3);
}

// view 검사: 범위 밖 설정과, 업스케일러 방식으로 직접 고른 SuperResolution을 거부한다.
TEST(RenderView_RejectsSuperResolutionValuesOutOfRange) {
    render::ViewDesc desc = BasicView();
    desc.post.antiAliasing = render::AntiAliasingMethod::TemporalSuperResolution;
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    desc.post.superResolution.historyScreenPercentage = 250.0f;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = BasicView();
    desc.post.superResolution.resurrectionPersistentFrameCount = 1;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = BasicView();
    desc.post.superResolution.flickeringPeriod = platform::PlatformMath::QuietNaN<float>();
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = BasicView();
    desc.post.superResolution.visualizationMode = 16;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
    desc = BasicView();
    desc.post.temporalUpscaler = render::TemporalUpscalerMethod::SuperResolution;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

// 장면 velocity 형식: OpenGL만 두 성분이다.
TEST(Velocity_SceneFormatFollowsBackend) {
    CHECK(render::RendererSceneVelocityFormatOf(graphics::Backend::OpenGL) ==
          graphics::PixelFormat::RG16Float);
    for (const graphics::Backend backend : {graphics::Backend::D3D12, graphics::Backend::D3D11,
                                            graphics::Backend::Vulkan, graphics::Backend::Metal}) {
        CHECK(render::RendererSceneVelocityFormatOf(backend) == graphics::PixelFormat::RGBA16Float);
    }
}

} // namespace temporal_super_resolution_math_tests_file
