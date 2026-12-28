// 새 지형 화면의 크기 계산 시험이다(Docs/Design/Terrain 7.9.6절): component 수 자르기, 해상도와
// component 수의 왕복, 월드 채우기, scale 규칙.
#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <Terrain/TerrainSizing.h>
#include <TestSupport/Test.h>
#include <World/WorldSettingsValues.h>

#include "../Private/Tools/TerrainNewSizing.h"

namespace rocks::test::terrain_editor::new_sizing_tests_file {

TEST(TerrainNewSizing_ClampsComponents) {
    const TerrainSizing wide{.subsectionSizeQuads = 255,
                             .numSubsections = 2,
                             .componentCountX = 200,
                             .componentCountY = -3};
    const TerrainSizing clamped = TerrainNewSizing::Clamped(wide);
    CHECK(clamped.componentCountX == TerrainSizing::MaxComponentCount(510));
    CHECK(clamped.componentCountY == 1);
    CHECK(clamped.subsectionSizeQuads == 255 && clamped.numSubsections == 2);
    CHECK(clamped.Validate());
    // 상한 안의 값은 그대로다.
    const TerrainSizing usual = TerrainNewSizing::Clamped(TerrainSizing{});
    CHECK(usual.componentCountX == TerrainSizing::DefaultComponentCount);
}

TEST(TerrainNewSizing_ResolutionRoundTrip) {
    for (const int32 subsection : {7, 15, 31, 63, 127, 255}) {
        for (const int32 count : {1, 2}) {
            const int32 quads = subsection * count;
            const int32 most = TerrainSizing::MaxComponentCount(quads);
            for (int32 components = 1; components <= most; ++components) {
                // 화면이 보이는 해상도(정점 수)를 그대로 넣으면 수가 바뀌지 않는다. component가 1
                // quad 넘게 크므로 정점 하나는 나눗셈에서 사라진다.
                CHECK(TerrainNewSizing::ComponentsFor(components * quads + 1, quads) == components);
            }

            CHECK(TerrainNewSizing::ComponentsFor(TerrainNewSizing::MinResolution, quads) == 1);
            CHECK(TerrainNewSizing::ComponentsFor(TerrainNewSizing::MaxResolution, quads) == most);
            CHECK(TerrainNewSizing::ComponentsFor(2 * quads - 1, quads) == 1);
        }
    }
}

TEST(TerrainNewSizing_FillsWorld) {
    // 가장 작은 칸은 int32로 셀 수 없는 수가 필요하다. 그래도 상한이다.
    const TerrainSizing small{
        .subsectionSizeQuads = 7, .numSubsections = 1, .componentCountX = 1, .componentCountY = 1};
    const TerrainSizing filled = TerrainNewSizing::FillWorld(small, Vec3d(1.0, 1.0, 1.0));
    const int32 most = TerrainSizing::MaxComponentCount(7);
    CHECK(filled.componentCountX == most && filled.componentCountY == most);
    CHECK(filled.subsectionSizeQuads == 7 && filled.numSubsections == 1);

    // 한 변이 월드의 1/4인 component는 네 개면 덮고, 조금 작으면 다섯이 든다. 부호는 보지 않는다.
    const double quarter = 2.0 * HalfWorldMax / 4.0 / 7.0;
    const TerrainSizing four =
        TerrainNewSizing::FillWorld(small, Vec3d(-quarter, quarter * 0.99, 1.0));
    CHECK(four.componentCountX == 4 && four.componentCountY == 5);
}

TEST(TerrainNewSizing_ScaleRule) {
    const Vec3d scale(100.0, 100.0, 50.0);
    CHECK((TerrainNewSizing::WithScaleAxis(scale, 0, 200.0) == Vec3d(200.0, 200.0, 50.0)));
    CHECK((TerrainNewSizing::WithScaleAxis(scale, 1, -30.0) == Vec3d(-30.0, -30.0, 50.0)));
    CHECK((TerrainNewSizing::WithScaleAxis(scale, 2, 10.0) == Vec3d(100.0, 100.0, 10.0)));
    CHECK((TerrainNewSizing::WithScaleAxis(scale, 0, 0.0) == Vec3d(1.0, 1.0, 50.0)));
    CHECK((TerrainNewSizing::WithScaleAxis(scale, 2, -0.0) == Vec3d(100.0, 100.0, 1.0)));
    const Vec3d mirrored(-100.0, -100.0, -50.0);
    CHECK((TerrainNewSizing::WithScaleAxis(mirrored, 1, 0.0) == Vec3d(-1.0, -1.0, -50.0)));
    CHECK((TerrainNewSizing::WithScaleAxis(mirrored, 2, 0.0) == Vec3d(-100.0, -100.0, -1.0)));
}

} // namespace rocks::test::terrain_editor::new_sizing_tests_file
