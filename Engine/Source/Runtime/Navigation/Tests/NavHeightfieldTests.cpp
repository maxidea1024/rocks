// navmesh heightfield 입력과 아래 채우기 시험이다(Docs/Design/Navigation 11.6절 — World 없음):
// 삼각형으로 편 형상과 같은 tile byte(회전·거울·고르지 않은 scale·기울임·구멍·worker), tile
// 하나씩 다시 짓기 = 전체 빌드, 잘못된 입력 거부, 채우기와 막기. 조각의 칸 범위는
// NavTileRasterTests.cpp가 본다.
#include "NavHeightfieldTestSupport.h"
#include "NavTestGeometry.h"

#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/PlatformMath.h>
#include <Task/WorkerScheduler.h>
#include <World/Physics/BodyShapeElement.h>
#include <string.h>

namespace rocks::test::nav_heightfield_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;

namespace {

// 뜬 판의 높이(cm)와 판·바닥의 한 변 반 크기다.
constexpr double UpperHeight = 400.0;
constexpr double LayerHalf = 1500.0;
// 막는 상자의 반 크기(cm)다.
constexpr double MaskHalf = 400.0;
constexpr uint32 WorkerCount = 3;

// 지형 가운데를 원점에 두는 원소 transform이다(회전은 없다).
Transform Centered() noexcept {
    const double half = -nav_heightfield::FieldLength * 0.5;
    return Transform(Quatd::Identity(), Vec3d(half, half, 0.0), Vec3d::One());
}

Box<double> FieldBounds() noexcept {
    return Bounds(-5000.0, -5000.0, -800.0, 5000.0, 5000.0, 1200.0);
}

bool SameTiles(const NavMesh& left, const NavMesh& right) noexcept {
    SystemAllocator allocator;
    Array<uint8> a(allocator);
    Array<uint8> b(allocator);
    return navigation::AppendTileBytes(left, a) && navigation::AppendTileBytes(right, b) &&
           !a.IsEmpty() && a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

// 같은 heightfield를 샘플로 넣은 형상과 삼각형으로 편 형상이다.
struct FieldPair {
    FieldPair(const SharedPtr<HeightfieldData>& samples, const Transform& toWorld) noexcept {
        BodyShapeElement element = BodyShapeElement::Heightfield(samples);
        element.center = Centered().translation;
        ready = field.AddHeightfield(samples, Centered(), toWorld).IsOk() &&
                AppendBodyElementTriangles(element, toWorld, PhysicsSettings{}, expanded).IsOk();
    }

    NavGeometry field;
    NavGeometry expanded;
    bool ready = false;
};

// 점 위아래 100 cm 안에 navmesh가 있는지다.
bool HasNavAt(NavMesh& navMesh, const Vec3d& point) noexcept {
    return navMesh.ProjectPoint(point, Vec3d(30.0, 30.0, 100.0)).IsOk();
}

// 아래 바닥(z 0)과 그 위의 뜬 판(z UpperHeight)이다. field면 판이 heightfield다.
NavGeometry TwoLayers(bool field, bool fills) noexcept {
    NavGeometry geometry;
    CHECK(AddFloor(geometry, -LayerHalf, -LayerHalf, LayerHalf, LayerHalf, 0.0));
    if (field) {
        CHECK(geometry.AddHeightfield(nav_heightfield::MakeFlat(UpperHeight), Centered(),
                                      Transform::Identity(), fills));
        return geometry;
    }

    const Vec3d a(-LayerHalf, -LayerHalf, UpperHeight);
    const Vec3d b(LayerHalf, -LayerHalf, UpperHeight);
    const Vec3d c(LayerHalf, LayerHalf, UpperHeight);
    const Vec3d d(-LayerHalf, LayerHalf, UpperHeight);
    CHECK(geometry.AddTriangle(a, b, c, fills));
    CHECK(geometry.AddTriangle(a, c, d, fills));
    return geometry;
}

NavMesh BuildLayers(const NavGeometry& geometry) noexcept {
    return nav_test_geometry::BuildDefault(
        geometry, Bounds(-LayerHalf, -LayerHalf, -100.0, LayerHalf, LayerHalf, 800.0));
}

bool RejectsField(const SharedPtr<HeightfieldData>& samples, const Transform& toWorld) noexcept {
    NavGeometry geometry;
    auto added = geometry.AddHeightfield(samples, Transform::Identity(), toWorld);
    return !added && added.Error() == ErrorCode::InvalidArgument && !geometry.HasSurface();
}

} // namespace

TEST(NavHeightfield_MatchesTriangles) {
    // 샘플로 넣은 형상의 tile byte가 삼각형으로 편 형상과 같다.
    // 완만한 언덕과, 걸을 수 없는 비탈이 바닥과 한 칸에서 겹치는 계단이다(겹친 span의 결과는 넣는
    // 차례에 달렸다).
    const SharedPtr<HeightfieldData> surfaces[] = {nav_heightfield::MakeHills(),
                                                   nav_heightfield::MakeSteps()};
    const Transform cases[] = {
        Transform::Identity(),
        Transform(Rotator<double>(0.0, 33.0, 0.0).ToQuaternion(), Vec3d(120.0, -340.0, 25.0),
                  Vec3d::One()),
        // 거울이다.
        Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(-1.0, 1.0, 1.0)),
        // 고르지 않은 scale이다.
        Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(1.3, 0.7, 2.0)),
        // 기울임이다.
        Transform(Rotator<double>(6.0, 20.0, 4.0).ToQuaternion(), Vec3d::Zero(), Vec3d::One())};
    SystemAllocator allocator;
    WorkerScheduler workers(allocator);
    WorkerSchedulerConfig config;
    config.workerCount = WorkerCount;
    REQUIRE(workers.Start(config));
    constexpr usize CaseCount = sizeof(cases) / sizeof(cases[0]);
    for (usize index = 0; index < 2 * CaseCount; ++index) {
        const SharedPtr<HeightfieldData>& samples = surfaces[index / CaseCount];
        REQUIRE(samples);
        const FieldPair pair(samples, cases[index % CaseCount]);
        REQUIRE(pair.ready);
        CHECK(pair.field.TriangleCount() == 0u);
        CHECK(pair.field.HasSurface());
        const NavMesh field = nav_test_geometry::BuildDefault(pair.field, FieldBounds());
        const NavMesh expanded = nav_test_geometry::BuildDefault(pair.expanded, FieldBounds());
        REQUIRE(field.IsValid() && expanded.IsValid());
        CHECK(field.TileCount() > 4u);
        CHECK(SameTiles(field, expanded));

        const Box<double> bounds = FieldBounds();
        auto parallel = NavMeshBuilder::Build(pair.field, Span<const Box<double>>(&bounds, 1),
                                              NavAgentSettings{}, NavMeshGenerationSettings{},
                                              NavAreaTable(), &workers);
        REQUIRE(parallel);
        CHECK(SameTiles(field, parallel.Value()));
    }

    CHECK(workers.Shutdown());
}

TEST(NavHeightfield_HoleHasNoNavMesh) {
    NavGeometry geometry;
    const SharedPtr<HeightfieldData> samples = nav_heightfield::MakeHills();
    REQUIRE(geometry.AddHeightfield(samples, Centered(), Transform::Identity()));
    NavMesh navMesh = nav_test_geometry::BuildDefault(geometry, FieldBounds());
    REQUIRE(navMesh.IsValid());
    CHECK(!HasNavAt(navMesh, Vec3d::Zero()));
    CHECK(HasNavAt(navMesh, Vec3d(1500.0, 1500.0, 60.0)));
}

TEST(NavHeightfield_TileRebuildMatchesFull) {
    // 빈 navmesh의 tile을 하나씩 지으면 전체 빌드와 같다.
    NavGeometry geometry;
    REQUIRE(geometry.AddHeightfield(
        nav_heightfield::MakeHills(), Centered(),
        Transform(Rotator<double>(0.0, 15.0, 0.0).ToQuaternion(), Vec3d::Zero(), Vec3d::One()),
        true));
    REQUIRE(AddFloor(geometry, -2000.0, -2000.0, 2000.0, 2000.0, -300.0));
    REQUIRE(geometry.AddFillMask(
        Box<double>(Vec3d(-MaskHalf, -MaskHalf, -500.0), Vec3d(MaskHalf, MaskHalf, 500.0)),
        Transform::Identity()));
    const NavMesh full = nav_test_geometry::BuildDefault(geometry, FieldBounds());
    NavMesh rebuilt = nav_test_geometry::BuildDefault(NavGeometry(), FieldBounds());
    REQUIRE(full.IsValid() && rebuilt.IsValid());
    CHECK(rebuilt.TileCount() == 0u);
    SystemAllocator allocator;
    Array<NavTileCoord> coords(allocator);
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(rebuilt, coords));
    for (const NavTileCoord coord : coords) {
        auto tile = NavMeshBuilder::BuildTile(rebuilt, coord, geometry);
        REQUIRE(tile);
        NavTileData one[] = {Move(tile.Value())};
        REQUIRE(NavMeshBuilder::CommitTiles(rebuilt, one));
    }

    CHECK(SameTiles(full, rebuilt));
}

TEST(NavHeightfield_RejectsInvalidInput) {
    CHECK(RejectsField({}, Transform::Identity()));
    SharedPtr<HeightfieldData> samples = nav_heightfield::MakeFlat();
    REQUIRE(samples);
    const double nan = platform::PlatformMath::QuietNaN<double>();
    CHECK(RejectsField(samples, Transform(Quatd::Identity(), Vec3d(nan, 0.0, 0.0), Vec3d::One())));

    samples->sampleScale.y = 0.0;
    CHECK(RejectsField(samples, Transform::Identity()));
    samples->sampleScale.y = nav_heightfield::SampleSpacing;
    samples->sampleCount = nav_heightfield::SampleCount - 1;
    CHECK(RejectsField(samples, Transform::Identity()));
    samples->sampleCount = 1;
    CHECK(RejectsField(samples, Transform::Identity()));
    samples->sampleCount = nav_heightfield::SampleCount;
    REQUIRE(samples->cellMaterials.TryResize(3));
    CHECK(RejectsField(samples, Transform::Identity()));

    // 칸 재질이 없으면 구멍이 없다.
    samples->cellMaterials.Clear();
    NavGeometry geometry;
    REQUIRE(geometry.AddHeightfield(samples, Transform::Identity(), Transform::Identity()));
    REQUIRE(geometry.heightfields.Size() == 1u);
    CHECK(!geometry.heightfields[0].IsHole(0, 0));
    CHECK(geometry.heightfields[0].localBounds.max.x == nav_heightfield::FieldLength);

    // 채우기 막기도 잘못된 상자를 거부하고 배열을 그대로 둔다.
    CHECK(!geometry.AddFillMask(Box<double>(Vec3d(1.0, 0.0, 0.0), Vec3d(-1.0, 1.0, 1.0)),
                                Transform::Identity()));
    CHECK(geometry.fillMasks.IsEmpty() && geometry.modifiers.IsEmpty() &&
          geometry.modifierPoints.IsEmpty());
}

TEST(NavHeightfield_FillsUnderneath) {
    // 바닥 위에 뜬 판이다. 끄면 두 층, 켜면 위 층만 남는다. 삼각형과 heightfield가 같다.
    for (int field = 0; field < 2; ++field) {
        NavMesh open = BuildLayers(TwoLayers(field != 0, false));
        NavMesh filled = BuildLayers(TwoLayers(field != 0, true));
        REQUIRE(open.IsValid() && filled.IsValid());
        CHECK(HasNavAt(open, Vec3d::Zero()));
        CHECK(HasNavAt(open, Vec3d(0.0, 0.0, UpperHeight)));
        CHECK(!HasNavAt(filled, Vec3d::Zero()));
        CHECK(HasNavAt(filled, Vec3d(0.0, 0.0, UpperHeight)));
    }
}

TEST(NavHeightfield_FillMaskKeepsCave) {
    // 막은 자리만 아래 층이 남는다: 90° 배수(월드 상자)와 비스듬한 회전(볼록 다각형).
    const double angles[] = {0.0, 90.0, 45.0};
    const Box<double> box(Vec3d(-MaskHalf, -MaskHalf, -50.0), Vec3d(MaskHalf, MaskHalf, 50.0));
    for (const double angle : angles) {
        NavGeometry geometry = TwoLayers(true, true);
        const Transform toWorld(Rotator<double>(0.0, angle, 0.0).ToQuaternion(), Vec3d::Zero(),
                                Vec3d::One());
        REQUIRE(geometry.AddFillMask(box, toWorld));
        CHECK(geometry.modifiers.IsEmpty());
        NavMesh navMesh = BuildLayers(geometry);
        REQUIRE(navMesh.IsValid());
        CHECK(HasNavAt(navMesh, Vec3d::Zero()));
        CHECK(HasNavAt(navMesh, Vec3d(0.0, 0.0, UpperHeight)));
        CHECK(!HasNavAt(navMesh, Vec3d(1000.0, 1000.0, 0.0)));
        // 상자의 모서리 가까이는 45° 돌린 상자 밖이다.
        const bool corner = HasNavAt(navMesh, Vec3d(320.0, 320.0, 0.0));
        CHECK(corner == (angle != 45.0));
    }

    // 빌드 높이 범위에 닿지 않는 상자는 막지 않는다(tile 다시 짓기의 질의와 같다).
    NavGeometry geometry = TwoLayers(true, true);
    REQUIRE(geometry.AddFillMask(
        box, Transform(Quatd::Identity(), Vec3d(0.0, 0.0, 5000.0), Vec3d::One())));
    NavMesh navMesh = BuildLayers(geometry);
    REQUIRE(navMesh.IsValid());
    CHECK(!HasNavAt(navMesh, Vec3d::Zero()));
}

} // namespace rocks::test::nav_heightfield_tests_file
