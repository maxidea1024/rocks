#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Renderer/RadiaWorldProbeLayout.h>
#include <Shared/RadiaWorldProbeLayout.h>
#include <TestSupport/Test.h>

// world probe의 배치와 자리(Docs/Design/Renderer 37.5n절 3·4)의 시험이다.
using namespace rocks;

namespace radia_world_probe_layout_tests_file {

using render::MakeRadiaWorldProbeLayout;
using render::RadiaSettings;
using render::RadiaWorldProbeBudget;
using render::RadiaWorldProbeBudgetOf;
using render::RadiaWorldProbeLayout;
using render::RadiaWorldProbePlacement;

TEST(RadiaWorldProbeLayout_Defaults) {
    const RadiaWorldProbeLayout layout = MakeRadiaWorldProbeLayout(RadiaSettings{}, 8);
    CHECK((layout == RadiaWorldProbeLayout{4, 48, 128, 32, 2500.0f, 2.0f, 0.0625f}));
    CHECK(layout.CellCount() == 4 * 48 * 48 * 48);
    CHECK(layout.MaxProbes() == 16384);
    CHECK((layout.TracedAtlasSize() == IntVec2{4096, 4096}));
    CHECK((layout.RadianceAtlasSize() == IntVec2{4352, 4352}));
    CHECK(math::Abs(layout.CellSize(0) - 5000.0 / 48.0) < 1.0e-9);
    CHECK(math::Abs(layout.CellSize(3) - 8.0 * 5000.0 / 48.0) < 1.0e-9);
    CHECK(math::Abs(layout.StartDistance(1) - layout.CellSize(1) * math::Sqrt(3.0)) < 1.0e-9);
}

TEST(RadiaWorldProbeLayout_ClampsTheSettings) {
    RadiaSettings settings;
    settings.worldProbe.clipmaps = 0;
    settings.worldProbe.gridResolution = 1000;
    settings.worldProbe.atlasResolution = 20;
    settings.worldProbe.probeResolution = 9;
    settings.worldProbe.clipmapScale = 0.5f;
    RadiaWorldProbeLayout layout = MakeRadiaWorldProbeLayout(settings, 8);
    CHECK(layout.clipmaps == 1 && layout.grid == 64);
    CHECK(layout.atlasProbes == 32 && layout.rays == 16);
    CHECK(layout.scale == 1.0f);
    settings.worldProbe.clipmaps = 100;
    CHECK(MakeRadiaWorldProbeLayout(settings, 8).clipmaps == render::RadiaWorldProbeClipmapLimit);
    // 화면 probe보다 성기지 않다.
    settings.worldProbe.probeResolution = 8;
    CHECK(MakeRadiaWorldProbeLayout(settings, 16).rays == 16);
    // 텍스처의 상한을 넘으면 probe를 줄인다.
    settings.worldProbe.atlasResolution = 256;
    settings.worldProbe.probeResolution = 64;
    layout = MakeRadiaWorldProbeLayout(settings, 8);
    CHECK(layout.rays == 64 && layout.atlasProbes == 128);
    CHECK(layout.RadianceAtlasSize().x <= 16384);
}

TEST(RadiaWorldProbeLayout_Budget) {
    RadiaSettings settings;
    const RadiaWorldProbeLayout layout = MakeRadiaWorldProbeLayout(settings, 8);
    // 32 × 32 광선은 온전하면 타일 열여섯, 절반이면 넷이다.
    CHECK((RadiaWorldProbeBudgetOf(settings.worldProbe, layout, 1.0f) ==
           RadiaWorldProbeBudget{600, 600, 2400}));
    CHECK(RadiaWorldProbeBudgetOf(settings.worldProbe, layout, 2.0f).cost == 1200);
    CHECK(RadiaWorldProbeBudgetOf(settings.worldProbe, layout, 0.0f).cost == 300);
    CHECK(RadiaWorldProbeBudgetOf(settings.worldProbe, layout, 100.0f).cost == 2400);
    settings.worldProbe.updateAll = true;
    CHECK((RadiaWorldProbeBudgetOf(settings.worldProbe, layout, 1.0f) ==
           RadiaWorldProbeBudget{65536, 16384, 262144}));
    // 타일이 하나뿐인 probe는 비용 넷마다 타일 하나를 넘지 않는다.
    settings.worldProbe.updateAll = false;
    settings.worldProbe.probeResolution = 8;
    const RadiaWorldProbeLayout small = MakeRadiaWorldProbeLayout(settings, 8);
    CHECK(RadiaWorldProbeBudgetOf(settings.worldProbe, small, 1.0f).tiles >= 100);
}

TEST(RadiaWorldProbePlacement_CoversTheCamera) {
    const RadiaWorldProbeLayout layout = MakeRadiaWorldProbeLayout(RadiaSettings{}, 8);
    // 먼 자리에서도 모서리는 칸의 배수에서 반 칸 어긋난 자리이고, 카메라는 가운데 칸 둘레에 있다.
    const Vec3d cameras[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(-37.0, 912.5, 4000.0),
                             Vec3d(1.0e9, -3.0e8, 12.0)};
    for (const Vec3d& camera : cameras) {
        RadiaWorldProbePlacement placement;
        placement.Update(layout, camera);
        CHECK(placement.Resets() && placement.Number() == 1);
        for (uint32 clipmap = 0; clipmap < layout.clipmaps; ++clipmap) {
            const double size = layout.CellSize(clipmap);
            for (uint32 axis = 0; axis < 3; ++axis) {
                const double at = (camera[axis] - placement.Clipmap(clipmap).corner[axis]) / size;
                CHECK(at >= 24.5 - 1.0e-3 && at <= 25.5 + 1.0e-3);
                CHECK(placement.Clipmap(clipmap).moved[axis] == 0);
            }
        }
    }
}

TEST(RadiaWorldProbePlacement_MovesByCells) {
    RadiaSettings settings;
    settings.worldProbe.clipmapExtent = 240.0f;
    // 첫 clipmap의 칸은 10 cm, 둘째는 20 cm다.
    const RadiaWorldProbeLayout layout = MakeRadiaWorldProbeLayout(settings, 8);
    RadiaWorldProbePlacement placement;
    placement.Update(layout, Vec3d(5.0, 5.0, 5.0));
    const Vec3d corner = placement.Clipmap(0).corner;
    placement.Update(layout, Vec3d(9.0, 5.0, 5.0));
    CHECK(!placement.Resets() && placement.Number() == 2);
    CHECK(placement.Clipmap(0).moved[0] == 0 && placement.Clipmap(0).corner == corner);
    placement.Update(layout, Vec3d(35.0, -5.0, 5.0));
    const render::RadiaWorldProbeClipmap& first = placement.Clipmap(0);
    CHECK(first.moved[0] == 3 && first.moved[1] == -1 && first.moved[2] == 0);
    CHECK(math::Abs(first.corner.x - corner.x - 30.0) < 1.0e-9);
    const render::RadiaWorldProbeClipmap& second = placement.Clipmap(1);
    CHECK(second.moved[0] == 1 && second.moved[1] == -1 && second.moved[2] == 0);
    // 멀리 뛰면 격자의 한 변에서 자른다(겹치지 않는다).
    placement.Update(layout, Vec3d(1.0e9, -1.0e12, 5.0));
    CHECK(placement.Clipmap(0).moved[0] == 48 && placement.Clipmap(0).moved[1] == -48);
    CHECK(!placement.Resets());
}

TEST(RadiaWorldProbePlacement_StartsOver) {
    RadiaSettings settings;
    RadiaWorldProbeLayout layout = MakeRadiaWorldProbeLayout(settings, 8);
    RadiaWorldProbePlacement placement;
    CHECK(placement.Number() == 0 && !placement.Resets());
    placement.Update(layout, Vec3d(0.0, 0.0, 0.0));
    placement.Update(layout, Vec3d(500.0, 0.0, 0.0));
    CHECK(placement.Number() == 2);
    // 배치나 저장하는 노출이 바뀌면 옛 빛을 쓸 수 없다.
    settings.cachedExposure = 3.0f;
    layout = MakeRadiaWorldProbeLayout(settings, 8);
    placement.Update(layout, Vec3d(1000.0, 0.0, 0.0));
    CHECK(placement.Resets() && placement.Layout() == layout);
    CHECK(placement.Clipmap(0).moved[0] == 0);
    placement.Update(layout, Vec3d(1000.0, 0.0, 0.0));
    CHECK(!placement.Resets());
    placement.Invalidate();
    placement.Update(layout, Vec3d(1000.0, 0.0, 0.0));
    CHECK(placement.Resets());
}

TEST(RadiaWorldProbeLayout_TablesHoldTheLimits) {
    CHECK(render::RadiaWorldProbeClipmapLimit == render::RadiaWorldProbeMaxClipmaps);
    // 자리의 번호는 표지 bit와 겹치지 않는다.
    CHECK(render::RadiaWorldProbeMarked == NumericLimits<uint32>::Max() - 1);
    CHECK(256u * 256u <= render::RadiaWorldProbeUnreadable);
}

} // namespace radia_world_probe_layout_tests_file
