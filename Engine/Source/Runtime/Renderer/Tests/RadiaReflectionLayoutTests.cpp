#include <Renderer/RadiaReflectionLayout.h>
#include <TestSupport/Test.h>

// 추적하는 반사의 크기와 수(Docs/Design/Renderer 37.5o절 3·5·6)의 시험이다.
using namespace rocks;

namespace radia_reflection_layout_tests_file {

using render::MakeRadiaReflectionLayout;
using render::PostRadiaSettings;
using render::RadiaReflectionLayout;
using render::RadiaReflectionSettings;

TEST(RadiaReflectionLayout_FullResolution) {
    const RadiaReflectionLayout layout = MakeRadiaReflectionLayout(
        RadiaReflectionSettings{}, PostRadiaSettings{}, IntVec2(241, 180));
    CHECK(layout.factor == 1);
    CHECK((layout.traceSize == IntVec2(241, 180)));
    // 끝의 타일은 덜 찬다.
    CHECK((layout.tiles == IntVec2(31, 23)));
    CHECK(layout.TileCount() == 713 && layout.RayCount() == 241 * 180);
    CHECK(layout.maxRoughness == 0.4f);
    CHECK(layout.gatherSamples == 5 && layout.gatherRadius == 8.0f);
    CHECK(layout.filterSamples == 4 && layout.filterRadius == 8.0f);
    CHECK(!layout.IsEmpty());
}

TEST(RadiaReflectionLayout_LowQualityHalvesTheRays) {
    PostRadiaSettings quality;
    quality.reflectionQuality = 0.25f;
    RadiaReflectionSettings settings;
    const RadiaReflectionLayout low =
        MakeRadiaReflectionLayout(settings, quality, IntVec2(241, 180));
    CHECK(low.factor == 2);
    CHECK((low.traceSize == IntVec2(121, 90)));
    CHECK((low.tiles == IntVec2(31, 23)));
    // 광선 사이가 먼 만큼 넓게 모은다.
    CHECK(low.gatherRadius == 16.0f && low.filterRadius == 8.0f);
    CHECK(low.gatherSamples == 1 && low.filterSamples == 1);

    settings.downsample = 2;
    const RadiaReflectionLayout asked =
        MakeRadiaReflectionLayout(settings, PostRadiaSettings{}, IntVec2(240, 180));
    CHECK(asked.factor == 2 && asked.gatherSamples == 5);
}

// view의 횟수는 1–8, 설정의 횟수는 64까지고 설정이 먼저다(Docs/Design/RayScene 8.4.7절).
TEST(RadiaReflectionLayout_ChoosesTheBounces) {
    const auto bouncesOf = [](uint32 view, uint32 forced) noexcept {
        PostRadiaSettings quality;
        quality.reflectionMaxBounces = view;
        RadiaReflectionSettings settings;
        settings.maxBounces = forced;
        return MakeRadiaReflectionLayout(settings, quality, IntVec2(8, 8)).bounces;
    };

    CHECK(PostRadiaSettings{}.reflectionMaxBounces == 1);
    CHECK(bouncesOf(1, 0) == 1 && bouncesOf(4, 0) == 4);
    CHECK(bouncesOf(0, 0) == 1 && bouncesOf(20, 0) == 8);
    CHECK(bouncesOf(4, 1) == 1 && bouncesOf(1, 20) == 20 && bouncesOf(1, 100) == 64);
}

TEST(RadiaReflectionLayout_ClampsTheSettings) {
    PostRadiaSettings quality;
    quality.reflectionQuality = 100.0f;
    quality.reflectionMaxRoughness = 3.0f;
    RadiaReflectionSettings settings;
    settings.reconstructionSamples = 10;
    settings.spatialFilterSamples = 2;
    RadiaReflectionLayout layout = MakeRadiaReflectionLayout(settings, quality, IntVec2(8, 8));
    CHECK(layout.gatherSamples == 64 && layout.filterSamples == 40);
    CHECK(layout.maxRoughness == 1.0f && layout.TileCount() == 1);

    // 설정이 음수가 아니면 view의 값보다 먼저다. 끈 단계는 반지름이 0이다.
    settings.maxRoughness = 0.0f;
    settings.reconstruction = false;
    settings.spatialFilter = false;
    layout = MakeRadiaReflectionLayout(settings, quality, IntVec2(8, 8));
    CHECK(layout.maxRoughness == 0.0f);
    CHECK(layout.gatherRadius == 0.0f && layout.filterRadius == 0.0f);

    CHECK(MakeRadiaReflectionLayout(settings, quality, IntVec2(0, 8)).IsEmpty());
}

} // namespace radia_reflection_layout_tests_file
