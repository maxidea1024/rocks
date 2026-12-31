// 인스턴스 표면의 시험이다(Docs/Design/Navigation 13.7절 — World 없음): 인스턴스마다 삼각형으로 편
// 형상과 같은 tile byte(회전, 거울, 고르지 않은 scale, 여러 원소, 채우기, 칸으로 묶임, worker),
// tile 하나씩 다시 짓기 = 전체 빌드, 형상 없는 tile, 칸 목록, 넘치는 인스턴스와 잘못된 입력.
#include "NavTestGeometry.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavInstancedSurface.h>
#include <Navigation/NavMeshTileBytes.h>
#include <Physics/PhysicsSettings.h>
#include <Task/WorkerScheduler.h>
#include <World/Physics/BodyShapeElement.h>
#include <World/Physics/ConvexHullPoints.h>
#include <string.h>

namespace rocks::test::nav_instanced_surface_tests_file {

using nav_test_geometry::AddFloor;
using nav_test_geometry::Bounds;

namespace {

constexpr double FloorHalf = 3000.0;
constexpr uint32 WorkerCount = 3;

SystemAllocator& TestAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

Box<double> WorldBounds() noexcept {
    return Bounds(-FloorHalf, -FloorHalf, -500.0, FloorHalf, FloorHalf, 1000.0);
}

Transform Place(const Vec3d& location, double yaw = 0.0,
                const Vec3d& scale = Vec3d::One()) noexcept {
    return Transform(Rotator<double>(0.0, yaw, 0.0).ToQuaternion(), location, scale);
}

bool SameTiles(const NavMesh& left, const NavMesh& right) noexcept {
    Array<uint8> a(TestAllocator());
    Array<uint8> b(TestAllocator());
    return navigation::AppendTileBytes(left, a) && navigation::AppendTileBytes(right, b) &&
           !a.IsEmpty() && a.Size() == b.Size() && memcmp(a.Data(), b.Data(), a.Size()) == 0;
}

bool HasNavAt(NavMesh& navMesh, const Vec3d& point) noexcept {
    return navMesh.ProjectPoint(point, Vec3d(30.0, 30.0, 100.0)).IsOk();
}

// elements를 자기 공간의 삼각형으로 편 표면이다. 만들지 못하면 null이다.
SharedPtr<const NavInstancedSurface> MakeSurface(Span<const BodyShapeElement> elements,
                                                 Span<const Transform> instances,
                                                 bool fills = false,
                                                 usize* skipped = nullptr) noexcept {
    NavGeometry shape;
    for (const BodyShapeElement& element : elements) {
        if (!AppendBodyElementTriangles(element, Transform::Identity(), PhysicsSettings{}, shape)) {
            return {};
        }
    }

    Array<Transform> transforms(TestAllocator());
    if (!transforms.TryAppend(instances)) {
        return {};
    }

    auto made = NavInstancedSurface::Create(Move(shape.vertices), Move(shape.indices),
                                            Move(transforms), fills, skipped);
    return made ? made.Value() : SharedPtr<const NavInstancedSurface>();
}

// 바닥 위에 같은 형상을 표면 하나로 놓은 입력과 인스턴스마다 삼각형으로 편 입력이다.
struct SurfacePair {
    SurfacePair(Span<const BodyShapeElement> elements, Span<const Transform> instances,
                bool fills = false) noexcept {
        const SharedPtr<const NavInstancedSurface> surface =
            MakeSurface(elements, instances, fills);
        ready = surface && AddGround(instanced) && AddGround(expanded) &&
                instanced.AddInstancedSurface(surface).IsOk();
        for (usize at = 0; at < instances.Size() && ready; ++at) {
            NavGeometry one;
            for (const BodyShapeElement& element : elements) {
                ready = ready &&
                        AppendBodyElementTriangles(element, instances[at], PhysicsSettings{}, one)
                            .IsOk();
            }

            for (usize index = 0; index + 2 < one.indices.Size() && ready; index += 3) {
                ready = expanded
                            .AddTriangle(one.vertices[one.indices[index]],
                                         one.vertices[one.indices[index + 1]],
                                         one.vertices[one.indices[index + 2]], fills)
                            .IsOk();
            }
        }
    }

    static bool AddGround(NavGeometry& geometry) noexcept {
        return AddFloor(geometry, -FloorHalf, -FloorHalf, FloorHalf, FloorHalf, 0.0);
    }

    // 직렬과 worker 빌드가 모두 편 형상과 같은지다.
    bool Matches(WorkerScheduler& workers) const noexcept {
        const NavMesh left = nav_test_geometry::BuildDefault(instanced, WorldBounds());
        const NavMesh right = nav_test_geometry::BuildDefault(expanded, WorldBounds());
        const Box<double> bounds = WorldBounds();
        auto parallel = NavMeshBuilder::Build(instanced, Span<const Box<double>>(&bounds, 1),
                                              NavAgentSettings{}, NavMeshGenerationSettings{},
                                              NavAreaTable(), &workers);
        return left.IsValid() && right.IsValid() && parallel && left.TileCount() > 4u &&
               SameTiles(left, right) && SameTiles(left, parallel.Value());
    }

    NavGeometry instanced;
    NavGeometry expanded;
    bool ready = false;
};

struct Workers {
    Workers() noexcept : scheduler(TestAllocator()) {
        WorkerSchedulerConfig config;
        config.workerCount = WorkerCount;
        ready = scheduler.Start(config).IsOk();
    }

    ~Workers() {
        CHECK(scheduler.Shutdown());
    }

    WorkerScheduler scheduler;
    bool ready = false;
};

// 한 변 half * 2인 정육면체의 convex 원소다.
SharedPtr<ConvexHullPoints> CubePoints(double half) noexcept {
    auto points = SharedPtr<ConvexHullPoints>::TryMake(TestAllocator(), TestAllocator());
    if (!points) {
        return {};
    }

    constexpr usize Corners = 8;
    for (usize corner = 0; corner < Corners; ++corner) {
        const Vec3d point((corner & 1) != 0 ? half : -half, (corner & 2) != 0 ? half : -half,
                          (corner & 4) != 0 ? half : -half);
        if (!points.Value()->points.TryPushBack(point)) {
            return {};
        }
    }

    return Move(points.Value());
}

// 한 변 side개인 격자 자리다.
bool FillGrid(int side, double spacing, Array<Transform>& out) noexcept {
    const double first = -0.5 * spacing * (side - 1);
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const Vec3d location(first + x * spacing, first + y * spacing, 0.0);
            if (!out.TryPushBack(Place(location, 7.0 * x))) {
                return false;
            }
        }
    }

    return true;
}

} // namespace

TEST(NavInstancedSurface_MatchesExpandedTriangles) {
    // 여러 tile에 걸침, 회전, 거울(한 축·세 축), 고르지 않은 scale, 기울임, 서로 겹침이다.
    Workers workers;
    REQUIRE(workers.ready);
    const Transform instances[] = {Place(Vec3d(-2000.0, -2000.0, 0.0)),
                                   Place(Vec3d(1500.0, -1200.0, 40.0), 33.0),
                                   Place(Vec3d(988.0, 988.0, 0.0), 10.0, Vec3d(-1.0, 1.0, 1.0)),
                                   Place(Vec3d(-1000.0, 1700.0, 0.0), 0.0, Vec3d(-1.2, -0.8, -1.0)),
                                   Place(Vec3d(0.0, 0.0, 0.0), 45.0, Vec3d(6.0, 0.6, 1.3)),
                                   Transform(Rotator<double>(20.0, 15.0, 10.0).ToQuaternion(),
                                             Vec3d(2100.0, 2000.0, 0.0), Vec3d(2.0, 2.0, 0.5)),
                                   Place(Vec3d(2150.0, 1950.0, 0.0), 60.0)};

    const BodyShapeElement box = BodyShapeElement::Box(Vec3d(150.0, 100.0, 120.0));
    BodyShapeElement sphere = BodyShapeElement::Sphere(130.0);
    sphere.center = Vec3d(250.0, 0.0, 30.0);
    BodyShapeElement convex = BodyShapeElement::Convex(CubePoints(90.0));
    convex.center = Vec3d(-60.0, 220.0, 50.0);
    convex.rotation = Rotator<double>(0.0, 25.0, 0.0).ToQuaternion();
    const BodyShapeElement elements[] = {box, sphere, convex};
    for (usize count = 1; count <= 3; ++count) {
        const SurfacePair pair(Span<const BodyShapeElement>(elements, count), instances);
        REQUIRE(pair.ready);
        CHECK(pair.instanced.TriangleCount() == 2u);
        CHECK(pair.Matches(workers.scheduler));
    }
}

TEST(NavInstancedSurface_FillsUnderneath) {
    // 뜬 판의 아래를 채운다. 채우지 않는 판은 두 층이다.
    Workers workers;
    REQUIRE(workers.ready);
    const BodyShapeElement plate[] = {BodyShapeElement::Box(Vec3d(400.0, 400.0, 10.0))};
    const Transform instances[] = {Place(Vec3d(-1200.0, 0.0, 400.0)),
                                   Place(Vec3d(1200.0, 0.0, 400.0), 30.0)};
    for (int fills = 0; fills < 2; ++fills) {
        const SurfacePair pair(plate, instances, fills != 0);
        REQUIRE(pair.ready);
        CHECK(pair.Matches(workers.scheduler));
        NavMesh navMesh = nav_test_geometry::BuildDefault(pair.instanced, WorldBounds());
        for (const Transform& instance : instances) {
            const Vec3d under(instance.translation.x, instance.translation.y, 0.0);
            CHECK(HasNavAt(navMesh, instance.translation));
            CHECK(HasNavAt(navMesh, under) == (fills == 0));
        }
    }
}

TEST(NavInstancedSurface_ManyInstancesUseCells) {
    // 1,024개를 넘으면 칸으로 묶는다. 모든 중심이 한 줄이거나 한 점이어도 된다.
    Workers workers;
    REQUIRE(workers.ready);
    const BodyShapeElement post[] = {BodyShapeElement::Box(Vec3d(20.0, 20.0, 150.0))};
    constexpr int Side = 40;
    constexpr double Spacing = 140.0;
    Array<Transform> grid(TestAllocator());
    Array<Transform> line(TestAllocator());
    Array<Transform> point(TestAllocator());
    REQUIRE(FillGrid(Side, Spacing, grid));
    constexpr int LineCount = 1100;
    for (int at = 0; at < LineCount; ++at) {
        REQUIRE(line.TryPushBack(Place(Vec3d(-2500.0 + 4.0 * at, 300.0, 0.0))));
        REQUIRE(point.TryPushBack(Place(Vec3d(500.0, 300.0, 0.0), 0.05 * at)));
    }

    const Array<Transform>* const sets[] = {&grid, &line, &point};
    for (const Array<Transform>* const instances : sets) {
        const SurfacePair pair(post, instances->View());
        REQUIRE(pair.ready);
        const NavInstancedSurface& surface = *pair.instanced.instancedSurfaces[0];
        CHECK(surface.cells.Size() <= NavMaxInstanceCells);
        CHECK(surface.boxes.Size() == instances->Size());
        CHECK(pair.Matches(workers.scheduler));

        // 모든 인스턴스가 칸 하나에만 들고, 칸 안은 오름차순이며, 칸 상자가 인스턴스를 감싼다.
        Array<uint8> seen(TestAllocator());
        REQUIRE(seen.TryResize(instances->Size()));
        for (uint8& flag : seen) {
            flag = 0;
        }

        usize next = 0;
        for (const NavInstanceCell& cell : surface.cells) {
            CHECK(cell.count != 0u);
            CHECK(cell.first == next);
            for (usize at = cell.first; at < static_cast<usize>(cell.first) + cell.count; ++at) {
                const uint32 instance = surface.cellInstances[at];
                CHECK(at == cell.first || surface.cellInstances[at - 1] < instance);
                CHECK(seen[instance] == 0u);
                seen[instance] = 1;
                const Box<double>& box = surface.boxes[instance];
                CHECK(cell.bounds.min.x <= box.min.x && cell.bounds.min.y <= box.min.y &&
                      cell.bounds.min.z <= box.min.z && cell.bounds.max.x >= box.max.x &&
                      cell.bounds.max.y >= box.max.y && cell.bounds.max.z >= box.max.z);
            }

            next += cell.count;
        }

        CHECK(next == instances->Size());
    }
}

TEST(NavInstancedSurface_TileRebuildMatchesFull) {
    const BodyShapeElement box[] = {BodyShapeElement::Box(Vec3d(200.0, 90.0, 150.0))};
    const Transform instances[] = {Place(Vec3d(-988.0, 0.0, 0.0), 20.0),
                                   Place(Vec3d(900.0, 950.0, 0.0), 0.0, Vec3d(1.0, -2.0, 1.0)),
                                   Place(Vec3d(-1900.0, 1800.0, 200.0))};
    const SurfacePair pair(box, instances);
    REQUIRE(pair.ready);
    const NavMesh full = nav_test_geometry::BuildDefault(pair.instanced, WorldBounds());
    NavMesh rebuilt = nav_test_geometry::BuildDefault(NavGeometry(), WorldBounds());
    REQUIRE(full.IsValid() && rebuilt.IsValid());
    Array<NavTileCoord> coords(TestAllocator());
    REQUIRE(NavMeshBuilder::AppendBoundsTiles(rebuilt, coords));
    for (const NavTileCoord coord : coords) {
        auto tile = NavMeshBuilder::BuildTile(rebuilt, coord, pair.instanced);
        REQUIRE(tile);
        NavTileData one[] = {Move(tile.Value())};
        REQUIRE(NavMeshBuilder::CommitTiles(rebuilt, one));
    }

    CHECK(SameTiles(full, rebuilt));
}

TEST(NavInstancedSurface_EmptyBetweenInstances) {
    // 바닥 없이 멀리 떨어진 인스턴스 둘이다. 사이의 tile은 짓지 않는다.
    const BodyShapeElement plate[] = {BodyShapeElement::Box(Vec3d(200.0, 200.0, 10.0))};
    const Transform instances[] = {Place(Vec3d(-2500.0, -2500.0, 0.0)),
                                   Place(Vec3d(2500.0, 2500.0, 0.0))};
    const SharedPtr<const NavInstancedSurface> surface = MakeSurface(plate, instances);
    REQUIRE(surface);
    CHECK(surface->Touches(Bounds(-2400.0, -2400.0, -50.0, -2300.0, -2300.0, 50.0)));
    CHECK(!surface->Touches(Bounds(-300.0, -300.0, -50.0, 300.0, 300.0, 50.0)));
    CHECK(!surface->Touches(Bounds(-2400.0, -2400.0, 500.0, -2300.0, -2300.0, 600.0)));

    NavGeometry geometry;
    REQUIRE(geometry.AddInstancedSurface(surface));
    CHECK(geometry.HasSurface());
    CHECK(geometry.TriangleCount() == 0u);
    NavMesh navMesh = nav_test_geometry::BuildDefault(geometry, WorldBounds());
    REQUIRE(navMesh.IsValid());
    CHECK(HasNavAt(navMesh, instances[0].translation));
    CHECK(HasNavAt(navMesh, instances[1].translation));
    CHECK(!HasNavAt(navMesh, Vec3d::Zero()));
    CHECK(navMesh.TileCount() <= 8u);
}

TEST(NavInstancedSurface_SkipsInstancesOutOfRange) {
    // 넘치는 인스턴스만 빠지고 나머지는 남는다.
    const BodyShapeElement box[] = {BodyShapeElement::Box(Vec3d(100.0, 100.0, 100.0))};
    const double huge = NumericLimits<double>::Max();
    const Transform instances[] = {Place(Vec3d(-500.0, 0.0, 0.0)),
                                   Place(Vec3d(0.0, 0.0, 0.0), 0.0, Vec3d(huge, 1.0, 1.0)),
                                   Place(Vec3d(huge, 0.0, 0.0)), Place(Vec3d(700.0, 0.0, 0.0))};
    usize skipped = 0;
    const SharedPtr<const NavInstancedSurface> surface =
        MakeSurface(box, instances, false, &skipped);
    REQUIRE(surface);
    CHECK(skipped == 2u);
    REQUIRE(surface->transforms.Size() == 2u);
    CHECK(surface->transforms[1].translation.x == 700.0);
    CHECK(surface->bounds.min.x == -600.0);
    CHECK(surface->bounds.max.x == 800.0);

    // 모두 빠지거나, 인스턴스나 삼각형이 없으면 null이다.
    CHECK(!MakeSurface(box, Span<const Transform>(&instances[1], 2)));
    CHECK(!MakeSurface(box, Span<const Transform>()));
    CHECK(!MakeSurface(Span<const BodyShapeElement>(), instances));
}

TEST(NavInstancedSurface_RejectsBadInput) {
    const auto rejects = [](uint32 last, usize indexCount, double coordinate) noexcept {
        Array<Vec3d> vertices(TestAllocator());
        Array<uint32> indices(TestAllocator());
        Array<Transform> transforms(TestAllocator());
        const Vec3d points[] = {Vec3d::Zero(), Vec3d(100.0, 0.0, 0.0), Vec3d(0.0, coordinate, 0.0)};
        const uint32 numbers[] = {0, 1, last};
        CHECK(vertices.TryAppend(Span<const Vec3d>(points)));
        CHECK(indices.TryAppend(Span<const uint32>(numbers, indexCount)));
        CHECK(transforms.TryPushBack(Transform::Identity()));
        auto made = NavInstancedSurface::Create(Move(vertices), Move(indices), Move(transforms));
        return !made && made.Error() == ErrorCode::InvalidArgument;
    };
    CHECK(!rejects(2, 3, 100.0));
    CHECK(rejects(3, 3, 100.0));
    CHECK(rejects(2, 2, 100.0));
    CHECK(rejects(2, 3, NumericLimits<double>::Max()));

    NavGeometry geometry;
    auto added = geometry.AddInstancedSurface(SharedPtr<const NavInstancedSurface>());
    CHECK(!added && added.Error() == ErrorCode::InvalidArgument);
    CHECK(!geometry.HasSurface());
}

TEST(NavInstancedSurface_SameShapeIgnoresInstances) {
    const BodyShapeElement box[] = {BodyShapeElement::Box(Vec3d(100.0, 100.0, 100.0))};
    const BodyShapeElement tall[] = {BodyShapeElement::Box(Vec3d(100.0, 100.0, 101.0))};
    const Transform one[] = {Place(Vec3d::Zero())};
    const Transform two[] = {Place(Vec3d(50.0, 0.0, 0.0)), Place(Vec3d(900.0, 0.0, 0.0))};
    const SharedPtr<const NavInstancedSurface> first = MakeSurface(box, one);
    const SharedPtr<const NavInstancedSurface> moved = MakeSurface(box, two);
    const SharedPtr<const NavInstancedSurface> filled = MakeSurface(box, one, true);
    const SharedPtr<const NavInstancedSurface> other = MakeSurface(tall, one);
    REQUIRE(first && moved && filled && other);
    CHECK(first->SameShape(*moved));
    CHECK(!first->SameShape(*filled));
    CHECK(!first->SameShape(*other));
}

} // namespace rocks::test::nav_instanced_surface_tests_file
