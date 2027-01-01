// 지형 spline의 메시를 저장하고 쿠킹해 셀마다 올리는 시험이다(Docs/Design/Terrain 8.13.9절): 길의
// 메시는 자기 칸의 셀에 쿠킹한 충돌과 함께 들고, spline 데이터는 쿠킹에 없다. 게임 World의 에셋에서
// 메시의 상자를 읽는 TerrainSplineWorldMeshBoxes와 에디터 패키지에서 읽는
// TerrainPackageSplineMeshBoxes도 함께 본다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA
#include "../../MeshComponentCook/Tests/StaticMeshPackageTestSupport.h"
#include "TerrainLevelCookTestSupport.h"
#include "TerrainSplineUpdateTestSupport.h"
#include "TerrainTestSplineMeshBoxes.h"

#include <Base/InitializerList.h>
#include <LevelAssets/LevelComponentData.h>
#include <MeshComponentCook/SplineMeshCollisionCooker.h>
#include <MeshTools/StaticMeshCook.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.generated.h>
#include <Terrain/Splines/TerrainSplineMeshesActor.h>
#include <Terrain/Splines/TerrainSplinesComponent.h>
#include <TargetProfiles/TargetProfile.h>
#include <TerrainTools/Spline/TerrainPackageSplineMeshBoxes.h>
#include <TerrainTools/Spline/TerrainSplineEdit.h>
#include <TerrainTools/Spline/TerrainSplineMeshOutcome.h>
#include <TerrainTools/Spline/TerrainSplineMeshUpdate.h>
#include <TerrainTools/Spline/TerrainSplineWorldMeshBoxes.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::test::terrain_level_spline_mesh_cook_tests_file {

using namespace rocks::test::terrain_level_cook;
using namespace rocks::test::spline_mesh_cook;
using namespace rocks::test::terrain_spline;

namespace {

// 가로 네 component를 둘씩 region 둘로 나눈다. 지형 가운데가 x = 0이라 왼쪽 region의 셀은 -1번,
// 오른쪽은 0번 칸이다.
constexpr LevelTerrainShape CellShape{4, 2, 2, 1500, 750.0};
constexpr usize CellCount = 2;
constexpr int64 CellColumns[CellCount] = {-1, 0};
constexpr uint64 RoadMeshId = 0x5710;
constexpr uint64 MissingMeshId = 0x5711;
// 길은 지형보다 높이 뜬 평평한 직선이다. 길이 100인 메시가 칸마다 열 놓인다(segment
// 하나의 상한이 스물이다).
constexpr double RoadHalfLength = 1000.0;
constexpr double RoadHeight = 8000.0;
constexpr usize RoadPiecesPerCell = 10;
// 칸마다 메시 사이가 아닌 길 위의 점이다.
constexpr double RoadPoints[CellCount][2] = {{-930.0, -70.0}, {40.0, 970.0}};
// 메시(BuildQuad)의 가운데와 반이다.
constexpr Vec3d QuadCenter(QuadSide * 0.5, QuadSide * 0.5, 0.0);
constexpr double BoxTolerance = 1.0e-3;

// 길의 메시를 쿠킹하는 처리기다.
class RoadCookExtension final : public LevelCookExtension {
public:
    explicit RoadCookExtension(Allocator& allocator) noexcept : collision_(allocator) {
    }

    Result<void> Register(LevelCookProcessor& level,
                          CookProcessorTable& processors) noexcept override {
        if (auto registered = RegisterStaticMeshCookProcessors(&mesh_, processors); !registered) {
            return registered;
        }

        return level.AddComponentDataCooker(GeneratedType<SplineMeshComponent>::Id(), collision_);
    }

private:
    StaticMeshCookProcessor mesh_;
    SplineMeshCollisionCooker collision_;
};

// 지형에 길을 놓고 메시를 만들어 저장한 프로젝트다.
struct RoadProject {
    explicit RoadProject(AssetEnv& env, const char* tag) noexcept
        : project(env, tag, CellShape), extension(env.allocator) {
        project.extension = &extension;
        ready = project.ready && AddMesh() && AddRoad() && AddPieces() && project.Save();
    }

    bool AddMesh() noexcept {
        StaticMeshPackageWriter writer(project.env, project.files, "Content/");
        SplineCookMesh road;
        road.id = RoadMeshId;
        PackageReadOptions read;
        read.engineVersion = TestEngineVersion;
        return writer.Add(road) && project.index.Rebuild(project.files, read).IsOk();
    }

    bool AddRoad() noexcept {
        World& world = *project.world;
        auto opened = TerrainSplineEdit::Open(world, project.terrain, nullptr);
        if (!opened) {
            return false;
        }

        TerrainSplineEdit& edit = opened.Value();
        auto toLocal = edit.ComponentToWorld().TryInverse();
        if (!toLocal) {
            return false;
        }

        TerrainSplinePointValues values;
        values.width = static_cast<float>(QuadSide * 0.5);
        for (const double x : {-RoadHalfLength, RoadHalfLength}) {
            values.location =
                toLocal.Value().TransformPoint(Vec3d(x, CellShape.centerY, RoadHeight));
            if (!edit.AddPoint(values)) {
                return false;
            }
        }

        TerrainDiscardChangeSink sink;
        ObjectAccessScope scope(world.Access());
        auto joined = edit.Join(0, 1);
        if (!joined || !edit.Apply(sink)) {
            return false;
        }

        UpdateSpline spline;
        spline.segment = edit.SegmentAt(joined.Value());
        return spline.IsReady() && AddUpdateRoad(world, spline, FixedId(RoadMeshId));
    }

    bool AddPieces() noexcept {
        FakeSplineMeshBoxes boxes;
        boxes.Set(FixedId(RoadMeshId), QuadCenter, Vec3d(QuadCenter.x, QuadCenter.y, 0.0));
        TerrainDiscardChangeSink sink;
        TerrainSplineMeshOutcome outcome;
        ObjectAccessScope scope(project.world->Access());
        return TerrainSplineMeshUpdate::Process(*project.world, project.terrainGuid, boxes, sink,
                                                outcome) &&
               outcome.added == RoadPiecesPerCell * CellCount && outcome.issues.IsEmpty();
    }

    LevelCookProject project;
    RoadCookExtension extension;
    bool ready = false;
};

// 길 위 (x, 가운데)에 아래로 쏜 단순 ray가 맞은 높이다. 맞지 않으면 비어 있다.
Optional<double> RoadHitZ(World& world, double x) noexcept {
    QueryParams params;
    params.traceComplex = false;
    HitResult hit;
    const Vec3d top(x, CellShape.centerY, LevelTraceTop);
    const Vec3d bottom(x, CellShape.centerY, -LevelTraceTop);
    return LineTraceFirst(world, top, bottom, LevelStaticBodies, params, hit)
               ? Optional<double>(hit.impactPoint.z)
               : Optional<double>();
}

// 올라온 칸의 길만 부딪히고, 칸마다 자기 메시만 있는지 본다.
void CheckRoad(LevelCookedGame& game, const bool (&loaded)[CellCount]) noexcept {
    REQUIRE(game.rig.Settle());
    usize expected = 0;
    for (usize cell = 0; cell < CellCount; ++cell) {
        expected += loaded[cell] ? RoadPiecesPerCell : 0;
        for (const double x : RoadPoints[cell]) {
            const Optional<double> z = RoadHitZ(*game.world, x);
            const bool isRoad = z && math::Abs(*z - (RoadHeight + QuadBoxHalfHeight)) < 0.5;
            CHECK(isRoad == loaded[cell]);
        }
    }

    usize pieces = 0;
    usize actors = 0;
    game.world->ForEachActor([&](ObjectHandle actor) noexcept {
        CHECK(TerrainSplinesComponent::Find(*game.world, actor).IsNull());
        CHECK(game.world->With<Actor>(actor, [&](Actor& value) noexcept {
            for (const ObjectHandle component : value.Components()) {
                auto type = game.world->Objects().AcquireType(game.world->Access(), component);
                pieces += type && type.Value().IsA(ObjectTypeIdOf<SplineMeshComponent>()) ? 1 : 0;
            }
        }));
    });
    for (const ObjectHandle actor : game.Subsystem().SplineMeshActors()) {
        ++actors;
        // 출처는 에디터의 것이라 쿠킹에 없다.
        CHECK(game.world->With<TerrainSplineMeshesActor>(
            actor, [](TerrainSplineMeshesActor& value) noexcept {
                CHECK(value.meshes.IsEmpty() && value.terrainGuid == Guid());
            }));
    }

    CHECK(pieces == expected && actors == expected / RoadPiecesPerCell);
}

bool RegisterRoadTypes(AssetEnv& env) noexcept {
    return LevelRegisterTypes(env) && RegisterWorldIntegrationTypes(env.modules).IsOk();
}

} // namespace

// 길은 두 region에 걸친다. 메시마다 쿠킹한 충돌 한 행이 자기 셀에 있고, 셀이 올라와 있는 동안만
// 부딪힌다.
TEST(TerrainTools_LevelCellsCarrySplineMeshes) {
    AssetEnv env;
    REQUIRE(RegisterRoadTypes(env));
    TerrainTestLogs logs;
    RoadProject road(env, "terrain-level-spline-meshes");
    REQUIRE(road.ready && road.project.Cook("Windows", false));
    LevelCookedGame game(env);
    REQUIRE(game.Start(road.project, "Windows", 1));
    CHECK(game.WithLevelAsset([&env](const LevelAsset& asset) noexcept {
        const auto rowsOf = [](const Array<LevelComponentData>& rows) noexcept {
            usize count = 0;
            for (const LevelComponentData& row : rows) {
                count += row.type == GeneratedType<SplineMeshComponent>::Id() ? 1 : 0;
            }

            return count;
        };
        CHECK(rowsOf(asset.componentData) == 0 && asset.streamingCells.Size() == CellCount);
        for (usize index = 0; index < asset.streamingCells.Size(); ++index) {
            StreamingCellRecord cell(env.allocator);
            CHECK(ReadStreamingCell(asset.streamingCells, index, cell).IsOk());
            CHECK(rowsOf(cell.componentData) == RoadPiecesPerCell);
        }
    }));

    CheckRoad(game, {false, false});
    LoadedLevel left;
    LoadedLevel right;
    REQUIRE(game.LoadCell(CellColumns[1], 0, right));
    CheckRoad(game, {false, true});
    REQUIRE(game.LoadCell(CellColumns[0], 0, left));
    CheckRoad(game, {true, true});
    REQUIRE(game.Unload(right));
    CheckRoad(game, {true, false});
    REQUIRE(game.LoadCell(CellColumns[1], 0, right));
    CheckRoad(game, {true, true});
    REQUIRE(game.Unload(left) && game.Unload(right));
    CheckRoad(game, {false, false});
    CHECK(logs.Errors() == 0 && logs.ToolErrors() == 0);
}

// 상자는 World의 에셋에서 읽는다. 처음에는 읽는 중이고, 다 읽으면 ReadySerial이 오른다. 기다려도
// 되면 바로 준다. 실패는 다시 하라고 할 때까지 그대로다.
TEST(TerrainTools_SplineWorldMeshBoxesReadAssets) {
    AssetEnv env;
    REQUIRE(RegisterRoadTypes(env));
    RoadProject road(env, "terrain-spline-world-boxes");
    REQUIRE(road.ready && road.project.Cook("Windows", false));
    LevelCookedGame game(env);
    REQUIRE(game.Start(road.project, "Windows", 1));
    const auto meshOf = [&](uint64 id) noexcept {
        SoftObjectRef<StaticMesh> mesh(env.allocator);
        CHECK(mesh.TryAssign(FixedId(id), StringView()));
        return mesh;
    };
    const SoftObjectRef<StaticMesh> mesh = meshOf(RoadMeshId);
    const SoftObjectRef<StaticMesh> missing = meshOf(MissingMeshId);
    const auto isQuad = [](const Result<ComponentBounds>& bounds) noexcept {
        return bounds && (bounds.Value().origin - QuadCenter).Length() < BoxTolerance &&
               math::Abs(bounds.Value().boxExtent.x - QuadCenter.x) < BoxTolerance &&
               math::Abs(bounds.Value().boxExtent.y - QuadCenter.y) < BoxTolerance;
    };

    {
        // 에셋을 읽는 곳이 없는 World다.
        TerrainSplineWorldMeshBoxes boxes(*road.project.world);
        CHECK(boxes.Find(mesh).Error() == ErrorCode::DependencyFailed);
    }

    REQUIRE(!game.rig.IsLoaded(RoadMeshId));
    {
        // 읽는 도중에 없어져도 늦은 통지가 건드리지 않는다.
        TerrainSplineWorldMeshBoxes gone(*game.world);
        CHECK(gone.Find(mesh).Error() == ErrorCode::NotReady);
    }

    TerrainSplineWorldMeshBoxes boxes(*game.world);
    CHECK(boxes.Find(mesh).Error() == ErrorCode::NotReady);
    CHECK(boxes.Find(mesh).Error() == ErrorCode::NotReady && boxes.ReadySerial() == 0);
    REQUIRE(game.rig.Settle());
    CHECK(boxes.ReadySerial() == 1 && isQuad(boxes.Find(mesh)));

    const AssetId others[] = {FixedId(MissingMeshId)};
    const AssetId packages[] = {FixedId(RoadMeshId)};
    CHECK(!boxes.PackagesChanged(others) && isQuad(boxes.Find(mesh)));
    CHECK(boxes.PackagesChanged(packages));
    boxes.SetBlocking(true);
    CHECK(isQuad(boxes.Find(mesh)));

    const auto refused = boxes.Find(missing);
    REQUIRE(!refused);
    CHECK(refused.Error() != ErrorCode::NotReady);
    CHECK(boxes.Find(missing).Error() == refused.Error());
    boxes.Retry();
    CHECK(boxes.Find(missing).Error() == refused.Error() && isQuad(boxes.Find(mesh)));
    boxes.SetBlocking(false);
}

// 에디터 패키지로 답하는 상자는 쿠킹한 메시를 읽은 World의 답과 같고 늘 바로 나온다. 이미 놓은 길을
// 이 상자로 다시 계산해도 바뀌는 것이 없다.
TEST(TerrainTools_SplinePackageMeshBoxesMatchCookedAssets) {
    AssetEnv env;
    REQUIRE(RegisterRoadTypes(env));
    RoadProject road(env, "terrain-spline-package-boxes");
    REQUIRE(road.ready && road.project.Cook("Windows", false));
    const auto meshOf = [&](uint64 id) noexcept {
        SoftObjectRef<StaticMesh> mesh(env.allocator);
        CHECK(mesh.TryAssign(FixedId(id), StringView()));
        return mesh;
    };
    const SoftObjectRef<StaticMesh> mesh = meshOf(RoadMeshId);
    TargetProfile profile(env.allocator);
    REQUIRE(profile.id.TryAssign("Windows"));
    TerrainPackageSplineMeshBoxes boxes(road.project.set, profile);
    const auto measured = boxes.Find(mesh);
    REQUIRE(measured);
    CHECK(boxes.ReadySerial() == 0);
    {
        LevelCookedGame game(env);
        REQUIRE(game.Start(road.project, "Windows", 1));
        TerrainSplineWorldMeshBoxes cooked(*game.world);
        cooked.SetBlocking(true);
        const auto expected = cooked.Find(mesh);
        REQUIRE(expected);
        CHECK(measured.Value().origin == expected.Value().origin);
        CHECK(measured.Value().boxExtent == expected.Value().boxExtent);
        CHECK(measured.Value().sphereRadius == expected.Value().sphereRadius);
    }

    {
        // World의 콜백 안처럼 다른 Registry의 접근 범위에서 부른다.
        ObjectAccessScope scope(road.project.world->Access());
        TerrainDiscardChangeSink sink;
        TerrainSplineMeshOutcome outcome;
        REQUIRE(boxes.PackagesChanged({}));
        REQUIRE(TerrainSplineMeshUpdate::Process(*road.project.world, road.project.terrainGuid,
                                                 boxes, sink, outcome));
        CHECK(outcome.issues.IsEmpty() && !outcome.isWaiting);
        CHECK(outcome.added == 0 && outcome.changed == 0 && outcome.removed == 0);
    }

    // 답과 실패를 적어 둔다. 바뀐 패키지의 것과, 다시 하라고 하면 실패만 버린다.
    const AssetId others[] = {FixedId(MissingMeshId)};
    const AssetId packages[] = {FixedId(RoadMeshId)};
    CHECK(!boxes.PackagesChanged(others) && boxes.PackagesChanged(packages));
    CHECK(!boxes.PackagesChanged(packages) && boxes.Find(mesh));
    const SoftObjectRef<StaticMesh> missing = meshOf(MissingMeshId);
    CHECK(boxes.Find(missing).Error() == ErrorCode::NotFound);
    boxes.Retry();
    CHECK(!boxes.PackagesChanged(others) && boxes.PackagesChanged(packages));
    CHECK(boxes.Find(meshOf(LevelId)).Error() == ErrorCode::TypeMismatch);
}

} // namespace rocks::test::terrain_level_spline_mesh_cook_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
