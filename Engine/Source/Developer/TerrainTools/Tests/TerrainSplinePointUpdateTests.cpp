// 메시가 있는 점이 지형을 깎고 칠하는 시험이다(Docs/Design/Terrain 8.13.2절, 8.13.9절): socket
// 사이의 높이와 칠, 메시가 없는 점, 옵션 끔, 점 위를 덮는 segment.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include <Base/InitializerList.h>
#include <Terrain/Edit/TerrainEditLayerData.h>
#include <Terrain/Edit/TerrainEditLayerWeights.h>
#include <TerrainTools/Edit/TerrainDiscardChangeSink.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/Spline/TerrainSplineLayerUpdate.h>
#include <TerrainTools/Spline/TerrainSplineUpdateOutcome.h>
#include <TerrainTools/World/TerrainCreateTargetLayer.h>
#include <TerrainTools/World/TerrainTargetLayerOps.h>

#include "../../../Runtime/Terrain/Tests/TerrainSplineSocketTestSupport.h"
#include "TerrainSplineUpdateTestSupport.h"

namespace rocks::test::terrain_spline_point_update_tests_file {

using namespace rocks::test::terrain_edit_layer_ops;
using namespace rocks::test::terrain_spline;

namespace {

constexpr double PointUpdateHeight = 100.0;
constexpr double PointUpdateRoad = 40.0;
constexpr int32 PointUpdateRow = 30;
constexpr double PointUpdateReach = 6.0;

constexpr usize PointUpdateIndex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y) * OpsSide + static_cast<usize>(x);
}

TerrainSplinePointValues PointUpdateValues(double x, double z) noexcept {
    TerrainSplinePointValues values;
    values.location = Vec3d(x, static_cast<double>(PointUpdateRow), z);
    values.width = UpdateHalfWidth;
    values.sideFalloff = UpdateFalloff;
    values.endFalloff = 0.0f;
    return values;
}

// (30, 30)의 교차로에서 서쪽과 동쪽으로 길이 나가는 지형이다. 교차로와 길의 높이가 다르다.
struct PointUpdateScene {
    PointUpdateScene() noexcept {
        if (!scene.ready) {
            return;
        }

        const TerrainCreateTargetLayer targets[] = {
            {.name = scene.fixture.Intern("Grass"), .layerInfo = OpsGrass}};
        TerrainSplineMeshInfo info;
        const bool isFilled =
            info.sockets
                .TryPushBack(SplineTestSocket(scene.fixture.Intern("East"),
                                              Vec3d(PointUpdateReach, 0.0, 0.0), 0.0))
                .IsOk() &&
            info.sockets
                .TryPushBack(SplineTestSocket(scene.fixture.Intern("West"),
                                              Vec3d(-PointUpdateReach, 0.0, 0.0), 180.0))
                .IsOk();
        ready = isFilled && meshes.Set(SplineCrossing, Move(info)) &&
                AddTerrainTargetLayers(scene.GetWorld(), scene.owner, targets).IsOk() && AddRoads();
    }

    bool AddRoads() noexcept {
        return Change([](TerrainSplineEdit& edit) noexcept {
            TerrainSplinePointValues crossing = PointUpdateValues(30.0, PointUpdateHeight);
            return SetSplineTestMesh(crossing, SplineCrossing) && edit.AddPoint(crossing) &&
                   edit.AddPoint(PointUpdateValues(5.0, PointUpdateRoad)) &&
                   edit.AddPoint(PointUpdateValues(55.0, PointUpdateRoad)) && edit.Join(1, 0) &&
                   edit.Join(0, 2);
        });
    }

    // spline을 고치고 layer를 갱신한다.
    template <class Edit>
    bool Change(const Edit& change) noexcept {
        TerrainDiscardChangeSink sink;
        auto opened = TerrainSplineEdit::Open(scene.GetWorld(), scene.owner, &meshes);
        return opened && change(opened.Value()) && opened.Value().Apply(sink) &&
               TerrainSplineLayerUpdate::Process(scene.GetWorld(), OpsTerrainGuid(), modulation,
                                                 outcome);
    }

    // 교차로 점의 값을 고친다.
    template <class Edit>
    bool ChangePoint(const Edit& change) noexcept {
        return Change([&](TerrainSplineEdit& edit) noexcept {
            TerrainSplinePointValues values = edit.Network().points[0];
            return change(values) && edit.SetPoint(0, values) && edit.SetConnections(0, false);
        });
    }

    TerrainEditLayerData Layer() noexcept {
        return scene.Entry(scene.component, OpsSplines);
    }

    bool HasHeight(int32 x, int32 y, double height) noexcept {
        const TerrainEditLayerData layer = Layer();
        return layer.heights.Size() == OpsVertices &&
               IsSplineHeight(layer.heights[PointUpdateIndex(x, y)], height);
    }

    // 정점의 아래 결과가 남는 비율이다. layer에 높이가 없으면 1이다.
    uint16 AlphaAt(int32 x, int32 y) noexcept {
        const TerrainEditLayerData layer = Layer();
        return layer.heightAlpha.Size() == OpsVertices ? layer.heightAlpha[PointUpdateIndex(x, y)]
                                                       : uint16{0xFFFF};
    }

    OpsScene scene;
    TerrainFakeSplineMeshes meshes;
    UpdateModulation modulation;
    TerrainSplineUpdateOutcome outcome;
    bool ready = false;
};

} // namespace

// socket 사이는 점의 높이다. 높이를 끄면 그 자리만 비고 길은 그대로다.
TEST(Terrain_SplineUpdateFillsPointWithMesh) {
    PointUpdateScene scene;
    REQUIRE(scene.ready);
    for (int32 x = 26; x <= 34; ++x) {
        CHECK(scene.HasHeight(x, PointUpdateRow, PointUpdateHeight));
        CHECK(scene.HasHeight(x, PointUpdateRow + 2, PointUpdateHeight));
    }

    const uint16 filled = scene.AlphaAt(30, PointUpdateRow);
    const uint16 empty = scene.AlphaAt(30, 5);
    CHECK(filled != empty);
    CHECK(scene.AlphaAt(6, PointUpdateRow) == filled);

    REQUIRE(scene.ChangePoint([](TerrainSplinePointValues& values) noexcept {
        values.raisesTerrain = false;
        values.lowersTerrain = false;
        return true;
    }));
    CHECK(scene.AlphaAt(30, PointUpdateRow) == empty);
    CHECK(scene.AlphaAt(15, PointUpdateRow) == filled);
    CHECK(scene.AlphaAt(45, PointUpdateRow) == filled);
}

// 메시를 떼면 두 길이 점까지 이어지고, 점 자신은 아무것도 하지 않는다.
TEST(Terrain_SplineUpdateIgnoresPointWithoutMesh) {
    PointUpdateScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.ChangePoint([&](TerrainSplinePointValues& values) noexcept {
        values.mesh = {};
        values.layerName = scene.scene.fixture.Intern("Grass");
        return true;
    }));
    CHECK(scene.HasHeight(30, PointUpdateRow, PointUpdateHeight));
    CHECK(!scene.HasHeight(26, PointUpdateRow, PointUpdateHeight));
    CHECK(scene.Layer().weights.IsEmpty());
    CHECK(scene.outcome.issues.IsEmpty());
}

// 점의 칠 layer는 socket 사이만 칠한다. 높이를 꺼도 칠한다.
TEST(Terrain_SplineUpdatePaintsPoint) {
    PointUpdateScene scene;
    REQUIRE(scene.ready);
    CHECK(scene.Layer().weights.IsEmpty());
    for (const bool hasHeight : {true, false}) {
        REQUIRE(scene.ChangePoint([&](TerrainSplinePointValues& values) noexcept {
            values.layerName = scene.scene.fixture.Intern("Grass");
            values.raisesTerrain = hasHeight;
            values.lowersTerrain = hasHeight;
            return true;
        }));
        CHECK(scene.modulation.last == OpsGrass);
        const TerrainEditLayerData layer = scene.Layer();
        const TerrainEditLayerWeights* plane = layer.FindWeights(OpsGrass);
        REQUIRE(plane != nullptr);
        CHECK(plane->weights[PointUpdateIndex(30, PointUpdateRow)] == 255);
        CHECK(plane->weights[PointUpdateIndex(26, PointUpdateRow)] == 255);
        CHECK(plane->weights[PointUpdateIndex(20, PointUpdateRow)] == 0);
        CHECK(plane->weights[PointUpdateIndex(40, PointUpdateRow)] == 0);
    }
}

// segment는 점 위를 덮는다.
TEST(Terrain_SplineUpdateDrawsSegmentsOverPoints) {
    PointUpdateScene scene;
    REQUIRE(scene.ready);
    // 셋째 길이 교차로의 가운데를 남북으로 지난다. 두 끝 점에는 메시가 없다.
    REQUIRE(scene.Change([](TerrainSplineEdit& edit) noexcept {
        TerrainSplinePointValues below = PointUpdateValues(30.0, PointUpdateRoad);
        below.location.y = 10.0;
        TerrainSplinePointValues above = PointUpdateValues(30.0, PointUpdateRoad);
        above.location.y = 50.0;
        below.rotation.yaw = 90.0;
        above.rotation.yaw = 90.0;
        return edit.AddPoint(below) && edit.AddPoint(above) && edit.Join(3, 4);
    }));
    CHECK(scene.HasHeight(30, PointUpdateRow, PointUpdateRoad));
    // 길의 감쇠에서는 교차로의 높이와 섞인다.
    CHECK(!scene.HasHeight(26, PointUpdateRow, PointUpdateRoad));
    CHECK(!scene.HasHeight(26, PointUpdateRow, PointUpdateHeight));
}

} // namespace rocks::test::terrain_spline_point_update_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
