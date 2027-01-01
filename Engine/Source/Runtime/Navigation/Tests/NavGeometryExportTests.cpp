// navmesh 입력 형상 수집 시험이다(Docs/Design/Navigation 4.6절 NV2d·4.7절): 원소마다 삼각형 수(UE
// 분할 수)와 바깥 감김, 회전·scale·거울 transform, 빠지는 원소(simpleQuery 거짓 삼각형 메시·
// TaperedCapsule·질의 없음), 거부와 되돌림, 상자 윗면 걷기, World 수집(관여·동적 장애물)과
// NavMeshBoundsVolume 경계, 동적 장애물·NavModifierVolume area modifier(4.8절 NV3c).
#include "NavTestGeometry.h"

#include <Collision/BodySettings.generated.h>
#include <Collision/CollisionSettings.generated.h>
#include <Collision/CollisionTypes.generated.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Quaternion.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Text/NamePool.h>
#include <Navigation/NavAreaDefinition.generated.h>
#include <Navigation/NavAreaDefinition.h>
#include <Navigation/NavGeometryExport.h>
#include <Navigation/NavMeshBoundsVolume.generated.h>
#include <Navigation/NavMeshBoundsVolume.h>
#include <Navigation/NavModifierVolume.generated.h>
#include <Navigation/NavModifierVolume.h>
#include <Navigation/NavigationModule.h>
#include <Physics/PhysicsSettings.h>
#include <Platform/PlatformMath.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/Physics/ConvexHullPoints.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/TriangleMeshData.h>
#include <World/Primitives/BoxComponent.generated.h>
#include <World/Primitives/BoxComponent.h>
#include <World/Primitives/PrimitiveComponent.generated.h>
#include <World/Primitives/ShapeComponent.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>
#include <string.h>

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

// heightfield(PhysicsModule 12.5절): 단순 역할이면 칸마다 두 삼각형(구멍 칸 빼기 — 앞면 +Z)을
// 내고, 복잡 전용이면 내지 않는다(UE가 단순 형상을 먼저 쓴다).
TEST(NavExport_Heightfield) {
    auto made = SharedPtr<HeightfieldData>::TryMake(DataAllocator(), DataAllocator());
    REQUIRE(made);
    HeightfieldData& data = *made.Value();
    data.sampleCount = 3;
    data.sampleScale = Vec3d(100.0, 100.0, 1.0);
    REQUIRE(data.heights.TryResize(9));
    for (uint16& height : data.heights) {
        height = static_cast<uint16>(HeightfieldZeroHeight);
    }

    REQUIRE(data.cellMaterials.TryResize(4));
    data.cellMaterials[3] = HeightfieldHoleMaterial;
    NavGeometry geometry;
    REQUIRE(Export(BodyShapeElement::Heightfield(made.Value()), geometry));
    CHECK(geometry.TriangleCount() == 6u);
    CHECK(OutwardFrom(geometry, 0, 6, Vec3d(100.0, 100.0, -10.0)));

    BodyShapeElement complexOnly = BodyShapeElement::Heightfield(Move(made.Value()));
    complexOnly.simpleQuery = false;
    NavGeometry none;
    REQUIRE(Export(complexOnly, none));
    CHECK(none.TriangleCount() == 0u);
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
    REQUIRE(CollectNavGeometry(world, physics, NavAreaTable(), geometry));
    CHECK(geometry.TriangleCount() == NavExportBoxTriangles);
    CHECK(OutwardFrom(geometry, 0, NavExportBoxTriangles, Vec3d(300.0, 0.0, 0.0)));

    // 경계는 volume 상자의 월드 AABB다(UE 기본 brush 반 크기 100).
    Array<Box<double>> bounds(DataAllocator());
    REQUIRE(CollectNavBounds(world, bounds));
    REQUIRE(bounds.Size() == 1u);
    const double half = NavMeshBoundsVolume::DefaultVolumeHalfExtent;
    CHECK((bounds[0].min - Vec3d(500.0 - half, -half, -half)).Length() <= ExportTolerance);
    CHECK((bounds[0].max - Vec3d(500.0 + half, half, half)).Length() <= ExportTolerance);

    // 동적 장애물 Shape는 형상 대신 Obstacle modifier다. 관여 아님도 빠진다.
    auto obstacleSet = world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        value.SetDynamicObstacle(true);
        return value.IsNavigationRelevant();
    });
    REQUIRE(obstacleSet);
    CHECK(obstacleSet.Value());
    NavGeometry obstacle;
    REQUIRE(CollectNavGeometry(world, physics, NavAreaTable(), obstacle));
    CHECK(obstacle.TriangleCount() == 0u);
    CHECK(obstacle.modifiers.Size() == 1u);
    // 형상을 내지 않게 해도 장애물 area는 낸다. 장애물이 아니면 아무것도 내지 않는다.
    REQUIRE(world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        CHECK(value.SetNavigationGeometryExport(NavigationGeometryExport::Never));
    }));
    NavGeometry kept;
    REQUIRE(CollectNavGeometry(world, physics, NavAreaTable(), kept));
    CHECK(kept.TriangleCount() == 0u && kept.modifiers.Size() == 1u);
    REQUIRE(world.With<BoxComponent>(
        box, [](BoxComponent& value) noexcept { value.SetDynamicObstacle(false); }));
    NavGeometry never;
    REQUIRE(CollectNavGeometry(world, physics, NavAreaTable(), never));
    CHECK(never.TriangleCount() == 0u && never.modifiers.IsEmpty());
    REQUIRE(world.With<BoxComponent>(box, [](BoxComponent& value) noexcept {
        CHECK(value.SetNavigationGeometryExport(NavigationGeometryExport::WhenCollidable));
        value.SetCanEverAffectNavigation(false);
    }));
    NavGeometry irrelevant;
    REQUIRE(CollectNavGeometry(world, physics, NavAreaTable(), irrelevant));
    CHECK(irrelevant.TriangleCount() == 0u);
}

TEST(NavExport_ObstacleElementModifiers) {
    // 원소마다 UE CreateAreaModifiers 모양이다(Docs/Design/Navigation 4.8절 NV3c).
    const PhysicsSettings physics;
    const Transform toWorld(Quatd::Identity(), Vec3d(100.0, 0.0, 0.0), Vec3d::One());
    auto modifierOf = [&](const BodyShapeElement& element, NavGeometry& geometry) noexcept {
        return AppendBodyElementModifier(element, toWorld, physics, NavAreaObstacle, geometry);
    };

    // 상자: 원소 회전·center를 적용한 컴포넌트 AABB.
    BodyShapeElement box = BodyShapeElement::Box(BoxHalf);
    box.center = Vec3d(10.0, 0.0, 0.0);
    box.rotation = Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.5 * math::Pi<double>);
    NavGeometry boxGeometry;
    REQUIRE(modifierOf(box, boxGeometry));
    REQUIRE(boxGeometry.modifiers.Size() == 1u);
    CHECK(boxGeometry.TriangleCount() == 0u);
    const NavAreaModifier& boxModifier = boxGeometry.modifiers[0];
    CHECK(boxModifier.shape == NavAreaShape::Box);
    CHECK(boxModifier.area == NavAreaObstacle);
    CHECK((boxModifier.bounds.min - Vec3d(80.0, -50.0, -20.0)).Length() <= ExportTolerance);
    CHECK((boxModifier.bounds.max - Vec3d(140.0, 50.0, 20.0)).Length() <= ExportTolerance);

    // 구: 반경 r·높이 2r 원기둥, 밑면은 center 아래 r(Rocks는 center를 넣는다 — 차이 16).
    BodyShapeElement sphere = BodyShapeElement::Sphere(40.0);
    sphere.center = Vec3d(0.0, 0.0, 50.0);
    NavGeometry sphereGeometry;
    REQUIRE(modifierOf(sphere, sphereGeometry));
    REQUIRE(sphereGeometry.modifiers.Size() == 1u);
    const NavAreaModifier& sphereModifier = sphereGeometry.modifiers[0];
    CHECK(sphereModifier.shape == NavAreaShape::Cylinder);
    CHECK(math::Abs(sphereModifier.radius - 40.0) <= ExportTolerance);
    CHECK(math::Abs(sphereModifier.bounds.min.z - 10.0) <= ExportTolerance);
    CHECK(math::Abs(sphereModifier.bounds.max.z - 90.0) <= ExportTolerance);
    CHECK(math::Abs(0.5 * (sphereModifier.bounds.min.x + sphereModifier.bounds.max.x) - 100.0) <=
          ExportTolerance);

    // 캡슐: 높이 2 × halfHeight(반구 포함), 반경은 반높이를 넘지 않는다.
    NavGeometry capsuleGeometry;
    REQUIRE(modifierOf(BodyShapeElement::Capsule(30.0, 80.0), capsuleGeometry));
    REQUIRE(modifierOf(BodyShapeElement::Capsule(100.0, 50.0), capsuleGeometry));
    REQUIRE(capsuleGeometry.modifiers.Size() == 2u);
    CHECK(math::Abs(capsuleGeometry.modifiers[0].radius - 30.0) <= ExportTolerance);
    CHECK(math::Abs(capsuleGeometry.modifiers[0].bounds.min.z + 80.0) <= ExportTolerance);
    CHECK(math::Abs(capsuleGeometry.modifiers[0].bounds.max.z - 80.0) <= ExportTolerance);
    CHECK(math::Abs(capsuleGeometry.modifiers[1].radius - 50.0) <= ExportTolerance);

    // 원기둥(Rocks — center가 가운데).
    BodyShapeElement cylinder = BodyShapeElement::Cylinder(25.0, 40.0);
    cylinder.center = Vec3d(0.0, 0.0, 10.0);
    NavGeometry cylinderGeometry;
    REQUIRE(modifierOf(cylinder, cylinderGeometry));
    REQUIRE(cylinderGeometry.modifiers.Size() == 1u);
    CHECK(math::Abs(cylinderGeometry.modifiers[0].radius - 25.0) <= ExportTolerance);
    CHECK(math::Abs(cylinderGeometry.modifiers[0].bounds.min.z + 30.0) <= ExportTolerance);
    CHECK(math::Abs(cylinderGeometry.modifiers[0].bounds.max.z - 50.0) <= ExportTolerance);

    // Convex: 수평 hull 네 점과 Z 범위.
    SharedPtr<ConvexHullPoints> cube = CubePoints();
    REQUIRE(cube);
    NavGeometry convexGeometry;
    REQUIRE(modifierOf(BodyShapeElement::Convex(cube), convexGeometry));
    REQUIRE(convexGeometry.modifiers.Size() == 1u);
    CHECK(convexGeometry.modifiers[0].shape == NavAreaShape::Convex);
    CHECK(convexGeometry.modifiers[0].pointCount == 4u);
    CHECK((convexGeometry.modifiers[0].bounds.min - Vec3d(60.0, -40.0, -40.0)).Length() <=
          ExportTolerance);
    CHECK((convexGeometry.modifiers[0].bounds.max - Vec3d(140.0, 40.0, 40.0)).Length() <=
          ExportTolerance);

    // 질의 충돌 없는 원소도 낸다(UE는 충돌 설정을 보지 않는다). 삼각형 메시는 내지 않는다.
    BodyShapeElement silent = BodyShapeElement::Box(BoxHalf);
    silent.collisionEnabled = CollisionEnabled::NoCollision;
    NavGeometry silentGeometry;
    REQUIRE(modifierOf(silent, silentGeometry));
    CHECK(silentGeometry.modifiers.Size() == 1u);
    SharedPtr<TriangleMeshData> ground = GroundMesh();
    REQUIRE(ground);
    NavGeometry meshGeometry;
    REQUIRE(modifierOf(BodyShapeElement::TriangleMesh(ground), meshGeometry));
    CHECK(meshGeometry.modifiers.IsEmpty());

    // 비유한 크기는 거부하고 아무것도 더하지 않는다.
    NavGeometry rejected;
    Result<void> nan =
        modifierOf(BodyShapeElement::Sphere(platform::PlatformMath::QuietNaN<double>()), rejected);
    REQUIRE(!nan);
    CHECK(nan.Error() == ErrorCode::InvalidArgument);
    CHECK(rejected.modifiers.IsEmpty());
}

TEST(NavExport_CollectAreaModifiers) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    NamePool pool(DataAllocator());
    REQUIRE(pool.Initialize());
    auto intern = [&](const char* text) noexcept {
        auto interned = pool.TryIntern(StringView(text, strlen(text)));
        return interned ? interned.Value() : Name();
    };
    NavAreaDefinition mud;
    mud.name = intern("Mud");
    auto table = NavAreaTable::Create(&pool, Span<const NavAreaDefinition>(&mud, 1));
    REQUIRE(table);
    const NavAreaTable& areas = table.Value();
    const uint8 mudArea = static_cast<uint8>(areas.Find(mud.name));
    REQUIRE(mudArea == NavFirstProjectArea);
    const PhysicsSettings physics;

    // 동적 장애물 상자: 삼각형 대신 Obstacle modifier다.
    const ObjectHandle box = fixture.AddBox(Vec3d(300.0, 0.0, 0.0));
    REQUIRE(!box.IsNull());
    auto setObstacle = [&](Name area) noexcept {
        REQUIRE(world.With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
            value.SetDynamicObstacle(true);
            value.SetDynamicObstacleArea(area);
        }));
    };
    setObstacle(Name());
    NavGeometry obstacle;
    REQUIRE(CollectNavGeometry(world, physics, areas, obstacle));
    CHECK(obstacle.TriangleCount() == 0u);
    REQUIRE(obstacle.modifiers.Size() == 1u);
    CHECK(obstacle.modifiers[0].area == NavAreaObstacle);
    CHECK((obstacle.modifiers[0].bounds.min - Vec3d(250.0, -30.0, -20.0)).Length() <=
          ExportTolerance);

    // project area 이름을 쓴다. 모르는 이름은 그 컴포넌트만 뺀다(Warning).
    setObstacle(mud.name);
    NavGeometry mudObstacle;
    REQUIRE(CollectNavGeometry(world, physics, areas, mudObstacle));
    REQUIRE(mudObstacle.modifiers.Size() == 1u);
    CHECK(mudObstacle.modifiers[0].area == mudArea);
    setObstacle(intern("Unknown"));
    NavGeometry unknownObstacle;
    REQUIRE(CollectNavGeometry(world, physics, areas, unknownObstacle));
    CHECK(unknownObstacle.modifiers.IsEmpty());
    CHECK(unknownObstacle.TriangleCount() == 0u);
    REQUIRE(world.With<BoxComponent>(
        box, [](BoxComponent& value) noexcept { value.SetDynamicObstacle(false); }));

    // NavModifierVolume: 기본은 Null 구멍(상자 꼭짓점 Convex), Default이고 바꾸기 없으면 없다.
    auto spawned = world.SpawnActor<NavModifierVolume>(
        SpawnParams::At(Transform(Quatd::Identity(), Vec3d::Zero(), Vec3d(2.0, 1.0, 1.0))));
    REQUIRE(spawned);
    const ObjectHandle volume = spawned.Value();
    auto setVolume = [&](Name area, Name replace) noexcept {
        REQUIRE(world.With<NavModifierVolume>(volume, [&](NavModifierVolume& value) noexcept {
            value.SetArea(area);
            value.SetAreaToReplace(replace);
        }));
    };
    auto volumeModifiers = [&](NavGeometry& geometry) noexcept {
        CHECK(CollectNavGeometry(world, physics, areas, geometry).IsOk());
        CHECK(geometry.TriangleCount() == NavExportBoxTriangles);
        return geometry.modifiers.Size();
    };
    const double half = NavModifierVolume::DefaultVolumeHalfExtent;
    NavGeometry hole;
    REQUIRE(volumeModifiers(hole) == 1u);
    CHECK(hole.modifiers[0].shape == NavAreaShape::Convex);
    CHECK(hole.modifiers[0].area == NavAreaNull);
    CHECK(hole.modifiers[0].replaceArea == NavNoReplaceArea);
    CHECK(hole.modifiers[0].pointCount == 4u);
    CHECK((hole.modifiers[0].bounds.min - Vec3d(-2.0 * half, -half, -half)).Length() <=
          ExportTolerance);
    CHECK((hole.modifiers[0].bounds.max - Vec3d(2.0 * half, half, half)).Length() <=
          ExportTolerance);

    const Name defaultName = intern(NavAreaDefaultName);
    setVolume(defaultName, Name());
    NavGeometry nothing;
    CHECK(volumeModifiers(nothing) == 0u);

    setVolume(mud.name, defaultName);
    NavGeometry replaced;
    REQUIRE(volumeModifiers(replaced) == 1u);
    CHECK(replaced.modifiers[0].area == mudArea);
    CHECK(replaced.modifiers[0].replaceArea == static_cast<int>(NavAreaDefault));

    setVolume(defaultName, mud.name);
    NavGeometry restored;
    REQUIRE(volumeModifiers(restored) == 1u);
    CHECK(restored.modifiers[0].area == NavAreaDefault);
    CHECK(restored.modifiers[0].replaceArea == static_cast<int>(mudArea));

    // 빌드가 거부할 modifier는 수집이 먼저 뺀다(Warning): Null·LowHeight 바꾸기, 모르는 이름.
    setVolume(mud.name, intern(NavAreaNullName));
    NavGeometry replaceNull;
    CHECK(volumeModifiers(replaceNull) == 0u);
    setVolume(mud.name, intern(NavAreaLowHeightName));
    NavGeometry replaceLow;
    CHECK(volumeModifiers(replaceLow) == 0u);
    setVolume(intern("Unknown"), Name());
    NavGeometry unknownArea;
    CHECK(volumeModifiers(unknownArea) == 0u);
    setVolume(mud.name, intern("Unknown"));
    NavGeometry unknownReplace;
    CHECK(volumeModifiers(unknownReplace) == 0u);

    // 파괴 요청된 volume은 빠진다.
    setVolume(Name(), Name());
    REQUIRE(world.DestroyActor(volume));
    NavGeometry destroyed;
    CHECK(volumeModifiers(destroyed) == 0u);
    CHECK(pool.Shutdown());
}

TEST(NavExport_ObstacleComponentTransforms) {
    // 컴포넌트 회전·scale이 modifier 모양을 바꾼다(NavGeometry 모양 도우미 규칙).
    const PhysicsSettings physics;
    const Vec3d up(0.0, 0.0, 1.0);
    const Vec3d forward(1.0, 0.0, 0.0);
    const Transform yaw45(Quatd::FromUnitAxisAngle(up, 0.25 * math::Pi<double>), Vec3d::Zero(),
                          Vec3d::One());
    NavGeometry turnedBox;
    REQUIRE(AppendBodyElementModifier(BodyShapeElement::Box(BoxHalf), yaw45, physics,
                                      NavAreaObstacle, turnedBox));
    REQUIRE(turnedBox.modifiers.Size() == 1u);
    CHECK(turnedBox.modifiers[0].shape == NavAreaShape::Convex);
    CHECK(turnedBox.modifiers[0].pointCount == 4u);

    // roll 90° 캡슐은 원기둥이 수직이 아니라 상자다.
    const Transform roll90(Quatd::FromUnitAxisAngle(forward, 0.5 * math::Pi<double>), Vec3d::Zero(),
                           Vec3d::One());
    NavGeometry lying;
    REQUIRE(AppendBodyElementModifier(BodyShapeElement::Capsule(30.0, 80.0), roll90, physics,
                                      NavAreaObstacle, lying));
    REQUIRE(lying.modifiers.Size() == 1u);
    CHECK(lying.modifiers[0].shape == NavAreaShape::Box);
    CHECK(math::Abs(lying.modifiers[0].bounds.max.y - lying.modifiers[0].bounds.min.y - 160.0) <=
          ExportTolerance);

    // 비균일 scale 구의 반경은 × max(|sx|, |sy|), 높이는 × |sz|다.
    const Transform stretched(Quatd::Identity(), Vec3d::Zero(), Vec3d(2.0, 1.0, 0.5));
    NavGeometry wide;
    REQUIRE(AppendBodyElementModifier(BodyShapeElement::Sphere(40.0), stretched, physics,
                                      NavAreaObstacle, wide));
    REQUIRE(wide.modifiers.Size() == 1u);
    CHECK(math::Abs(wide.modifiers[0].radius - 80.0) <= ExportTolerance);
    CHECK(math::Abs(wide.modifiers[0].bounds.max.z - wide.modifiers[0].bounds.min.z - 40.0) <=
          ExportTolerance);

    // 거울 scale.z 캡슐은 원기둥이 있는 자리(−80–80)를 칠한다(차이 18).
    const Transform mirrored(Quatd::Identity(), Vec3d::Zero(), Vec3d(1.0, 1.0, -1.0));
    NavGeometry flipped;
    REQUIRE(AppendBodyElementModifier(BodyShapeElement::Capsule(30.0, 80.0), mirrored, physics,
                                      NavAreaObstacle, flipped));
    REQUIRE(flipped.modifiers.Size() == 1u);
    CHECK(math::Abs(flipped.modifiers[0].bounds.min.z + 80.0) <= ExportTolerance);
    CHECK(math::Abs(flipped.modifiers[0].bounds.max.z - 80.0) <= ExportTolerance);
}

TEST(NavExport_TurnedModifierVolume) {
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    // yaw 45° volume은 마름모 Convex다(꼭짓점이 축 위 — 반 대각 100√2).
    auto spawned = world.SpawnActor<NavModifierVolume>(SpawnParams::At(
        Transform(Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0), 0.25 * math::Pi<double>),
                  Vec3d::Zero(), Vec3d::One())));
    REQUIRE(spawned);
    const PhysicsSettings physics;
    NavGeometry geometry;
    REQUIRE(CollectNavGeometry(world, physics, NavAreaTable(), geometry));
    REQUIRE(geometry.modifiers.Size() == 1u);
    const NavAreaModifier& modifier = geometry.modifiers[0];
    CHECK(modifier.shape == NavAreaShape::Convex);
    REQUIRE(modifier.pointCount == 4u);
    const double diagonal = NavModifierVolume::DefaultVolumeHalfExtent * math::Sqrt(2.0);
    CHECK(math::Abs(modifier.bounds.max.x - diagonal) <= 1.0e-3);
    CHECK(math::Abs(modifier.bounds.min.y + diagonal) <= 1.0e-3);
    for (uint32 i = 0; i < modifier.pointCount; ++i) {
        const auto& point = geometry.modifierPoints[modifier.firstPoint + i];
        // 꼭짓점은 한 축 위다.
        CHECK(math::Min(math::Abs(point.x), math::Abs(point.y)) <= 1.0e-3);
    }
}

TEST(NavExport_CollectsInHandleOrder) {
    // 요소는 Actor 차례가 아니라 컴포넌트 handle 순서로 나온다(4.10절 NV4a2): 먼저 만든 Actor에
    // 나중 붙인 상자보다 뒤 Actor에 먼저 붙인 상자가 먼저다.
    Fixture fixture;
    REQUIRE(fixture.registered);
    World& world = *fixture.world;
    REQUIRE(world.Initialize());
    auto first = world.SpawnActor<NavExportActor>();
    auto second = world.SpawnActor<NavExportActor>();
    REQUIRE(first);
    REQUIRE(second);
    auto early = world.AddComponent<BoxComponent>(second.Value());
    auto late = world.AddComponent<BoxComponent>(first.Value());
    REQUIRE(early);
    REQUIRE(late);
    REQUIRE(ObjectHandleLess(early.Value(), late.Value()));
    const Vec3d earlyAt(-400.0, 0.0, 0.0);
    const Vec3d lateAt(400.0, 0.0, 0.0);
    auto place = [&](ObjectHandle box, const Vec3d& at) noexcept {
        auto placed = world.With<BoxComponent>(box, [&](BoxComponent& value) noexcept {
            return value.SetBoxExtent(BoxHalf).IsOk() && value.SetRelativeLocation(at).IsOk();
        });
        return placed && placed.Value();
    };
    REQUIRE(place(early.Value(), earlyAt));
    REQUIRE(place(late.Value(), lateAt));

    const PhysicsSettings physics;
    NavGeometry geometry;
    REQUIRE(CollectNavGeometry(world, physics, NavAreaTable(), geometry));
    REQUIRE(geometry.TriangleCount() == NavExportBoxTriangles * 2);
    CHECK(OutwardFrom(geometry, 0, NavExportBoxTriangles, earlyAt));
    CHECK(OutwardFrom(geometry, NavExportBoxTriangles, NavExportBoxTriangles, lateAt));

    // 부른 쪽이 정한 순서를 따른다(색인 질의 — 거꾸로 주면 거꾸로).
    const ObjectHandle reversed[] = {late.Value(), early.Value()};
    NavGeometry ordered;
    REQUIRE(CollectNavElements(world, physics, NavAreaTable(), reversed, ordered));
    REQUIRE(ordered.TriangleCount() == NavExportBoxTriangles * 2);
    CHECK(OutwardFrom(ordered, 0, NavExportBoxTriangles, lateAt));
}

} // namespace rocks::test::nav_geometry_export_tests_file
