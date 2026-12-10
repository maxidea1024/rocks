// navmesh 입력 형상 수집 시험이다(Docs/Design/Navigation 4.6절 NV2d·4.7절): 원소마다 삼각형 수(UE
// 분할 수)와 바깥 감김, 회전·scale·거울 transform, 빠지는 원소(simpleQuery 거짓 삼각형 메시·
// TaperedCapsule·질의 없음), 거부와 되돌림, 상자 윗면 걷기, World 수집(관여·동적 장애물)과
// NavMeshBoundsVolume 경계.
#include "NavTestGeometry.h"

#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavigationModule.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/PlatformMath.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

namespace rocks::test::nav_geometry_export_tests_file {

using nav_test_geometry::Bounds;
using nav_test_geometry::BuildDefault;

namespace {

constexpr double ExportTolerance = 1.0e-6; // cm
constexpr double DegenerateArea = 1.0e-9;  // cm²(극의 퇴화 삼각형)
constexpr usize ConvexCorners = 8;
const Vec3d BoxHalf(50.0, 30.0, 20.0); // cm

Allocator& DataAllocator() noexcept {
    static SystemAllocator allocator;
    return allocator;
}

// first부터 count개 삼각형이 모두 interior 밖을 향하는지 본다(볼록 형상 — 퇴화 삼각형은 뺀다).
bool OutwardFrom(const NavGeometry& geometry, usize first, usize count,
                 const Vec3d& interior) noexcept {
    for (usize triangle = first; triangle < first + count; ++triangle) {
        const Vec3d& a = geometry.vertices[geometry.indices[triangle * 3]];
        const Vec3d& b = geometry.vertices[geometry.indices[triangle * 3 + 1]];
        const Vec3d& c = geometry.vertices[geometry.indices[triangle * 3 + 2]];
        const Vec3d normal = Cross(b - a, c - a);
        if (normal.Length() < DegenerateArea) {
            continue;
        }

        if (Dot(normal, (a + b + c) / 3.0 - interior) <= 0.0) {
            return false;
        }
    }

    return true;
}

bool Export(const BodyShapeElement& element, NavGeometry& geometry,
            const Transform& toWorld = Transform()) noexcept {
    const PhysicsSettings physics;
    return AppendBodyElementTriangles(element, toWorld, physics, geometry).IsOk();
}

SharedPtr<ConvexHullPoints> CubePoints() noexcept {
    auto points = SharedPtr<ConvexHullPoints>::TryMake(DataAllocator(), DataAllocator());
    if (!points) {
        return {};
    }

    bool filled = true;
    for (usize corner = 0; corner < ConvexCorners; ++corner) {
        filled = filled && points.Value()
                               ->points
                               .TryPushBack(Vec3d((corner & 1) != 0 ? 40.0 : -40.0,
                                                  (corner & 2) != 0 ? 40.0 : -40.0,
                                                  (corner & 4) != 0 ? 40.0 : -40.0))
                               .IsOk();
    }

    return filled ? Move(points.Value()) : SharedPtr<ConvexHullPoints>{};
}

SharedPtr<TriangleMeshData> GroundMesh() noexcept {
    auto mesh = SharedPtr<TriangleMeshData>::TryMake(DataAllocator(), DataAllocator());
    if (!mesh) {
        return {};
    }

    const Vec3d corners[] = {Vec3d(0.0, 0.0, 0.0), Vec3d(100.0, 0.0, 0.0), Vec3d(100.0, 100.0, 0.0),
                             Vec3d(0.0, 100.0, 0.0)};
    const uint32 indices[] = {0u, 1u, 2u, 0u, 2u, 3u};
    bool filled = true;
    for (const Vec3d& corner : corners) {
        filled = filled && mesh.Value()->vertices.TryPushBack(corner).IsOk();
    }

    for (const uint32 index : indices) {
        filled = filled && mesh.Value()->indices.TryPushBack(index).IsOk();
    }

    return filled ? Move(mesh.Value()) : SharedPtr<TriangleMeshData>{};
}

class NavExportActor final : public Actor {
    ROCKS_NATIVE_TYPE(NavExportActor, Actor, 0x6e61766578706f72ull, 0x5d21b7c04a9e6f83ull)

public:
    explicit NavExportActor(Allocator& allocator) noexcept : Actor(allocator) {
    }
};

struct Fixture {
    Fixture() noexcept : types(allocator), modules(types, allocator) {
        if (RegisterWorldTypes(modules).IsOk() && RegisterNavigationTypes(modules).IsOk()) {
            auto token = RegisterNativeClass<NavExportActor>(types);
            registered = token.IsOk();
            if (token) {
                actorToken = token.Value();
            }
        }

        WorldDesc desc;
        desc.name = "NavigationExport";
        desc.context = {0x4e415645ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        auto created = UniquePtr<World>::TryMake(allocator, allocator, types, desc);
        if (created) {
            world = Move(created.Value());
        }
    }

    ~Fixture() {
        world.Reset();
        if (registered) {
            CHECK(types.Unregister(actorToken).IsOk());
        }

        CHECK(modules.Unregister().IsOk());
    }

    ObjectHandle AddBox(const Vec3d& location) noexcept {
        auto actor = world->SpawnActor<NavExportActor>();
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<BoxComponent>(actor.Value());
        if (!added) {
            return {};
        }

        auto placed = world->With<BoxComponent>(added.Value(), [&](BoxComponent& box) noexcept {
            return box.SetBoxExtent(BoxHalf).IsOk() && box.SetRelativeLocation(location).IsOk();
        });
        return placed && placed.Value() ? added.Value() : ObjectHandle{};
    }

    SystemAllocator allocator;
    TypeRegistry types;
    ModuleRegistration modules;
    TypeRegistrationToken actorToken{};
    bool registered = false;
    UniquePtr<World> world;
};

} // namespace

TEST(NavExport_PrimitiveCountsAndWinding) {
    NavGeometry geometry;
    REQUIRE(Export(BodyShapeElement::Box(BoxHalf), geometry));
    CHECK(geometry.TriangleCount() == NavExportBoxTriangles);
    CHECK(geometry.vertices.Size() == 8u);
    CHECK(OutwardFrom(geometry, 0, NavExportBoxTriangles, Vec3d::Zero()));

    NavGeometry sphere;
    REQUIRE(Export(BodyShapeElement::Sphere(60.0), sphere));
    CHECK(sphere.TriangleCount() == NavExportRoundTriangles);
    CHECK(OutwardFrom(sphere, 0, NavExportRoundTriangles, Vec3d::Zero()));
    for (const Vec3d& vertex : sphere.vertices) {
        CHECK(math::Abs(vertex.Length() - 60.0) <= ExportTolerance);
    }

    // Rocks halfHeight는 반구 포함이다: 위아래 끝이 ±halfHeight다.
    NavGeometry capsule;
    REQUIRE(Export(BodyShapeElement::Capsule(30.0, 90.0), capsule));
    CHECK(capsule.TriangleCount() == NavExportRoundTriangles);
    CHECK(OutwardFrom(capsule, 0, NavExportRoundTriangles, Vec3d::Zero()));
    double top = -1.0e30;
    double bottom = 1.0e30;
    for (const Vec3d& vertex : capsule.vertices) {
        top = math::Max(top, vertex.z);
        bottom = math::Min(bottom, vertex.z);
    }

    CHECK(math::Abs(top - 90.0) <= ExportTolerance);
    CHECK(math::Abs(bottom + 90.0) <= ExportTolerance);

    NavGeometry cylinder;
    REQUIRE(Export(BodyShapeElement::Cylinder(40.0, 70.0), cylinder));
    CHECK(cylinder.TriangleCount() == NavExportCylinderTriangles);
    CHECK(OutwardFrom(cylinder, 0, NavExportCylinderTriangles, Vec3d::Zero()));

    SharedPtr<ConvexHullPoints> cube = CubePoints();
    REQUIRE(cube);
    NavGeometry convex;
    REQUIRE(Export(BodyShapeElement::Convex(cube), convex));
    CHECK(convex.TriangleCount() == NavExportBoxTriangles);
    CHECK(OutwardFrom(convex, 0, NavExportBoxTriangles, Vec3d::Zero()));

    SharedPtr<TriangleMeshData> ground = GroundMesh();
    REQUIRE(ground);
    NavGeometry mesh;
    REQUIRE(Export(BodyShapeElement::TriangleMesh(ground), mesh));
    REQUIRE(mesh.TriangleCount() == 2u);
    CHECK(OutwardFrom(mesh, 0, 2, Vec3d(50.0, 50.0, -10.0)));
}

TEST(NavExport_SkippedAndRejectedElements) {
    NavGeometry geometry;
    REQUIRE(Export(BodyShapeElement::Box(BoxHalf), geometry));
    const usize vertices = geometry.vertices.Size();
    const usize indices = geometry.indices.Size();

    // 단순 질의가 아닌 삼각형 메시·TaperedCapsule·질의 없는 원소는 성공하고 더하지 않는다.
    SharedPtr<TriangleMeshData> ground = GroundMesh();
    REQUIRE(ground);
    BodyShapeElement complexOnly = BodyShapeElement::TriangleMesh(ground);
    complexOnly.simpleQuery = false;
    REQUIRE(Export(complexOnly, geometry));
    REQUIRE(Export(BodyShapeElement::TaperedCapsule(20.0, 30.0, 80.0), geometry));
    BodyShapeElement physicsOnly = BodyShapeElement::Box(BoxHalf);
    physicsOnly.collisionEnabled = CollisionEnabled::PhysicsOnly;
    REQUIRE(Export(physicsOnly, geometry));
    CHECK(geometry.vertices.Size() == vertices && geometry.indices.Size() == indices);

    // 질의만 있는 원소는 낸다(운동 규칙과 관계없다).
    BodyShapeElement queryOnly = BodyShapeElement::Sphere(10.0);
    queryOnly.collisionEnabled = CollisionEnabled::QueryOnly;
    queryOnly.motionRule = BodyElementMotionRule::DynamicOnly;
    REQUIRE(Export(queryOnly, geometry));
    CHECK(geometry.TriangleCount() == NavExportBoxTriangles + NavExportRoundTriangles);

    // 음수 크기는 절댓값이다(물리와 같다).
    REQUIRE(Export(BodyShapeElement::Sphere(-10.0), geometry));
    CHECK(geometry.TriangleCount() == NavExportBoxTriangles + 2 * NavExportRoundTriangles);

    // 비유한 크기·center·월드 transform은 그 원소만 거부하고 배열은 그대로다.
    const usize before = geometry.vertices.Size();
    const PhysicsSettings physics;
    BodyShapeElement farAway = BodyShapeElement::Sphere(10.0);
    farAway.center = Vec3d(platform::PlatformMath::QuietNaN<double>(), 0.0, 0.0);
    Result<void> badCenter = AppendBodyElementTriangles(farAway, Transform(), physics, geometry);
    CHECK(!badCenter && badCenter.Error() == ErrorCode::InvalidArgument);
    const Transform broken(Quatd::Identity(),
                           Vec3d(platform::PlatformMath::Infinity<double>(), 0.0, 0.0),
                           Vec3d::One());
    Result<void> badTransform =
        AppendBodyElementTriangles(BodyShapeElement::Box(BoxHalf), broken, physics, geometry);
    CHECK(!badTransform && badTransform.Error() == ErrorCode::InvalidArgument);
    Result<void> infinite = AppendBodyElementTriangles(
        BodyShapeElement::Box(Vec3d(platform::PlatformMath::Infinity<double>(), 1.0, 1.0)),
        Transform(), physics, geometry);
    CHECK(!infinite && infinite.Error() == ErrorCode::InvalidArgument);
    CHECK(geometry.vertices.Size() == before);
}

TEST(NavExport_TransformsAndMirror) {
    // 원소 center·rotation 뒤 컴포넌트 transform(회전·비균일 scale·이동)이다.
    BodyShapeElement box = BodyShapeElement::Box(BoxHalf);
    box.center = Vec3d(10.0, 0.0, 0.0);
    auto turn = Quatd::TryFromAxisAngle(Vec3d(0.0, 0.0, 1.0), math::HalfPi<double>);
    REQUIRE(turn);
    const Transform toWorld(turn.Value(), Vec3d(1000.0, 0.0, 50.0), Vec3d(2.0, 1.0, 1.0));
    NavGeometry geometry;
    REQUIRE(Export(box, geometry, toWorld));
    // scale은 회전 앞(원소 X축)에 걸린다: 90° 뒤 월드 Y 반폭이 2 × BoxHalf.x, X 반폭이 BoxHalf.y다.
    const Vec3d center = toWorld.TransformPoint(box.center);
    for (usize corner = 0; corner < geometry.vertices.Size(); ++corner) {
        const Vec3d offset = geometry.vertices[corner] - center;
        CHECK(math::Abs(math::Abs(offset.x) - BoxHalf.y) <= ExportTolerance);
        CHECK(math::Abs(math::Abs(offset.y) - 2.0 * BoxHalf.x) <= ExportTolerance);
        CHECK(math::Abs(math::Abs(offset.z) - BoxHalf.z) <= ExportTolerance);
    }

    CHECK(OutwardFrom(geometry, 0, NavExportBoxTriangles, center));

    // 거울 scale에서도 바깥 감김이다(기본 도형·convex·삼각형 메시 모두).
    const Transform mirror(Quatd::Identity(), Vec3d::Zero(), Vec3d(-1.0, 1.0, 1.0));
    NavGeometry mirrored;
    REQUIRE(Export(BodyShapeElement::Box(BoxHalf), mirrored, mirror));
    CHECK(OutwardFrom(mirrored, 0, NavExportBoxTriangles, Vec3d::Zero()));
    SharedPtr<ConvexHullPoints> cube = CubePoints();
    REQUIRE(cube);
    NavGeometry mirroredConvex;
    REQUIRE(Export(BodyShapeElement::Convex(cube), mirroredConvex, mirror));
    CHECK(OutwardFrom(mirroredConvex, 0, NavExportBoxTriangles, Vec3d::Zero()));
    SharedPtr<TriangleMeshData> ground = GroundMesh();
    REQUIRE(ground);
    NavGeometry mirroredMesh;
    REQUIRE(Export(BodyShapeElement::TriangleMesh(ground), mirroredMesh, mirror));
    CHECK(OutwardFrom(mirroredMesh, 0, 2, Vec3d(-50.0, 50.0, -10.0)));
}

TEST(NavExport_BoxTopIsWalkable) {
    // 상자 원소 하나가 바닥이다: 윗면에 navmesh가 생긴다(감김이 바깥이라서).
    const Vec3d half(800.0, 800.0, 20.0);
    NavGeometry geometry;
    REQUIRE(Export(BodyShapeElement::Box(half), geometry));
    NavMesh navMesh = BuildDefault(geometry, Bounds(-800.0, -800.0, -100.0, 800.0, 800.0, 300.0));
    REQUIRE(navMesh.IsValid());
    Result<NavLocation> projected = navMesh.ProjectPoint({0.0, 0.0, 40.0});
    REQUIRE(projected);
    CHECK(math::Abs(projected.Value().location.z - half.z) <= 15.0);
}

TEST(NavExport_CollectWorld) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    const ObjectHandle box = fixture.AddBox(Vec3d(300.0, 0.0, 0.0));
    REQUIRE(!box.IsNull());

    // Static 상자라 등록 뒤에는 옮길 수 없다(Mobility) — Spawn 위치로 놓는다.
    auto volume = world.SpawnActor<NavMeshBoundsVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d(500.0, 0.0, 0.0), Vec3d::One())));
    REQUIRE(volume);
    auto boundsBox =
        world.With<NavMeshBoundsVolume>(volume.Value(), [](NavMeshBoundsVolume& value) noexcept {
            return value.BoundsComponentHandle();
        });
    REQUIRE(boundsBox);
    REQUIRE(!boundsBox.Value().IsNull());
    auto settled = world.With<BoxComponent>(boundsBox.Value(), [](BoxComponent& value) noexcept {
        return !value.CanEverAffectNavigation() && value.Mobility() == ComponentMobility::Static;
    });
    REQUIRE(settled);
    CHECK(settled.Value());

    // 관여 상자 하나만 낸다(경계 volume 상자는 내비 형상이 아니다).
    const PhysicsSettings physics;
    NavGeometry geometry;
    REQUIRE(CollectNavGeometry(world, physics, geometry));
    CHECK(geometry.TriangleCount() == NavExportBoxTriangles);
    CHECK(OutwardFrom(geometry, 0, NavExportBoxTriangles, Vec3d(300.0, 0.0, 0.0)));

    // 경계는 volume 상자의 월드 AABB다(UE 기본 brush 반 크기 100).
    Array<Box<double>> bounds(DataAllocator());
    REQUIRE(CollectNavBounds(world, bounds));
    REQUIRE(bounds.Size() == 1u);
    const double half = NavMeshBoundsVolume::DefaultVolumeHalfExtent;
    CHECK((bounds[0].min - Vec3d(500.0 - half, -half, -half)).Length() <= ExportTolerance);
    CHECK((bounds[0].max - Vec3d(500.0 + half, half, half)).Length() <= ExportTolerance);

    // 동적 장애물 Shape는 형상을 내지 않는다. 관여 아님도 빠진다.
    auto obstacleSet = world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        value.SetDynamicObstacle(true);
        return value.IsNavigationRelevant();
    });
    REQUIRE(obstacleSet);
    CHECK(obstacleSet.Value());
    NavGeometry obstacle;
    REQUIRE(CollectNavGeometry(world, physics, obstacle));
    CHECK(obstacle.TriangleCount() == 0u);
    REQUIRE(world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        value.SetDynamicObstacle(false);
        value.SetCanEverAffectNavigation(false);
    }));
    NavGeometry irrelevant;
    REQUIRE(CollectNavGeometry(world, physics, irrelevant));
    CHECK(irrelevant.TriangleCount() == 0u);
}

} // namespace rocks::test::nav_geometry_export_tests_file
