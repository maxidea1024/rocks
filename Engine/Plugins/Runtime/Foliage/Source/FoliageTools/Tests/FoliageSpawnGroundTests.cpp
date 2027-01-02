// 다시 뿌리는 일이 땅을 기다리고 보는 시험이다(Docs/Design/Foliage 13.8절, 13.11절 FL5c): 아직
// 충돌이 없는 컴포넌트, 방금 지운 나무, 정점 색, 바뀐 메시, 지형, 평균 법선.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "FoliageFillTestSupport.h"
#include "FoliageSpawnJobTestSupport.h"
#include "FoliageTerrainTestSupport.h"

#include <Base/InitializerList.h>
#include <Material/Material.generated.h>
#include <Material/Material.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>

namespace rocks::test::foliage_spawn_ground_tests_file {

namespace {

using namespace rocks::test::foliage_spawn_job;

constexpr uint64 PlateMaterial = 0x7f58;
constexpr uint64 IceMaterial = 0x7f5b;
constexpr uint64 FirstFloor = 0x7f59;
constexpr uint64 SecondFloor = 0x7f5a;
constexpr double FloorScale = 15.0;

// 세 프레임 동안 땅을 기다리는지다.
bool WaitsForGround(FoliageSpawnJob& job) noexcept {
    for (usize tick = 0; tick < 3; ++tick) {
        auto stage = job.Tick(1'000'000'000);
        if (!stage || stage.Value() != FoliageSpawnStage::WaitingForGround) {
            return false;
        }
    }

    return true;
}

// 머티리얼과 물리 재질을 하나씩 더한다. 아무도 쥐지 않아, 가리킨 컴포넌트가 처음 읽는다.
bool AddMaterials(PlantAssets& plants, Span<MemoryBulkSource>) noexcept {
    ObjectRegistry& registry = *plants.env.source;
    const ObjectAccessContext access = registry.OwnerAccess();
    auto painted =
        NewPackage(registry, access, asset_test::FixedId(PlateMaterial), PackageKind::Cooked);
    auto icy = NewPackage(registry, access, asset_test::FixedId(IceMaterial), PackageKind::Cooked);
    if (!painted || !icy) {
        return false;
    }

    const ObjectHandle material = asset_test::Make<Material>(
        registry, GeneratedType<Material>::Id(), painted.Value().Handle(), "");
    const ObjectHandle ice = asset_test::Make<PhysicalMaterial>(
        registry, GeneratedType<PhysicalMaterial>::Id(), icy.Value().Handle(), "");
    return !material.IsNull() && !ice.IsNull() &&
           plants.cooked.Add(Move(painted.Value()), PlateMaterial) &&
           plants.cooked.Add(Move(icy.Value()), IceMaterial);
}

// x가 0보다 작은 쪽이 검고 나머지가 빨간 400 cm 바닥 둘이다. 얇은 충돌 상자가 있다.
bool AddSolidFloors(PlantAssets& plants, Span<MemoryBulkSource> bulks) noexcept {
    ObjectRegistry& registry = *plants.env.source;
    for (const uint64 id : {FirstFloor, SecondFloor}) {
        MemoryBulkSource& bulk = bulks[id == FirstFloor ? 0 : 1];
        const ObjectHandle made = plants.AddMesh(
            id,
            [&](StaticMesh& mesh, ObjectHandle handle) noexcept {
                CollisionBox box;
                box.size = Vec3d(foliage_fill::FloorHalf * 2.0, foliage_fill::FloorHalf * 2.0, 1.0);
                mesh.complexity = CollisionComplexity::SimpleAsComplex;
                return registry.AddElement(registry.OwnerAccess(), handle, mesh.materialSlots) &&
                       foliage_fill::FillFloor(mesh, bulk, true) &&
                       mesh.simpleCollision.boxes.TryPushBack(box);
            },
            &bulk);
        if (made.IsNull()) {
            return false;
        }
    }

    return true;
}

SoftObjectRef<StaticMesh> MeshRef(uint64 id) noexcept {
    SoftObjectRef<StaticMesh> mesh(FoliageAllocator());
    CHECK(mesh.TryAssign(asset_test::FixedId(id), StringView()));
    return mesh;
}

// rig의 판을 모두 덮는 색 바닥을 높이 z에 놓는다.
ObjectHandle AddSolidFloor(JobBench& rig, double z) noexcept {
    World& world = rig.Current();
    auto added = world.AddComponent<StaticMeshComponent>(rig.bench.surface.AddActor());
    CHECK(added && world.With<StaticMeshComponent>(
                       added.Value(), [z](StaticMeshComponent& floor) noexcept -> Result<void> {
                           // 컴포넌트의 기본은 움직이는 물체라 땅으로 보지 않는다.
                           auto set = floor.SetCollisionProfileName("BlockAll");
                           set = set ? floor.SetStaticMesh(MeshRef(FirstFloor)) : Move(set);
                           return set ? floor.SetRelativeTransform(
                                            Transform(Quatd::Identity(), Vec3d(0.0, 0.0, z),
                                                      Vec3d(FloorScale, FloorScale, 1.0)))
                                      : Move(set);
                       }));
    return added ? added.Value() : ObjectHandle{};
}

void FillRedGrass(FoliageTypeStaticMesh& type) noexcept {
    FillGrass(type);
    type.vertexColorMasks.red.enabled = true;
}

} // namespace

// 재질을 처음 읽는 컴포넌트에는 아직 충돌이 없다. 그사이 심으면 광선이 바위를 지나간다.
TEST(FoliageTools_SpawningWaitsForTheMaterials) {
    JobBench rig(&FillGrass, &AddMaterials);
    World& world = rig.Current();
    REQUIRE(rig.Respawn().added > 50);
    SoftObjectRef<MaterialBase> material(FoliageAllocator());
    SoftObjectRef<Object> ice(FoliageAllocator());
    REQUIRE(material.TryAssign(asset_test::FixedId(PlateMaterial), StringView()) &&
            ice.TryAssign(asset_test::FixedId(IceMaterial), StringView()));
    REQUIRE(world.With<ProceduralMeshComponent>(
        rig.plate, [&material](ProceduralMeshComponent& plate) noexcept {
            return plate.SetMaterial(0, material);
        }));
    FoliageSpawnJob painted = rig.Begin();
    CHECK(WaitsForGround(painted));
    REQUIRE(rig.bench.surface.rig.Settle());
    REQUIRE(RunToEnd(painted) == ErrorCode::None);
    CHECK(rig.Compare(painted).IsEmpty());

    const ObjectHandle box =
        rig.bench.surface.AddBox(Vec3d(0.0, 0.0, 5000.0), Vec3d(10.0, 10.0, 10.0));
    REQUIRE(world.With<BoxComponent>(
        box, [&ice](BoxComponent& value) noexcept { return value.SetPhysMaterialOverride(ice); }));
    FoliageSpawnJob slippery = rig.Begin();
    CHECK(WaitsForGround(slippery));
    REQUIRE(rig.bench.surface.rig.Settle());
    CHECK(RunToEnd(slippery) == ErrorCode::None);
}

// 방금 지운 나무의 충돌은 다음 Tick까지 남는다. 그동안 기다린다.
TEST(FoliageTools_SpawningWaitsForRemovedTreesToGo) {
    JobBench rig([](FoliageTypeStaticMesh& type) noexcept {
        FillGrass(type);
        type.collisionWithWorld = true;
    });
    REQUIRE(rig.bench.type.TryAssign(asset_test::FixedId(TreeType), StringView()));
    const usize planted = rig.Respawn().added;
    REQUIRE(planted > 50 && rig.bench.surface.rig.Settle() && rig.bench.surface.rig.Tick());
    const ObjectHandle other =
        AddForestVolume(rig.Current(), Vec3d::Zero(), Vec3d(3000.0, 3000.0, 100.0));
    const Span<const ObjectHandle> volumes(&other, 1);
    REQUIRE(ClearFoliageVolumes(rig.Current(), rig.bench.sink, rig.bench.search,
                                Span<const ObjectHandle>(&rig.volume, 1)));
    CHECK(rig.bench.CountAll() == 0 && rig.bench.surface.rig.Foliage().HasPendingInstances());
    FoliageSpawnJob job = rig.Begin(volumes);
    CHECK(WaitsForGround(job));
    REQUIRE(rig.bench.surface.rig.Tick());
    CHECK(!rig.bench.surface.rig.Foliage().HasPendingInstances());
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    CHECK(job.Progress().planted == planted);
}

// 정점 색의 규칙을 지킨다. 심다가 메시가 바뀌면 그것이 읽힐 때까지 기다렸다가 처음부터 심는다.
TEST(FoliageTools_SpawningReadsTheVertexColors) {
    JobBench rig(&FillRedGrass, &AddSolidFloors);
    const ObjectHandle floor = AddSolidFloor(rig, 20.0);
    REQUIRE(rig.bench.surface.rig.Settle());
    FoliageSpawnJob job = rig.Begin();
    while (job.Progress().planted < 5) {
        REQUIRE(job.Tick(0));
    }

    REQUIRE(rig.Current().With<StaticMeshComponent>(floor, [](StaticMeshComponent& mesh) noexcept {
        return mesh.SetStaticMesh(MeshRef(SecondFloor));
    }));
    job.RestartPlacing();
    CHECK(WaitsForGround(job));
    REQUIRE(rig.bench.surface.rig.Settle());
    REQUIRE(RunToEnd(job) == ErrorCode::None);
    CHECK(rig.Apply(job).added > 20);
    const double border = -static_cast<double>(foliage_fill::SquareSide) * FloorScale;
    for (const FoliageInstanceKey& key : AllKeys(rig.bench)) {
        const Vec3d place = PlaceOf(rig.Current(), key);
        CHECK(place.x > border && IsNear(place.z, 20.5));
    }
}

// 볼륨이 지형을 받지 않으면 그 위에 심지 않는다.
TEST(FoliageTools_VolumesCanLeaveTheTerrainBare) {
    PlacerBench rig;
    REQUIRE(!foliage_terrain::SpawnTerrain(rig.Current(), true, 128).IsNull());
    rig.volume = SpawnVolumeAt<FoliageVolume>(
        rig.Current(), BoxAt(Vec3d(350.0, 350.0, 0.0), Vec3d(300.0, 300.0, 100.0)));
    CHECK(rig.Lands(450.0, 450.0));
    rig.EditVolume([](FoliageVolume& value) noexcept { value.allowTerrain = false; });
    CHECK(!rig.Lands(450.0, 450.0));
}

// 평균 법선을 쓰는 종류는 둘레의 기울기를 섞는다.
TEST(FoliageTools_SpotsAverageTheNormal) {
    PlacerBench rig;
    (void)rig.bench.surface.AddPlate(0.0, -200.0, 200.0);
    (void)rig.bench.surface.AddPlate(200.0, 200.0, 200.0, {}, 1.0f);
    const auto leaning = [&rig](bool averages) noexcept {
        rig.SetRules([averages](FoliageTypeStaticMesh& type) noexcept {
            type.alignToNormal = true;
            type.randomYaw = false;
            type.alignMaxAngle = 0.0f;
            type.averageNormal = averages;
            type.averageNormalSingleComponent = false;
            type.averageNormalSampleCount = 32;
        });
        const auto plant = rig.Drop(PlacerBench::SpotAt(-5.0, 0.0));
        CHECK(plant);
        return plant ? static_cast<double>(
                           plant->plant.rotation.RotateVector(Vec3(0.0f, 0.0f, 1.0f)).z)
                     : 0.0;
    };
    CHECK(IsNear(leaning(false), 1.0));
    const double averaged = leaning(true);
    CHECK(averaged < 0.99 && averaged > 0.7);
}

} // namespace rocks::test::foliage_spawn_ground_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
