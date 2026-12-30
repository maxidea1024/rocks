#include <Core/Math/MathUtility.h>
#include <Renderer/RadiaTranslucencyLayout.h>
#include <Renderer/RadiaWorldProbeLayout.h>
#include <TestSupport/Test.h>

// 간접광 볼륨의 격자와 자기 world probe의 설정(Docs/Design/Renderer 37.5p절 3·4)의 시험이다.
using namespace rocks;

namespace radia_translucency_layout_tests_file {

using render::MakeRadiaTranslucencyLayout;
using render::RadiaSettings;
using render::RadiaTranslucencyDepthOfSlice;
using render::RadiaTranslucencyEndDistanceOf;
using render::RadiaTranslucencyJitterOf;
using render::RadiaTranslucencyLayout;
using render::RadiaTranslucencyProbesOf;
using render::RadiaTranslucencySettings;
using render::RadiaTranslucencySliceOfDepth;
using render::RadiaWorldProbeSettings;

TEST(RadiaTranslucencyLayout_CoversTheView) {
    const RadiaTranslucencyLayout layout =
        MakeRadiaTranslucencyLayout(RadiaTranslucencySettings{}, 8000.0f, IntVec2(1920, 1080));
    CHECK(layout.pixelSize == 32);
    // slice = log2(8000 × 0.01 + 1) × 4 = 25.36이다.
    CHECK((layout.cells == IntVec3{60, 34, 26}));
    CHECK((layout.TextureSize() == IntVec2(1560, 68)));
    CHECK(!layout.IsEmpty());

    RadiaTranslucencySettings settings;
    settings.gridPixelSize = 20;
    const RadiaTranslucencyLayout rounded =
        MakeRadiaTranslucencyLayout(settings, 8000.0f, IntVec2(33, 1));
    CHECK(rounded.pixelSize == 32 && rounded.cells.x == 2 && rounded.cells.y == 1);
    CHECK(MakeRadiaTranslucencyLayout(settings, 8000.0f, IntVec2(0, 1080)).IsEmpty());
    CHECK(RadiaTranslucencyLayout{}.IsEmpty());
}

TEST(RadiaTranslucencyLayout_FitsTheTextureLimit) {
    RadiaTranslucencySettings settings;
    settings.gridPixelSize = 8;
    const RadiaTranslucencyLayout layout =
        MakeRadiaTranslucencyLayout(settings, 100000.0f, IntVec2(7680, 4320));
    // 8픽셀이면 960 × 40 = 38400이라 칸을 네 배로 키운다.
    CHECK(layout.cells.z == 40);
    CHECK(layout.pixelSize == 32 && layout.cells.x == 240 && layout.cells.y == 135);
}

TEST(RadiaTranslucencyLayout_SlicesFollowTheDepth) {
    CHECK(RadiaTranslucencySliceOfDepth(0.0f) == 0.0f);
    CHECK(math::Abs(RadiaTranslucencySliceOfDepth(100.0f) - 4.0f) < 1.0e-4f);
    CHECK(math::Abs(RadiaTranslucencySliceOfDepth(300.0f) - 8.0f) < 1.0e-4f);
    CHECK(math::Abs(RadiaTranslucencyDepthOfSlice(8.0f) - 300.0f) < 1.0e-2f);
    for (float slice = 0.25f; slice < 40.0f; slice += 0.75f) {
        const float again = RadiaTranslucencySliceOfDepth(RadiaTranslucencyDepthOfSlice(slice));
        CHECK(math::Abs(again - slice) < 1.0e-3f);
    }
}

TEST(RadiaTranslucencyLayout_EndFollowsTheTraceDistance) {
    RadiaTranslucencySettings settings;
    CHECK(RadiaTranslucencyEndDistanceOf(settings, 20000.0f) == 8000.0f);
    CHECK(RadiaTranslucencyEndDistanceOf(settings, 40000.0f) == 16000.0f);
    // 배율은 0.1에서 100까지, 결과는 100000 cm까지다.
    CHECK(math::Abs(RadiaTranslucencyEndDistanceOf(settings, 100.0f) - 800.0f) < 1.0e-2f);
    CHECK(RadiaTranslucencyEndDistanceOf(settings, 1.0e9f) == 100000.0f);
    settings.endDistance = 0.0f;
    CHECK(RadiaTranslucencyEndDistanceOf(settings, 20000.0f) == 1.0f);
}

TEST(RadiaTranslucencyLayout_ProbesCoverTheVolume) {
    RadiaSettings settings;
    settings.worldProbe.keepFrames = 5;
    settings.worldProbe.spatialFilter = false;
    // clipmap의 반경은 2500, 5000, 10000이다.
    const RadiaWorldProbeSettings probes = RadiaTranslucencyProbesOf(settings, 8000.0f);
    CHECK(probes.enabled && probes.clipmaps == 3);
    CHECK(probes.clipmapExtent == 2500.0f && probes.clipmapScale == 2.0f);
    CHECK(probes.gridResolution == 24 && probes.probeResolution == 8);
    CHECK(probes.atlasResolution == 128 && probes.traceBudget == 100);
    CHECK(probes.reprojectionRadius == 10.0f);
    // 나머지는 화면 probe의 설정이다.
    CHECK(probes.keepFrames == 5 && !probes.spatialFilter);
    CHECK(RadiaTranslucencyProbesOf(settings, 1000.0f).clipmaps == 1);
    CHECK(RadiaTranslucencyProbesOf(settings, 100000.0f).clipmaps == 6);

    settings.translucency.worldProbe = false;
    settings.translucency.probeClipmapScale = 1.0f;
    const RadiaWorldProbeSettings flat = RadiaTranslucencyProbesOf(settings, 8000.0f);
    // 커지지 않는 clipmap은 끝을 덮지 못한다. 상한에서 멈춘다.
    CHECK(!flat.enabled && flat.clipmaps == render::RadiaWorldProbeClipmapLimit);
}

TEST(RadiaTranslucencyLayout_JitterStaysInTheCell) {
    RadiaTranslucencySettings settings;
    Vec3 sum(0.0f, 0.0f, 0.0f);
    for (uint64 frame = 0; frame < 1024; ++frame) {
        const Vec3 at = RadiaTranslucencyJitterOf(settings, frame);
        CHECK(at.x >= 0.0f && at.x < 1.0f && at.y >= 0.0f && at.y < 1.0f && at.z >= 0.0f &&
              at.z < 1.0f);
        CHECK(at == RadiaTranslucencyJitterOf(settings, frame + 1024));
        sum = sum + at;
    }

    CHECK(math::Abs(sum.x / 1024.0f - 0.5f) < 0.01f);
    CHECK(math::Abs(sum.y / 1024.0f - 0.5f) < 0.01f);
    CHECK(math::Abs(sum.z / 1024.0f - 0.5f) < 0.01f);

    const Vec3 center(0.5f, 0.5f, 0.5f);
    settings.jitter = false;
    CHECK(RadiaTranslucencyJitterOf(settings, 7) == center);
    settings.jitter = true;
    settings.temporal = false;
    CHECK(RadiaTranslucencyJitterOf(settings, 7) == center);
}

} // namespace radia_translucency_layout_tests_file
