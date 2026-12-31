// 닿은 면에서 읽는 값의 시험이다(Docs/Design/Foliage 9.5절, 9.11절 FL2b): 밑동 반지름, 놓을 자리의
// 충돌 검사, 정점 색, 지형 가중치.
#include "FoliageSurfaceTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>

#if ROCKS_WITH_EDITOR_DATA
#include <AssetRuntime/MemoryBulkSource.h>
#include <Collision/BodyMaterial.h>
#include <FoliageTools/Surface/FoliageFitCheck.h>
#include <FoliageTools/Surface/FoliageFootprint.h>
#include <FoliageTools/Surface/FoliageTerrainWeights.h>
#include <FoliageTools/Surface/FoliageVertexColors.h>
#include <Mesh/Tests/StaticMeshLodTestSupport.h>
#include <Terrain/Actors/Terrain.generated.h>
#include <Terrain/Actors/TerrainProxy.generated.h>
#include <Terrain/Components/TerrainCollisionComponent.generated.h>
#include <Terrain/Components/TerrainCollisionData.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Edit/TerrainComponentEditData.h>
#include <Terrain/Tests/TerrainWorldTestSupport.h>
#include <World/Physics/HeightfieldData.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::test::foliage_surface_value_tests_file {

namespace {

using namespace rocks::test::foliage_surface;
using namespace static_mesh_lod_test_support;

constexpr uint64 WallMesh = 0x7f31;
constexpr uint64 BareMesh = 0x7f32;
constexpr float WallSide = 100.0f;

// 지형 component 한 변의 quad 수와 배율이다. quad 하나가 1 m다.
constexpr int32 TerrainQuads = 7;
constexpr double TerrainScale = 100.0;
constexpr Guid TerrainId{0x464f4c5445525241ull, 1};
constexpr AssetId GrassLayer{Guid{0x464f4c4c41594552ull, 1}};
constexpr AssetId RockLayer{Guid{0x464f4c4c41594552ull, 2}};

FoliageFitShape TrunkShape(double radius = 10.0) noexcept {
    FoliageFitShape shape;
    shape.footprint.radius = radius;
    shape.bounds.origin = Vec3d(0.0, 0.0, 50.0);
    shape.bounds.boxExtent = Vec3d(radius, radius, 50.0);
    shape.bounds.sphereRadius = 60.0;
    return shape;
}

struct FitAnswer {
    bool supported = false;
    bool clear = false;
};

// (x, 0)에 닿은 면에 놓아 본다.
FitAnswer Fit(SurfaceBench& bench, double x, const FoliageFitShape& shape,
              FoliageFitPose pose = {}) noexcept {
    FoliageSurfaceTracer tracer(bench.Current());
    FoliageSurfaceQuery query = SurfaceBench::Down(x, 0.0);
    query.self = pose.self;
    auto hit = tracer.Trace(query);
    CHECK(hit && hit.Value());
    if (!hit || !hit.Value()) {
        return {};
    }

    pose.ground = hit.Value()->position;
    auto supported = IsFoliageSupported(tracer, *hit.Value(), shape, pose);
    auto clear = IsFoliageClear(tracer, *hit.Value(), shape, pose);
    auto fits = DoesFoliageFit(tracer, *hit.Value(), shape, pose);
    CHECK(supported && clear && fits);
    FitAnswer answer;
    answer.supported = supported && supported.Value();
    answer.clear = clear && clear.Value();
    CHECK(fits && fits.Value() == (answer.supported && answer.clear));
    return answer;
}

// 세로 벽이다: x = 0 평면의 y ∈ [0, 100], z ∈ [0, 100]. 색은 y를 따라 빨강이, z를 따라 초록이
// 0에서 200까지 오른다. 충돌은 벽을 감싸는 얇은 상자다.
bool FillWall(StaticMesh& mesh, MemoryBulkSource& bulk, bool colored) noexcept {
    LodVertex vertices[4];
    vertices[0].position = Vec3(0.0f, 0.0f, 0.0f);
    vertices[1].position = Vec3(0.0f, WallSide, 0.0f);
    vertices[2].position = Vec3(0.0f, WallSide, WallSide);
    vertices[3].position = Vec3(0.0f, 0.0f, WallSide);
    for (LodVertex& vertex : vertices) {
        vertex.color = Color(static_cast<uint8>(vertex.position.y * 2.0f),
                             static_cast<uint8>(vertex.position.z * 2.0f), 7, 9);
    }

    constexpr uint32 Triangles[] = {0, 1, 2, 0, 2, 3};
    auto lod = mesh.renderData.lods.TryEmplaceBack(mesh.renderData.lods.GetAllocator());
    Array<uint8> bytes(FoliageAllocator());
    LodLayout layout;
    layout.colors = colored;
    if (!lod || !WriteLod(*lod.Value(), bytes, Span<const LodVertex>(vertices),
                          Span<const uint32>(Triangles), layout)) {
        return false;
    }

    MeshRenderSection section;
    section.triangleCount = 2;
    section.maxVertex = 3;
    section.enableCollision = true;
    auto stored = bulk.Add(Move(bytes));
    if (!stored || !lod.Value()->sections.TryPushBack(section)) {
        return false;
    }

    lod.Value()->data = stored.Value();
    mesh.renderData.box = Box<double>(Vec3d(-1.0, 0.0, 0.0), Vec3d(1.0, WallSide, WallSide));
    mesh.renderData.sphereRadius = 80.0;
    CollisionBox box;
    box.center = Vec3d(0.0, 50.0, 50.0);
    box.size = Vec3d(1.0, WallSide, WallSide);
    mesh.complexity = CollisionComplexity::SimpleAsComplex;
    return mesh.simpleCollision.boxes.TryPushBack(box).IsOk();
}

// 색이 있는 벽과 없는 벽을 구운 에셋이다.
struct WallAssets {
    WallAssets() noexcept : wallBulk(allocator), bareBulk(allocator), plants(0x464f4c37ull) {
        for (const uint64 id : {WallMesh, BareMesh}) {
            const bool colored = id == WallMesh;
            MemoryBulkSource& bulk = colored ? wallBulk : bareBulk;
            ObjectRegistry& registry = *plants.env.source;
            const ObjectHandle made = plants.AddMesh(
                id,
                [&](StaticMesh& mesh, ObjectHandle handle) noexcept {
                    return registry.AddElement(registry.OwnerAccess(), handle,
                                               mesh.materialSlots) &&
                           FillWall(mesh, bulk, colored);
                },
                &bulk);
            REQUIRE(!made.IsNull());
        }

        REQUIRE(plants.cooked.Publish());
    }

    SystemAllocator allocator;
    MemoryBulkSource wallBulk;
    MemoryBulkSource bareBulk;
    PlantAssets plants;
};

struct WallBench {
    WallBench() noexcept
        : physics(PhysicsWorldSubsystem::Type()),
          rig(assets.plants, WorldKind::Editor, Span<const WorldSubsystemType>(&physics, 1)) {
        REQUIRE(rig.isReady);
    }

    template <class T>
    ObjectHandle Add(uint64 mesh, const Transform& place) noexcept {
        auto actor = rig.world->SpawnActor<Actor>();
        auto added = actor ? rig.world->AddComponent<T>(actor.Value())
                           : Result<ObjectHandle>::Failure(actor.Error());
        SoftObjectRef<StaticMesh> value(assets.allocator);
        CHECK(added && value.TryAssign(asset_test::FixedId(mesh), StringView()) &&
              rig.world->With<T>(added.Value(), [&](T& component) noexcept -> Result<void> {
                  auto set = component.SetStaticMesh(value);
                  return set ? component.SetRelativeTransform(place) : Move(set);
              }));
        return added ? added.Value() : ObjectHandle{};
    }

    // component의 메시 공간 자리 point에 메시 공간 법선 +X로 닿은 것으로 보고 색을 읽는다.
    Result<Optional<Color>> ColorAt(ObjectHandle component, const Transform& place,
                                    const Vec3d& point) noexcept {
        FoliageSurfaceHit hit;
        hit.kind = FoliageSurfaceKind::Mesh;
        hit.surface.component = component;
        hit.position = place.TransformPoint(point);
        hit.normal = place.TransformDirection(Vec3d(1.0, 0.0, 0.0));
        FoliageVertexColors colors(*rig.world);
        return colors.ColorAt(hit);
    }

    WallAssets assets;
    WorldSubsystemType physics;
    FoliageWorldRig rig;
};

bool IsColor(const Result<Optional<Color>>& read, int32 red, int32 green) noexcept {
    return read && read.Value() && math::Abs(static_cast<int32>(read.Value()->r) - red) <= 1 &&
           math::Abs(static_cast<int32>(read.Value()->g) - green) <= 1 && read.Value()->b == 7 &&
           read.Value()->a == 9;
}

usize TerrainVertex(int32 x, int32 y) noexcept {
    return static_cast<usize>(y * (TerrainQuads + 1) + x);
}

// 원점에서 시작하는 평평한 지형이다. 풀 layer는 정점 (2, 1)이 1이고 바위 layer는 정점 (2, 1)이
// 0.2이고 나머지는 0이다. weighted가 거짓이면 편집 데이터가 없어 가중치를 읽지 못한다.
ObjectHandle SpawnTerrain(World& world, bool weighted) noexcept {
    auto spawned = world.SpawnActorDeferred<Terrain>();
    if (!spawned) {
        return {};
    }

    const ObjectHandle actor = spawned.Value();
    auto root = world.With<TerrainProxy>(actor, [](TerrainProxy& proxy) noexcept {
        proxy.terrainGuid = TerrainId;
        proxy.componentSizeQuads = TerrainQuads;
        proxy.subsectionSizeQuads = TerrainQuads;
        proxy.numSubsections = 1;
        return proxy.SceneRootHandle();
    });
    const Transform place(Quatd::Identity(), Vec3d::Zero(),
                          Vec3d(TerrainScale, TerrainScale, TerrainScale));
    if (!root || !world.With<SceneComponent>(root.Value(), [&](SceneComponent& scene) noexcept {
            return scene.SetRelativeTransform(place);
        })) {
        return {};
    }

    const Transform local(Quatd::Identity(),
                          TerrainComponent::ExpectedRelativeLocation(IntVec2{0, 0}, IntVec2{0, 0}),
                          Vec3d::One());
    auto shown = world.AddComponent<TerrainComponent>(actor);
    auto solid = world.AddComponent<TerrainCollisionComponent>(actor);
    if (!shown || !solid) {
        return {};
    }

    const bool filled =
        world
            .With<TerrainComponent>(
                shown.Value(),
                [&](TerrainComponent& component) noexcept -> Result<void> {
                    if (auto placed = component.SetRelativeTransform(local); !placed || !weighted) {
                        return placed;
                    }

                    auto data = TerrainComponentEditData::TryCreate(TerrainQuads);
                    if (!data) {
                        return Result<void>::Failure(data.Error());
                    }

                    for (const AssetId& layer : {GrassLayer, RockLayer}) {
                        TerrainMergedWeights weights;
                        weights.layerInfo = layer;
                        if (auto sized =
                                weights.weights.TryResize(TerrainVertex(0, TerrainQuads + 1));
                            !sized) {
                            return sized;
                        }

                        weights.weights[TerrainVertex(2, 1)] =
                            static_cast<uint8>(layer == GrassLayer ? 255 : 51);
                        if (auto pushed = data.Value().merged.weights.TryPushBack(Move(weights));
                            !pushed) {
                            return pushed;
                        }
                    }

                    return component.SetEditData(Move(data.Value()));
                })
            .IsOk() &&
        world.With<TerrainCollisionComponent>(solid.Value(),
                                              [&](TerrainCollisionComponent& value) noexcept {
                                                  return value.SetRelativeTransform(local);
                                              }) &&
        world.FinishSpawning(actor);
    if (!filled) {
        return {};
    }

    TerrainCollisionData data(FoliageAllocator());
    data.collisionSizeQuads = TerrainQuads;
    data.collisionScale = 1.0f;
    data.cachedLocalBox =
        Box<double>(Vec3d(0.0, 0.0, -1.0), Vec3d(TerrainQuads, TerrainQuads, 1.0));
    CHECK(data.heights.TryResize(TerrainVertex(0, TerrainQuads + 1)) &&
          data.cellMaterials.TryResize(static_cast<usize>(TerrainQuads) * TerrainQuads) &&
          data.materials.TryPushBack(BodyMaterial{}));
    for (uint16& height : data.heights) {
        height = static_cast<uint16>(HeightfieldZeroHeight);
    }

    const bool set =
        world
            .With<TerrainCollisionComponent>(solid.Value(),
                                             [&](TerrainCollisionComponent& value) noexcept {
                                                 return value.SetCollisionData(Move(data));
                                             })
            .IsOk();
    return set ? solid.Value() : ObjectHandle{};
}

} // namespace

TEST(FoliageTools_FootprintIsTheLowestPart) {
    // 아래쪽 넷은 (−40..−20, −30..−10)이고, 위의 넓은 가지는 보지 않는다. 모두 음수여도 맞는다.
    const Vec3 trunk[] = {Vec3(-40.0f, -30.0f, -100.0f),  Vec3(-20.0f, -30.0f, -100.0f),
                          Vec3(-20.0f, -10.0f, -95.0f),   Vec3(-40.0f, -10.0f, -91.0f),
                          Vec3(-500.0f, -500.0f, -50.0f), Vec3(-1.0f, -1.0f, 0.0f)};
    const FoliageFootprint foot = MeasureFoliageFootprint(Span<const Vec3>(trunk));
    CHECK(IsNear(foot.center.x, -30.0) && IsNear(foot.center.y, -20.0));
    CHECK(IsNear(foot.radius, math::Sqrt(200.0)));

    // 높이가 없는 메시는 전체가 밑동이다.
    const Vec3 flat[] = {Vec3(0.0f, 0.0f, 5.0f), Vec3(60.0f, 0.0f, 5.0f), Vec3(60.0f, 80.0f, 5.0f)};
    const FoliageFootprint whole = MeasureFoliageFootprint(Span<const Vec3>(flat));
    CHECK(IsNear(whole.center.x, 30.0) && IsNear(whole.center.y, 40.0));
    CHECK(IsNear(whole.radius, 50.0));

    const FoliageFootprint none = MeasureFoliageFootprint(Span<const Vec3>());
    CHECK(none.radius == 0.0 && none.center == Vec2d(0.0, 0.0));
}

TEST(FoliageTools_FitRejectsLedges) {
    SurfaceBench bench;
    (void)bench.AddPlate(0.0, 0.0, 200.0);
    CHECK(Fit(bench, 0.0, TrunkShape()).supported);
    // 밑동의 한쪽이 가장자리 밖이다.
    CHECK(!Fit(bench, 195.0, TrunkShape()).supported);
    FoliageFitPose large;
    large.scale = Vector3<float>(3.0f, 3.0f, 3.0f);
    CHECK(Fit(bench, 185.0, TrunkShape()).supported);
    CHECK(!Fit(bench, 185.0, TrunkShape(), large).supported);
    CHECK(Fit(bench, 195.0, TrunkShape(0.0)).supported);

    // 옆 칸의 다른 판은 같은 바닥이 아니다.
    (void)bench.AddPlate(0.0, 500.0, 299.0);
    CHECK(!Fit(bench, 199.0, TrunkShape()).supported);
}

// 띄우거나 파묻은 나무도 평지에서는 받아진다.
TEST(FoliageTools_FitIgnoresTheZOffsetOnFlatGround) {
    SurfaceBench bench;
    (void)bench.AddPlate(0.0);
    for (const float offset : {-300.0f, -15.0f, 15.0f, 300.0f}) {
        FoliageFitPose pose;
        pose.zOffset = offset;
        CHECK(Fit(bench, 0.0, TrunkShape(), pose).supported);
    }
}

// 45도보다 완만한 비탈에서는 똑바로 선 나무도 기울인 나무도 받고, 가파른 비탈에서는 위쪽 자리가
// 땅에 묻혀 거절한다(UE와 같다).
TEST(FoliageTools_FitFollowsTheSlope) {
    FoliageFitPose aligned;
    aligned.alignToNormal = true;
    // 위쪽 축을 기울기 0.8인 비탈의 법선으로 돌린다.
    aligned.rotation = Quaternion<float>(0.0f, -0.33100694f, 0.0f, 0.94362832f);
    SurfaceBench gentle;
    (void)gentle.AddPlate(0.0, 0.0, 200.0, {}, 0.8f);
    CHECK(Fit(gentle, 0.0, TrunkShape()).supported);
    CHECK(Fit(gentle, 0.0, TrunkShape(), aligned).supported);

    SurfaceBench steep;
    (void)steep.AddPlate(0.0, 0.0, 200.0, {}, 2.0f);
    CHECK(!Fit(steep, 0.0, TrunkShape()).supported);
}

TEST(FoliageTools_FitSeesWhatTheTreeOverlaps) {
    SurfaceBench bench;
    (void)bench.AddPlate(0.0);
    // x = 20부터의 벽이다. 반 폭 10인 나무는 x = 15에서 겹친다.
    (void)bench.AddBox(Vec3d(70.0, 0.0, 60.0), Vec3d(50.0, 100.0, 50.0));
    CHECK(Fit(bench, 0.0, TrunkShape()).clear && !Fit(bench, 15.0, TrunkShape()).clear);
    FoliageFitShape narrow = TrunkShape();
    narrow.collisionScale = Vec3d(0.3, 0.3, 1.0);
    CHECK(Fit(bench, 15.0, narrow).clear);

    // 벽보다 높이 띄우면 겹치지 않는다. 벽은 z = 110까지다.
    FoliageFitPose lifted;
    lifted.zOffset = 120.0f;
    CHECK(Fit(bench, 15.0, TrunkShape(), lifted).clear);
}

// 이미 놓은 나무는 자신의 충돌에 막히지 않고, 옆의 나무에는 막힌다.
TEST(FoliageTools_FitIgnoresTheInstanceItself) {
    SurfaceBench bench;
    const ObjectHandle plate = bench.AddPlate(0.0);
    const ObjectHandle first = bench.rig.Part(bench.AddTree(Vec3d(0.0, 0.0, 0.0), plate), 0);
    FoliageFitPose pose;
    pose.self = FoliageSurfaceItem{first, 0};
    CHECK(Fit(bench, 0.0, TrunkShape(), pose).clear);
    (void)bench.AddTree(Vec3d(15.0, 0.0, 0.0), plate, 1);
    CHECK(!Fit(bench, 0.0, TrunkShape(), pose).clear);
}

TEST(FoliageTools_VertexColorsBlendOnAVerticalWall) {
    WallBench bench;
    const Transform place(Quatd(0.0, 0.0, 0.70710678118654752, 0.70710678118654752),
                          Vec3d(300.0, -50.0, 20.0), Vec3d(2.0, 3.0, 0.5));
    const ObjectHandle wall = bench.Add<StaticMeshComponent>(WallMesh, place);
    CHECK(bench.ColorAt(wall, place, Vec3d(0.0, 25.0, 10.0)).Error() == ErrorCode::NotReady);
    REQUIRE(bench.rig.Settle());
    CHECK(IsColor(bench.ColorAt(wall, place, Vec3d(0.0, 25.0, 10.0)), 50, 20));
    CHECK(IsColor(bench.ColorAt(wall, place, Vec3d(0.0, 40.0, 90.0)), 80, 180));
    // 충돌 상자의 겉면처럼 조금 떨어진 자리도 찾고, 멀면 찾지 않는다.
    CHECK(IsColor(bench.ColorAt(wall, place, Vec3d(0.5, 50.0, 50.0)), 100, 100));
    auto far = bench.ColorAt(wall, place, Vec3d(30.0, 50.0, 50.0));
    CHECK(far && !far.Value());
}

TEST(FoliageTools_VertexColorsAreOptional) {
    WallBench bench;
    const Transform place;
    const ObjectHandle bare = bench.Add<StaticMeshComponent>(BareMesh, place);
    // 정점이 없는 메시다.
    const ObjectHandle empty = bench.Add<StaticMeshComponent>(PlantMesh, place);
    REQUIRE(bench.rig.Settle());
    auto none = bench.ColorAt(bare, place, Vec3d(0.0, 50.0, 50.0));
    CHECK(none && !none.Value());
    auto missing = bench.ColorAt(empty, place, Vec3d(0.0, 0.0, 0.0));
    CHECK(!missing || !missing.Value());
    auto other = bench.ColorAt(ObjectHandle{}, place, Vec3d(0.0, 0.0, 0.0));
    CHECK(other && !other.Value());
}

// 휜 메시는 휜 자리에서 찾는다. 벽을 z를 따라 +x로 눕힌다.
TEST(FoliageTools_VertexColorsFollowABentMesh) {
    WallBench bench;
    const ObjectHandle wall = bench.Add<SplineMeshComponent>(WallMesh, Transform{});
    Vec3d middle;
    REQUIRE(bench.rig.world->With<SplineMeshComponent>(
        wall, [](SplineMeshComponent& mesh) noexcept -> Result<void> {
            return mesh.SetStartAndEnd(Vec3d(0.0, 0.0, 0.0), Vec3d(0.0, 200.0, 0.0),
                                       Vec3d(0.0, 200.0, 0.0), Vec3d(0.0, 200.0, 0.0));
        }));
    REQUIRE(bench.rig.Settle());
    Vec3d outward;
    REQUIRE(bench.rig.world->With<SplineMeshComponent>(
        wall, [&](const SplineMeshComponent& mesh) noexcept {
            const SplineMeshCurve curve = mesh.Curve();
            middle = curve.DeformPoint(Vec3d(0.0, 30.0, 60.0));
            // 벽 위의 두 방향으로 법선을 얻는다.
            const Vec3d alongY = curve.DeformPoint(Vec3d(0.0, 31.0, 60.0)) - middle;
            const Vec3d alongZ = curve.DeformPoint(Vec3d(0.0, 30.0, 61.0)) - middle;
            outward = Cross(alongY, alongZ);
        }));
    REQUIRE(outward.Length() > 0.0);
    FoliageSurfaceHit hit;
    hit.kind = FoliageSurfaceKind::Mesh;
    hit.surface.component = wall;
    hit.position = middle;
    hit.normal = outward * (1.0 / outward.Length());
    FoliageVertexColors colors(*bench.rig.world);
    CHECK(IsColor(colors.ColorAt(hit), 60, 120));
}

TEST(FoliageTools_TerrainWeightsAreReadAtTheHit) {
    TerrainTestLogs logs;
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    TerrainTestWorld fixture(WorldKind::Editor, true, true, nullptr, &physics);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle ground = SpawnTerrain(world, true);
    REQUIRE(!ground.IsNull());

    FoliageSurfaceTracer tracer(world);
    const FoliageSurfaceFilter usual;
    FoliageSurfaceQuery query = SurfaceBench::Down(200.0, 150.0);
    query.filter = &usual;
    auto found = tracer.Trace(query);
    REQUIRE(found && found.Value());
    const FoliageSurfaceHit hit = *found.Value();
    CHECK(hit.kind == FoliageSurfaceKind::Terrain && hit.surface.component == ground);
    CHECK(hit.base.component == ground && IsNear(hit.position.z, 0.0));
    FoliageSurfaceFilter meshes;
    meshes.terrain = false;
    query.filter = &meshes;
    auto filtered = tracer.Trace(query);
    CHECK(filtered && !filtered.Value());

    // 정점 (2, 1)과 (2, 2)의 가운데다.
    FoliageTerrainWeights weights(world);
    const AssetId both[] = {RockLayer, AssetId{}, GrassLayer};
    auto largest = weights.Largest(hit, Span<const AssetId>(both));
    CHECK(largest && largest.Value() && IsNear(*largest.Value(), 0.5));
    auto rock = weights.Largest(hit, Span<const AssetId>(both, 1));
    CHECK(rock && rock.Value() && IsNear(*rock.Value(), 0.1));
    auto none = weights.Largest(hit, Span<const AssetId>());
    CHECK(none && none.Value() && *none.Value() == 0.0f);
    FoliageSurfaceHit mesh = hit;
    mesh.kind = FoliageSurfaceKind::Mesh;
    auto other = weights.Largest(mesh, Span<const AssetId>(both));
    CHECK(other && !other.Value());
    CHECK(logs.Errors() == 0);
    REQUIRE(world.Shutdown());
}

// 읽지 못한 컴포넌트의 가중치는 0이고 Warning이 되풀이되지 않는다.
TEST(FoliageTools_TerrainWeightsAskAnUnreadableComponentOnce) {
    TerrainTestLogs logs;
    const WorldSubsystemType physics = PhysicsWorldSubsystem::Type();
    TerrainTestWorld fixture(WorldKind::Editor, true, true, nullptr, &physics);
    REQUIRE(fixture.Ready());
    World& world = *fixture.world;
    const ObjectHandle ground = SpawnTerrain(world, false);
    REQUIRE(!ground.IsNull());
    FoliageSurfaceTracer tracer(world);
    auto found = tracer.Trace(SurfaceBench::Down(200.0, 150.0));
    REQUIRE(found && found.Value());
    FoliageTerrainWeights weights(world);
    auto first = weights.Largest(*found.Value(), Span<const AssetId>(&GrassLayer, 1));
    CHECK(first && first.Value() && *first.Value() == 0.0f);
    const uint32 warnings = logs.Warnings();
    for (int32 index = 0; index < 10; ++index) {
        auto again = weights.Largest(*found.Value(), Span<const AssetId>(&GrassLayer, 1));
        CHECK(again && again.Value() && *again.Value() == 0.0f);
    }

    CHECK(logs.Warnings() == warnings);
    REQUIRE(world.Shutdown());
}

} // namespace rocks::test::foliage_surface_value_tests_file
#endif
