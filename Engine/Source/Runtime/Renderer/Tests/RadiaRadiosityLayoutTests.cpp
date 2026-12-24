#include <Renderer/RadiaRadiosityLayout.h>
#include <TestSupport/Test.h>

// surface cache 간접광의 probe와 광선이 놓이는 자리(Docs/Design/Renderer 37.5k절 3)의 시험이다.
using namespace rocks;

namespace radia_radiosity_layout_tests_file {

using render::MakeRadiaRadiosityLayout;
using render::RadiaRadiosityLayout;
using render::RadiaSettings;

TEST(RadiaRadiosityLayout_Defaults) {
    // 간격 4에 반구 4 × 4면 광선 atlas가 surface cache atlas와 크기가 같고, 타일 하나가 묶음
    // 하나다.
    const RadiaRadiosityLayout layout = MakeRadiaRadiosityLayout(RadiaSettings{}, 4096);
    CHECK((layout == RadiaRadiosityLayout{2, 4}));
    CHECK(layout.IsEnabled());
    CHECK(layout.ProbesPerTileSide() == 2);
    CHECK(layout.BlockSide() == 8);
    CHECK(layout.GroupsPerTile() == 1);
    CHECK(layout.ProbeAtlasSize(4096) == 1024);
    CHECK(layout.RayAtlasSize(4096) == 4096);
}

TEST(RadiaRadiosityLayout_SpacingRoundsUp) {
    RadiaSettings settings;
    const uint32 shifts[] = {0, 1, 2, 2, 3, 3, 3, 3, 3};
    for (uint32 spacing = 1; spacing <= 9; ++spacing) {
        settings.radiosity.probeSpacing = spacing;
        CHECK(MakeRadiaRadiosityLayout(settings, 2048).spacingShift == shifts[spacing - 1]);
    }

    // 광선 144개(12 × 12)는 묶음 셋이다.
    settings.radiosity.probeSpacing = 4;
    settings.radiosity.probeResolution = 6;
    CHECK(MakeRadiaRadiosityLayout(settings, 2048).GroupsPerTile() == 3);
}

TEST(RadiaRadiosityLayout_ResolutionFitsTheTexture) {
    RadiaSettings settings;
    settings.radiosity.probeSpacing = 1;
    settings.radiosity.probeResolution = 16;
    CHECK(MakeRadiaRadiosityLayout(settings, 1024).resolution == 16);
    CHECK(MakeRadiaRadiosityLayout(settings, 4096).resolution == 4);
    CHECK(MakeRadiaRadiosityLayout(settings, 8192).resolution == 2);
    settings.radiosity.probeResolution = 0;
    CHECK(MakeRadiaRadiosityLayout(settings, 8192).resolution == 1);
}

TEST(RadiaRadiosityLayout_OffHasNoRays) {
    RadiaSettings settings;
    settings.radiosity.enabled = false;
    const RadiaRadiosityLayout layout = MakeRadiaRadiosityLayout(settings, 4096);
    CHECK(!layout.IsEnabled());
    CHECK((layout == RadiaRadiosityLayout{}));
}

TEST(RadiaRadiosityLayout_HistoryLimit) {
    render::RadiaRadiositySettings settings;
    CHECK(render::RadiosityHistoryLimit(settings) == 5);
    settings.maxFrames = 1000;
    CHECK(render::RadiosityHistoryLimit(settings) == 65);
    settings.temporal = false;
    CHECK(render::RadiosityHistoryLimit(settings) == 1);
}

} // namespace radia_radiosity_layout_tests_file
