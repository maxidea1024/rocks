#include <Base/InitializerList.h>
#include <Base/NumericLimits.h>
#include <Config/ConfigContext.h>
#include <Config/Tests/ConfigTestSupport.h>
#include <Platform/PlatformMath.h>
#include <RenderData/PostSettings.h>
#include <RenderData/ViewDesc.h>
#include <Renderer/PostSmaa.h>
#include <Renderer/RenderView.h>
#include <Renderer/RendererSettings.h>
#include <TestSupport/Test.h>

// SMAA 품질 값과 넓이 테이블, anti-aliasing·upscale 설정 시험이다(Docs/Design/Renderer 53.8절
// FU8).
using namespace rocks;

namespace post_smaa_tests_file {

namespace {

render::ViewDesc BasicView() noexcept {
    render::ViewDesc desc;
    desc.id = render::ViewId{SlotHandle{0, 1}};
    desc.nearPlane = 10.0;
    desc.renderSize = IntVec2(320, 180);
    desc.bufferSize = IntVec2(320, 180);
    desc.outputSize = IntVec2(320, 180);
    return desc;
}

struct AreaSample {
    int32 x = 0;
    int32 y = 0;
    uint8 first = 0;
    uint8 second = 0;
};

} // namespace

// 품질마다의 값(UE SMAA_PRESET_*)과 범위 밖 자르기다.
TEST(PostSmaa_Presets) {
    const float thresholds[] = {0.15f, 0.1f, 0.1f, 0.05f};
    const int32 steps[] = {4, 8, 16, 32};
    const int32 diagonals[] = {0, 0, 8, 16};
    const float roundings[] = {1.0f, 1.0f, 0.25f, 0.25f};
    for (uint32 quality = 0; quality <= render::LastSmaaQuality; ++quality) {
        const render::SmaaPreset preset = render::MakeSmaaPreset(quality);
        CHECK(preset.threshold == thresholds[quality]);
        CHECK(preset.searchSteps == steps[quality]);
        CHECK(preset.diagonalSteps == diagonals[quality]);
        CHECK(preset.cornerRounding == roundings[quality]);
    }

    const render::SmaaPreset last = render::MakeSmaaPreset(render::LastSmaaQuality);
    const render::SmaaPreset beyond = render::MakeSmaaPreset(NumericLimits<uint32>::Max());
    CHECK(beyond.searchSteps == last.searchSteps && beyond.threshold == last.threshold);
}

// 넓이 테이블은 원본 AreaTex의 첫 부분(표본 어긋남 0)과 같다: 전체 byte 합과 직선·대각선 칸의
// 표본, 작은 버퍼 거부다.
TEST(PostSmaa_AreaTableMatchesReference) {
    static uint8 texels[render::SmaaAreaBytes];
    REQUIRE(render::BuildSmaaAreaTexels(Span<uint8>(texels, sizeof(texels))));
    uint64 sum = 0;
    for (const uint8 value : texels) {
        sum += value;
    }

    CHECK(sum == 889395u);
    const AreaSample samples[] = {
        {1, 17, 0, 10}, {20, 60, 0, 101}, {90, 5, 66, 61}, {130, 45, 55, 15}, {159, 79, 66, 61}};
    for (const AreaSample& sample : samples) {
        const usize at =
            (static_cast<usize>(sample.y) * render::SmaaAreaWidth + static_cast<usize>(sample.x)) *
            2;
        CHECK(texels[at] == sample.first);
        CHECK(texels[at + 1] == sample.second);
    }

    uint8 untouched[4] = {7, 7, 7, 7};
    CHECK(!render::BuildSmaaAreaTexels(Span<uint8>(untouched, sizeof(untouched))));
    CHECK(untouched[0] == 7 && untouched[3] == 7);
}

// 기본값은 PostSettings와 같고, 대입은 그 필드만 바꾸며, 범위 밖과 빈 번호(3·4)는 거부한다.
TEST(RendererSettings_AntiAliasingDefaultsAndRange) {
    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        const render::PostSettings defaults;
        render::PostSettings filled;
        filled.antiAliasing = render::AntiAliasingMethod::None;
        filled.upscaleMethod = render::UpscaleMethod::Nearest;
        filled.upscaleSoftness = 0.25f;
        filled.upscaleSharpening = 0.5f;
        filled.smaa.quality = 0;
        filled.smaa.edgeMode = render::SmaaEdgeMode::Luma;
        filled.smaa.visualization = render::SmaaVisualization::Edges;
        filled.vignetteIntensity = 0.125f;
        render::FillPostAntiAliasingSettings(filled);
        CHECK(filled.antiAliasing == defaults.antiAliasing);
        CHECK(filled.upscaleMethod == defaults.upscaleMethod);
        CHECK(filled.upscaleSoftness == defaults.upscaleSoftness);
        CHECK(filled.upscaleSharpening == defaults.upscaleSharpening);
        CHECK(filled.smaa.quality == defaults.smaa.quality);
        CHECK(filled.smaa.edgeMode == defaults.smaa.edgeMode);
        CHECK(filled.smaa.visualization == defaults.smaa.visualization);
        // 다른 필드는 그대로다.
        CHECK(filled.vignetteIntensity == 0.125f);
    }

    {
        test::config::ConfigFixture settings(test::config::DevelopmentRules());
        config::ConfigContext& context = settings.Context();
        REQUIRE(render::RegisterRendererSettings(context));
        const char* const assignments[][2] = {
            {"render.anti_aliasing.method", "5"}, {"render.upscale.quality", "5"},
            {"render.upscale.softness", "0.5"},   {"render.upscale.sharpening", "0.75"},
            {"render.smaa.quality", "3"},         {"render.smaa.edge_mode", "1"},
            {"render.smaa.visualization", "2"}};
        for (const auto& assignment : assignments) {
            REQUIRE(context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                          assignment[1]));
        }

        REQUIRE(context.Sync());
        REQUIRE(context.CompleteStartup());
        render::PostSettings filled;
        render::FillPostAntiAliasingSettings(filled);
        CHECK(filled.antiAliasing == render::AntiAliasingMethod::Smaa);
        CHECK(filled.upscaleMethod == render::UpscaleMethod::Gaussian);
        CHECK(filled.upscaleSoftness == 0.5f);
        CHECK(filled.upscaleSharpening == 0.75f);
        CHECK(filled.smaa.quality == 3u);
        CHECK(filled.smaa.edgeMode == render::SmaaEdgeMode::Luma);
        CHECK(filled.smaa.visualization == render::SmaaVisualization::Weights);
    }

    test::config::ConfigFixture settings(test::config::DevelopmentRules());
    config::ConfigContext& context = settings.Context();
    REQUIRE(render::RegisterRendererSettings(context));
    const char* const rejected[][2] = {
        {"render.anti_aliasing.method", "3"}, {"render.anti_aliasing.method", "4"},
        {"render.anti_aliasing.method", "6"}, {"render.anti_aliasing.method", "-1"},
        {"render.upscale.quality", "6"},      {"render.upscale.softness", "1.5"},
        {"render.upscale.sharpening", "-1"},  {"render.smaa.quality", "4"},
        {"render.smaa.edge_mode", "2"},       {"render.smaa.visualization", "4"}};
    for (const auto& assignment : rejected) {
        CHECK(!context.AddAssignment(config::ConfigLayer::Session, "test", assignment[0],
                                     assignment[1]));
    }
}

// view 검사는 upscale 세기와 SMAA 품질의 범위를 지킨다.
TEST(RenderView_RejectsAntiAliasingValuesOutOfRange) {
    render::ViewDesc desc = BasicView();
    desc.post.upscaleSoftness = 0.0f;
    desc.post.upscaleSharpening = 1.0f;
    desc.post.smaa.quality = render::LastSmaaQuality;
    CHECK(render::ValidateViewDesc(desc) == nullptr);
    const float outside[] = {-0.01f, 1.01f, platform::PlatformMath::QuietNaN<float>()};
    for (const float value : outside) {
        desc = BasicView();
        desc.post.upscaleSoftness = value;
        CHECK(render::ValidateViewDesc(desc) != nullptr);
        desc = BasicView();
        desc.post.upscaleSharpening = value;
        CHECK(render::ValidateViewDesc(desc) != nullptr);
    }

    desc = BasicView();
    desc.post.smaa.quality = render::LastSmaaQuality + 1;
    CHECK(render::ValidateViewDesc(desc) != nullptr);
}

} // namespace post_smaa_tests_file
