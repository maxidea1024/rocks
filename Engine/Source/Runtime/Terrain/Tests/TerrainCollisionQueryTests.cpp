// 지형 충돌 데이터 질의 시험이다(Docs/Design/Terrain 4.6절 6 TN3d·12.1절 "질의"): 칸 삼각형 보간
// (대각선 양쪽·정점)과 body ray 일치, 칸 재질(엔진 기본 빈 id·다른 재질·구멍 칸은 재질 없음과
// 높이 있음), 형상 고르기(None·단순 없음·단순 있음), 빗나감(지형 밖·component 없는 칸·데이터 없음·
// 없는 지형), 다른 component 칸, 지형 Actor를 빌린 채 부르기, 회전·이동한 지형 frame.
#include <Base/Compiler.h>
#include <Collision/BodyMaterial.h>
#include <Core/Containers/Array.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Shapes.h>
#include <Core/Math/Transform.h>
#include <Core/Move.h>
#include <Object/AssetId.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Query/TerrainHeightfieldSource.h>
#include <Terrain/World/TerrainWorldSubsystem.h>
#include <TestSupport/Test.h>
#include <World/Physics/HeightfieldData.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/SceneComponent.generated.h>
#include <World/World.h>

#include "TerrainWorldTestSupport.h"

namespace rocks::test::terrain_collision_query_tests_file {

namespace {

// 지형 component 한 변 quad 수다(subsection 7 하나).
constexpr int32 QueryQuads = 7;
// 지형 root scale이다(quad 하나 = 1 m — 높이도 같은 배율).
constexpr double QueryRootScale = 100.0;
// 로컬 높이 1(quad)의 표본 값이다(2.1절 — 1/128 단위).
constexpr int32 QueryUnitsPerQuad = 128;
constexpr uint64 QueryGuidHigh = 0x5155455259544552ull;
constexpr uint64 QueryMaterialHigh = 0x51554552594d4154ull;
constexpr AssetId QueryMaterialB{Guid{QueryMaterialHigh, 2}};
constexpr AssetId QueryMaterialC{Guid{QueryMaterialHigh, 3}};
// 구멍 칸과 재질 B 칸이다(나머지 칸은 번호 0 — 엔진 기본 재질).
constexpr int32 QueryHoleX = 3;
constexpr int32 QueryHoleY = 4;
constexpr int32 QueryOtherX = 5;
constexpr int32 QueryOtherY = 1;
// 단순 원소 높이다(로컬 quad).
constexpr int32 QuerySimpleLift = 20;
// 두 번째 component 경사의 추가 높이다(로컬 quad).
constexpr int32 QuerySecondLift = 3;
// 솟은 정점과 높이다(나머지 정점은 0 — 칸 (1, 1)의 P1).
constexpr int32 QueryBumpX = 2;
constexpr int32 QueryBumpY = 1;
constexpr int32 QueryBumpQuads = 4;
// 회전·이동한 지형의 root다(yaw 90°·pitch 10°, 이동 (1000, 2000, 300)).
constexpr double QueryFrameYawDegrees = 90.0;
constexpr double QueryFramePitchDegrees = 10.0;
constexpr double QueryFrameX = 1000.0;
constexpr double QueryFrameY = 2000.0;
constexpr double QueryFrameZ = 300.0;
// 질의는 double 식이라 거의 정확하다. ray는 Jolt float 접점이라 더 느슨하다(cm).
constexpr double QueryTolerance = 1e-6;
constexpr double QueryTraceTolerance = 0.05;
constexpr double QueryTraceTop = 5000.0;

constexpr Guid QueryGuid(uint64 low) noexcept {
    return Guid{QueryGuidHigh, low};
}

const QueryFilter QueryStaticBodies =
    QueryFilter::ByObjectTypes(CollisionObjectTypeBit(CollisionChannel::WorldStatic));

uint16 QueryHeight(int32 quads) noexcept {
    return static_cast<uint16>(HeightfieldZeroHeight + quads * QueryUnitsPerQuad);
}

// 평지 데이터다(칸 재질은 모두 번호 0 = 엔진 기본 재질).
TerrainCollisionData QueryFlatData(Allocator& allocator) noexcept {
    TerrainCollisionData data(allocator);
    data.collisionSizeQuads = QueryQuads;
    data.collisionScale = 1.0f;
    data.cachedLocalBox = Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(QueryQuads, QueryQuads, 8.0));
    const usize side = static_cast<usize>(QueryQuads) + 1;
    (void)data.heights.TryResize(side * side);
    for (uint16& height : data.heights) {
        height = QueryHeight(0);
    }

    (void)data.cellMaterials.TryResize(static_cast<usize>(QueryQuads) * QueryQuads);
    for (uint8& cell : data.cellMaterials) {
        cell = 0;
    }

    (void)data.materials.TryPushBack(BodyMaterial{});
    return data;
}

// 평지에 정점 (QueryBumpX, QueryBumpY) 하나만 QueryBumpQuads로 솟은 데이터다.
TerrainCollisionData QueryBumpData(Allocator& allocator) noexcept {
    TerrainCollisionData data = QueryFlatData(allocator);
    const usize side = static_cast<usize>(QueryQuads) + 1;
    data.heights[static_cast<usize>(QueryBumpY) * side + static_cast<usize>(QueryBumpX)] =
        QueryHeight(QueryBumpQuads);
    return data;
}

// 경사 데이터다: 정점 (x, y)의 로컬 높이는 x + lift quad이고, 칸은 번호 0(엔진 기본 재질 — 빈
// id), 구멍 칸은 255, 재질 B 칸은 번호 1이다.
TerrainCollisionData QueryRampData(Allocator& allocator, int32 lift = 0) noexcept {
    TerrainCollisionData data = QueryFlatData(allocator);
    const usize side = static_cast<usize>(QueryQuads) + 1;
    for (usize y = 0; y < side; ++y) {
        for (usize x = 0; x < side; ++x) {
            data.heights[y * side + x] = QueryHeight(static_cast<int32>(x) + lift);
        }
    }

    data.cellMaterials[static_cast<usize>(QueryHoleY) * QueryQuads + QueryHoleX] =
        HeightfieldHoleMaterial;
    data.cellMaterials[static_cast<usize>(QueryOtherY) * QueryQuads + QueryOtherX] = 1;
    BodyMaterial other;
    other.source = QueryMaterialB;
    (void)data.materials.TryPushBack(other);
    return data;
}

// data에 한 칸 단순 원소(높이 QuerySimpleLift quad, 재질 C — 번호 2)를 더한다.
void QueryAddSimple(TerrainCollisionData& data) noexcept {
    data.simpleCollisionSizeQuads = 1;
    for (int32 vertex = 0; vertex < 4; ++vertex) {
        (void)data.simpleHeights.TryPushBack(QueryHeight(QuerySimpleLift));
    }

    (void)data.cellMaterials.TryPushBack(2);
    BodyMaterial simple;
    simple.source = QueryMaterialC;
    (void)data.materials.TryPushBack(simple);
}

// 지형(주인 Terrain, 크기 7)을 root에 놓고 bases마다 충돌 component를 맞는 자리에 더한다.
Result<ObjectHandle> QuerySpawn(World& world, uint64 guidLow, const Transform& root,
                                Span<const IntVec2> bases,
                                Array<ObjectHandle>& components) noexcept {
    auto spawned = world.SpawnActorDeferred<Terrain>();
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle actor = spawned.Value();
    auto rootHandle = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = QueryGuid(guidLow);
        proxy.componentSizeQuads = QueryQuads;
        proxy.subsectionSizeQuads = QueryQuads;
        proxy.numSubsections = 1;
        return proxy.SceneRootHandle();
    });
    if (!rootHandle) {
        return Result<ObjectHandle>::Failure(rootHandle.Error());
    }

    if (auto placed = world.With<SceneComponent>(
            rootHandle.Value(),
            [&](SceneComponent& scene) noexcept { return scene.SetRelativeTransform(root); });
        !placed) {
        return Result<ObjectHandle>::Failure(placed.Error());
    }

    for (const IntVec2 base : bases) {
        auto added = world.AddComponent<TerrainCollisionComponent>(actor);
        if (!added) {
            return added;
        }

        auto set = world.With<TerrainCollisionComponent>(
            added.Value(), [&](TerrainCollisionComponent& value) noexcept {
                value.sectionBase = base;
                return value.SetRelativeTransform(Transform(
                    Quatd::Identity(),
                    TerrainComponent::ExpectedRelativeLocation(base, IntVec2{0, 0}), Vec3d::One()));
            });
        if (!set) {
            return Result<ObjectHandle>::Failure(set.Error());
        }

        if (!components.TryPushBack(added.Value())) {
            return Result<ObjectHandle>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto finished = world.FinishSpawning(actor); !finished) {
        return Result<ObjectHandle>::Failure(finished.Error());
    }

    return Result<ObjectHandle>::Success(actor);
}

Transform QueryScaledRoot() noexcept {
    return Transform(Quatd::Identity(), Vec3d::Zero(),
                     Vec3d(QueryRootScale, QueryRootScale, QueryRootScale));
}

ErrorCode QuerySetData(World& world, ObjectHandle component, TerrainCollisionData&& data) noexcept {
    auto set = world.With<TerrainCollisionComponent>(
        component, [&](TerrainCollisionComponent& value) noexcept {
            return value.SetCollisionData(Move(data));
        });
    return set ? ErrorCode::None : set.Error();
}

Optional<double> QueryHeightAt(World& world, ObjectHandle actor, double x, double y,
                               TerrainHeightfieldSource source = TerrainHeightfieldSource::Complex,
                               double z = 0.0) noexcept {
    auto read = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
        return proxy.GetHeightAtLocation(Vec3d(x, y, z), source);
    });
    CHECK(read);
    return read ? read.Value() : Optional<double>();
}

Optional<AssetId>
QueryMaterialAt(World& world, ObjectHandle actor, double x, double y,
                TerrainHeightfieldSource source = TerrainHeightfieldSource::Complex) noexcept {
    auto read = world.With<TerrainProxy>(actor, [&](TerrainProxy& proxy) noexcept {
        return proxy.GetPhysicalMaterialAtLocation(Vec3d(x, y, 0.0), source);
    });
    CHECK(read);
    return read ? read.Value() : Optional<AssetId>();
}

bool QueryNear(const Optional<double>& value, double expected,
               double tolerance = QueryTolerance) noexcept {
    return value.HasValue() && math::Abs(*value - expected) <= tolerance;
}

// 위에서 아래로 쏜 복잡 ray의 닿은 높이다(안 닿으면 비움).
Optional<double> QueryTraceDown(const World& world, double x, double y) noexcept {
    QueryParams params;
    params.traceComplex = true;
    HitResult hit;
    if (!LineTraceFirst(world, Vec3d(x, y, QueryTraceTop), Vec3d(x, y, -QueryTraceTop),
                        QueryStaticBodies, params, hit)) {
        return NullOpt;
    }

    return hit.impactPoint.z;
}

} // namespace

// 칸 삼각형 보간이다(대각선 (x, y)–(x + 1, y + 1)): 칸 (1, 1)의 P1만 솟았으면 fx > fy
// 쪽(P0·P1·P3)만 높이가 있고 fx < fy 쪽(P0·P3·P2)은 0이다. 솟은 정점은 그 높이, 질의 Z는 높이와
// 상관없다. body ray와 같은 값이다.
TEST(Terrain_CollisionQueryHeightFollowsTriangles) {
    TerrainTestLogs logs;
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    TerrainTestWorld fixture(WorldKind::Editor, true, true, nullptr, &physics);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    Array<ObjectHandle> components(fixture.allocator);
    const IntVec2 bases[] = {IntVec2{0, 0}};
    auto actor = QuerySpawn(world, 1, QueryScaledRoot(), Span<const IntVec2>(bases), components);
    REQUIRE(actor);
    REQUIRE(QuerySetData(world, components[0], QueryBumpData(fixture.allocator)) ==
            ErrorCode::None);

    const double bump = QueryBumpQuads * QueryRootScale;
    // fx 0.75·fy 0.25: 무게 (1 − fx, fx − fy, fy)에서 P1 무게 0.5.
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), 175.0, 125.0), bump * 0.5));
    // fx 0.25·fy 0.75: P0·P3·P2 모두 0.
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), 125.0, 175.0), 0.0));
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), QueryBumpX * QueryRootScale,
                                  QueryBumpY * QueryRootScale),
                    bump));
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), 175.0, 125.0,
                                  TerrainHeightfieldSource::Complex, -QueryTraceTop),
                    bump * 0.5));

    // body ray와 같은 표면이다.
    const Optional<double> traced = QueryTraceDown(world, 175.0, 125.0);
    REQUIRE(traced.HasValue());
    CHECK(
        QueryNear(QueryHeightAt(world, actor.Value(), 175.0, 125.0), *traced, QueryTraceTolerance));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 칸 재질이다: 번호 0은 엔진 기본(빈 id — 값은 있다), 번호 1은 재질 B, 구멍 칸은 재질이 없지만
// 높이는 준다(경사 값).
TEST(Terrain_CollisionQueryMaterialsAndHoles) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    Array<ObjectHandle> components(fixture.allocator);
    const IntVec2 bases[] = {IntVec2{0, 0}};
    auto actor = QuerySpawn(world, 1, QueryScaledRoot(), Span<const IntVec2>(bases), components);
    REQUIRE(actor);
    REQUIRE(QuerySetData(world, components[0], QueryRampData(fixture.allocator)) ==
            ErrorCode::None);

    const Optional<AssetId> base = QueryMaterialAt(world, actor.Value(), 150.0, 250.0);
    REQUIRE(base.HasValue());
    CHECK(base->IsNull());
    const double otherX = (QueryOtherX + 0.5) * QueryRootScale;
    const double otherY = (QueryOtherY + 0.5) * QueryRootScale;
    CHECK(QueryMaterialAt(world, actor.Value(), otherX, otherY) ==
          Optional<AssetId>(QueryMaterialB));

    const double holeX = (QueryHoleX + 0.25) * QueryRootScale;
    const double holeY = (QueryHoleY + 0.5) * QueryRootScale;
    CHECK(!QueryMaterialAt(world, actor.Value(), holeX, holeY).HasValue());
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), holeX, holeY), holeX));
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), 150.0, 250.0), 150.0));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 형상 고르기와 빗나감이다: None은 늘 비움, 단순 형상이 없으면 Simple은 비움이고 있으면 단순
// 높이·재질 C(복잡은 그대로). 지형 밖·component 없는 칸·데이터 없음·없는 지형은 비움이다. 다른
// component 칸은 그 component 데이터로 답한다.
TEST(Terrain_CollisionQuerySourcesAndMisses) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    Array<ObjectHandle> components(fixture.allocator);
    const IntVec2 bases[] = {IntVec2{0, 0}, IntVec2{QueryQuads, 0}};
    auto actor = QuerySpawn(world, 1, QueryScaledRoot(), Span<const IntVec2>(bases), components);
    REQUIRE(actor);
    REQUIRE(components.Size() == 2u);

    // 데이터 없음.
    CHECK(!QueryHeightAt(world, actor.Value(), 150.0, 250.0).HasValue());
    CHECK(!QueryMaterialAt(world, actor.Value(), 150.0, 250.0).HasValue());

    REQUIRE(QuerySetData(world, components[0], QueryRampData(fixture.allocator)) ==
            ErrorCode::None);
    REQUIRE(QuerySetData(world, components[1], QueryRampData(fixture.allocator, QuerySecondLift)) ==
            ErrorCode::None);
    CHECK(!QueryHeightAt(world, actor.Value(), 150.0, 250.0, TerrainHeightfieldSource::None)
               .HasValue());
    CHECK(!QueryMaterialAt(world, actor.Value(), 150.0, 250.0, TerrainHeightfieldSource::None)
               .HasValue());
    CHECK(!QueryHeightAt(world, actor.Value(), 150.0, 250.0, TerrainHeightfieldSource::Simple)
               .HasValue());

    TerrainCollisionData both = QueryRampData(fixture.allocator);
    QueryAddSimple(both);
    REQUIRE(QuerySetData(world, components[0], Move(both)) == ErrorCode::None);
    CHECK(QueryNear(
        QueryHeightAt(world, actor.Value(), 150.0, 250.0, TerrainHeightfieldSource::Simple),
        QuerySimpleLift * QueryRootScale));
    CHECK(QueryMaterialAt(world, actor.Value(), 150.0, 250.0, TerrainHeightfieldSource::Simple) ==
          Optional<AssetId>(QueryMaterialC));
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), 150.0, 250.0), 150.0));

    // 두 번째 component 칸(로컬 x 8.5 → component x 1.5, 추가 높이 3).
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), 850.0, 250.0),
                    (1.5 + QuerySecondLift) * QueryRootScale));

    // 지형 밖(음수 칸·component 없는 칸)과 없는 지형.
    CHECK(!QueryHeightAt(world, actor.Value(), -50.0, 250.0).HasValue());
    CHECK(!QueryHeightAt(world, actor.Value(), 150.0, 750.0).HasValue());
    auto* subsystem = world.GetSubsystem<TerrainWorldSubsystem>();
    REQUIRE(subsystem != nullptr);
    CHECK(!subsystem
               ->CollisionHeightAtLocation(QueryGuid(2), Vec3d(150.0, 250.0, 0.0),
                                           TerrainHeightfieldSource::Complex)
               .HasValue());

    // 지형 Actor를 빌리지 않고 subsystem으로 불러도 같다.
    CHECK(QueryNear(subsystem->CollisionHeightAtLocation(QueryGuid(1), Vec3d(150.0, 250.0, 0.0),
                                                         TerrainHeightfieldSource::Complex),
                    150.0));

    // 데이터를 비우면 다시 비움이다.
    REQUIRE(world.With<TerrainCollisionComponent>(
        components[0],
        [](TerrainCollisionComponent& value) noexcept { value.ResetCollisionData(); }));
    CHECK(!QueryHeightAt(world, actor.Value(), 150.0, 250.0).HasValue());
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

// 회전(yaw·pitch)·이동한 지형이다: world 점을 frame 역변환한 로컬 (x, y)의 보간 높이를 frame으로
// 돌린 점의 Z다(기울인 지형은 world 수직선 위의 점이 아니다 — 4.6절 6).
TEST(Terrain_CollisionQueryFollowsTerrainFrame) {
    TerrainTestLogs logs;
    TerrainTestWorld fixture(WorldKind::Editor);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    Array<ObjectHandle> components(fixture.allocator);
    const IntVec2 bases[] = {IntVec2{0, 0}};
    const Transform root(
        Quatd::FromUnitAxisAngle(Vec3d(0.0, 0.0, 1.0),
                                 math::DegreesToRadians(QueryFrameYawDegrees)) *
            Quatd::FromUnitAxisAngle(Vec3d(0.0, 1.0, 0.0),
                                     math::DegreesToRadians(QueryFramePitchDegrees)),
        Vec3d(QueryFrameX, QueryFrameY, QueryFrameZ),
        Vec3d(QueryRootScale, QueryRootScale, QueryRootScale));
    auto actor = QuerySpawn(world, 1, root, Span<const IntVec2>(bases), components);
    REQUIRE(actor);
    REQUIRE(QuerySetData(world, components[0], QueryRampData(fixture.allocator)) ==
            ErrorCode::None);

    const Vec3d point = root.TransformPoint(Vec3d(1.5, 2.5, 0.0));
    auto local = root.TryInverseTransformPoint(point);
    REQUIRE(local);
    const double expected = root.TransformPoint(Vec3d(local.Value().x, local.Value().y, 1.5)).z;
    CHECK(QueryNear(QueryHeightAt(world, actor.Value(), point.x, point.y,
                                  TerrainHeightfieldSource::Complex, point.z),
                    expected));
    CHECK(logs.Errors() == 0);
    CHECK(logs.Warnings() == 0);
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::terrain_collision_query_tests_file
