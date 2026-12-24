#include <Core/Math/MathUtility.h>
#include <Renderer/RadiaProbeLayout.h>
#include <TestSupport/Test.h>

// 화면 probe의 배치(Docs/Design/Renderer 37.5m절 3)의 시험이다.
using namespace rocks;

namespace radia_probe_layout_tests_file {

using render::MakeRadiaProbeLayout;
using render::RadiaProbeLayout;
using render::RadiaProbeSettings;

TEST(RadiaProbeLayout_Defaults) {
    const RadiaProbeLayout layout =
        MakeRadiaProbeLayout(RadiaProbeSettings{}, 1.0f, IntVec2{1920, 1080});
    // 1080 ÷ 16은 67.5라 68줄이고, 더 놓은 probe는 34줄이다.
    CHECK((layout == RadiaProbeLayout{16, 8, 120, 68, 34, 120 * 68 + 120 * 34}));
    CHECK(!layout.IsEmpty() && layout.TileCount() == 8160);
    CHECK((layout.ProbeAtlasSize() == IntVec2{120, 102}));
    CHECK((layout.RayAtlasSize() == IntVec2{960, 816}));
    CHECK((layout.IrradianceAtlasSize() == IntVec2{1200, 1020}));
    CHECK(layout.MaxRays() == uint64{12240} * 64);
}

TEST(RadiaProbeLayout_QualityChangesTheRays) {
    const RadiaProbeSettings settings;
    const IntVec2 size{640, 480};
    CHECK(MakeRadiaProbeLayout(settings, 0.0f, size).rays == 4);
    CHECK(MakeRadiaProbeLayout(settings, 0.25f, size).rays == 4);
    // 2의 거듭제곱으로 올린다.
    CHECK(MakeRadiaProbeLayout(settings, 2.0f, size).rays == 16);
    CHECK(MakeRadiaProbeLayout(settings, 4.0f, size).rays == 16);
    CHECK(MakeRadiaProbeLayout(settings, 100.0f, size).rays == 16);
    CHECK(MakeRadiaProbeLayout(settings, 5.9f, size).tileSize == 16);
    CHECK(MakeRadiaProbeLayout(settings, 6.0f, size).tileSize == 8);
}

TEST(RadiaProbeLayout_ClampsTheTile) {
    RadiaProbeSettings settings;
    settings.downsample = 1;
    CHECK(MakeRadiaProbeLayout(settings, 8.0f, IntVec2{64, 64}).tileSize == 4);
    settings.downsample = 1000;
    CHECK(MakeRadiaProbeLayout(settings, 1.0f, IntVec2{64, 64}).tileSize == 64);
}

TEST(RadiaProbeLayout_AtlasFitsTheTexture) {
    RadiaProbeSettings settings;
    settings.downsample = 4;
    settings.traceResolution = 16;
    const RadiaProbeLayout layout = MakeRadiaProbeLayout(settings, 1.0f, IntVec2{7680, 4320});
    // 폭 7680은 타일 9부터 854 × 18 = 15372 texel이다.
    CHECK(layout.tileSize == 9);
    CHECK(layout.IrradianceAtlasSize().x <= 16384 && layout.IrradianceAtlasSize().y <= 16384);
}

TEST(RadiaProbeLayout_AdaptiveProbes) {
    RadiaProbeSettings settings;
    settings.adaptive = false;
    RadiaProbeLayout layout = MakeRadiaProbeLayout(settings, 1.0f, IntVec2{160, 48});
    CHECK(layout.extraRows == 0 && layout.maxProbes == 30);
    settings.adaptive = true;
    settings.adaptiveFraction = 0.25f;
    layout = MakeRadiaProbeLayout(settings, 1.0f, IntVec2{160, 48});
    // 세 줄의 4분의 1은 한 줄을 잡고, 그 줄의 일곱 칸만 쓴다.
    CHECK(layout.extraRows == 1 && layout.maxProbes == 37);
    settings.adaptiveFraction = 5.0f;
    layout = MakeRadiaProbeLayout(settings, 1.0f, IntVec2{160, 48});
    CHECK(layout.extraRows == 3 && layout.maxProbes == 60);
}

TEST(RadiaProbeLayout_EmptyViewHasNoProbes) {
    const RadiaProbeSettings settings;
    CHECK(MakeRadiaProbeLayout(settings, 1.0f, IntVec2{0, 100}).IsEmpty());
    CHECK((MakeRadiaProbeLayout(settings, 1.0f, IntVec2{100, -1}) == RadiaProbeLayout{}));
    // 타일보다 작은 화면에도 하나는 있다.
    const RadiaProbeLayout tiny = MakeRadiaProbeLayout(settings, 1.0f, IntVec2{3, 2});
    CHECK(tiny.width == 1 && tiny.height == 1 && tiny.maxProbes == 1);
}

TEST(RadiaProbeLayout_JitterCoversTheTile) {
    const RadiaProbeLayout layout =
        MakeRadiaProbeLayout(RadiaProbeSettings{}, 1.0f, IntVec2{64, 64});
    const IntVec2 expected[] = {{0, 0}, {2, 8},   {4, 4},  {6, 12},
                                {8, 2}, {10, 10}, {12, 6}, {14, 14}};
    for (uint32 index = 0; index < render::RadiaProbeSequenceLength; ++index) {
        CHECK(layout.JitterOf(index) == expected[index]);
        CHECK(layout.JitterOf(index + render::RadiaProbeSequenceLength) == expected[index]);
    }

    RadiaProbeSettings settings;
    CHECK(render::RadiaProbeSequenceOf(settings, 11) == 11);
    settings.fixedJitter = 5;
    CHECK(render::RadiaProbeSequenceOf(settings, 11) == 5);
}

TEST(RadiaProbeLayout_RoughBlend) {
    // 줄인 격자의 비율이다. 한 변이 16이면 줄인 것만, 4면 원래 칸만 읽는다.
    CHECK(render::RadiaProbeRoughBlend(4) == 0.0f);
    CHECK(math::Abs(render::RadiaProbeRoughBlend(8) - 0.674f) < 0.002f);
    CHECK(render::RadiaProbeRoughBlend(16) == 1.0f);
}

TEST(RadiaProbeLayout_GatherLimits) {
    using render::RadiaGatherFrameLimit;
    CHECK(render::RadiaGatherJitterWidth(1.0f) == 1.0f);
    CHECK(render::RadiaGatherJitterWidth(3.9f) == 1.0f);
    CHECK(render::RadiaGatherJitterWidth(4.0f) == 0.5f);
    RadiaProbeSettings settings;
    CHECK(RadiaGatherFrameLimit(settings, 1.0f) == 10.0f);
    CHECK(RadiaGatherFrameLimit(settings, 4.0f) == 5.0f);
    // 속도는 0.5와 8 사이로 자른다.
    CHECK(RadiaGatherFrameLimit(settings, 0.0f) == RadiaGatherFrameLimit(settings, 0.5f));
    CHECK(RadiaGatherFrameLimit(settings, 100.0f) == RadiaGatherFrameLimit(settings, 8.0f));
    settings.temporalMaxFrames = 0;
    CHECK(RadiaGatherFrameLimit(settings, 1.0f) == 0.0f);
}

} // namespace radia_probe_layout_tests_file
