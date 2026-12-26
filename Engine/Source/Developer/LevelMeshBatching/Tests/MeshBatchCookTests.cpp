#include "../../PrefabEditor/Tests/PrefabLevelCookTestRig.h"
#include "MeshBatchTestScene.h"

#include <AssetRuntime/PackageLoad.h>
#include <AssetRuntime/PackageReader.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <Physics/PhysicsWorldSubsystem.h>
#include <PrefabEditor/PrefabRebase.h>
#include <Serialization/Archive.h>
#include <World/Physics/HitResult.h>
#include <World/Physics/QueryFilter.h>
#include <World/Physics/QueryParams.h>
#include <World/Physics/WorldCollision.h>
#include <World/Primitives/PrimitiveComponent.generated.h>

// 묶은 prefab의 쿠킹, 게임 World, 전파 시험이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md
// 16.43.6절): 원본 레벨이 쿠킹에 딸려 가지 않고, 게임에서 인스턴스마다 충돌하며, 다시 묶은 내용이
// 이미 놓인 인스턴스에 퍼진다.
namespace rocks::mesh_batch_test::mesh_batch_cook_file {

namespace {

using prefab_level_cook_test::CookAsset;
using prefab_level_cook_test::CookOutput;
using prefab_level_cook_test::CookRig;

constexpr uint64 AuthorSalt = 100;
constexpr uint64 PlacedSalt = 101;
constexpr uint64 PlacedLevelId = 5881;
constexpr const char* PlacedLevelPath = "/Game/Maps/BatchPlaced";
constexpr ContextId LoadContext{0x4d42434bull, 1};
constexpr ContextId GameContext{0x4d42434bull, 2};
constexpr ContextId MeshContext{0x4d42434bull, 3};
constexpr double CookSpacing = 500.0;
constexpr double PlacedY = 4000.0;
// 메시 상자의 반 길이와 세로 trace의 높이(cm)다.
constexpr double MeshHalf = 10.0;
constexpr double TraceHeight = 100.0;

Transform CookSlot(int32 index) noexcept {
    return At(CookSpacing * double(index), 0.0, 0.0);
}

bool SaveThreeChairs(MeshBatchScene& scene) noexcept {
    LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
    if (!author.ready) {
        return false;
    }

    for (int32 index = 0; index < 3; ++index) {
        author.Mesh(ChairMesh, CookSlot(index));
    }

    return author.Save();
}

// 쿠킹한 prefab을 읽어 게임 원형으로 만든다. 읽은 패키지와 원형 캐시를 쥔다.
struct CookedPrefab {
    CookedPrefab(PlacementScene& scene, Span<const uint8> bytes) noexcept
        : registry(scene.env.allocator, scene.env.types, LoadContext, LoadOptions(scene)),
          cache(scene.env.allocator) {
        Allocator& allocator = scene.env.allocator;
        Array<uint8> copy(allocator);
        if (!copy.TryAppend(bytes)) {
            return;
        }

        PackageLoadOptions options;
        options.read.expectedKind = PackageKind::Cooked;
        PackageLoadState state(allocator, registry, scene.env.types, registry.OwnerAccess(),
                               options);
        if (!state.Prepare(Move(copy), nullptr)) {
            return;
        }

        ConstructionContext transaction(registry, registry.OwnerAccess());
        PackageLoadState* states[] = {&state};
        ObjectHandle handles[1] = {};
        if (!InstantiatePackages(transaction, Span<PackageLoadState* const>(states, 1), nullptr,
                                 Span<ObjectHandle>(handles), nullptr) ||
            !transaction.Commit(Span<ObjectHandle>(handles), Span<RootRef<Object>>(root))) {
            return;
        }

        auto child = registry.FindChild(registry.OwnerAccess(), handles[0], StringView());
        const Package* package = Pointer<Package>(registry, handles[0]);
        const PrefabAsset* asset = child ? Pointer<PrefabAsset>(registry, child.Value()) : nullptr;
        if (package == nullptr || asset == nullptr) {
            return;
        }

        auto made = GetPrefabArchetype(cache, allocator, scene.env.types,
                                       ClassDefaultsConfiguration::Cooked, *package, *asset,
                                       FixedId(BatchPrefabId));
        if (made) {
            archetype = Move(made.Value());
        }
    }

    ~CookedPrefab() {
        archetype.Reset();
        root[0].Reset();
        CHECK(registry.Shutdown(registry.OwnerAccess()));
    }

    static RegistryOptions LoadOptions(PlacementScene& scene) noexcept {
        RegistryOptions options;
        options.names = &scene.env.names;
        options.policy.packageNativeType = NativeTypeKey<Package>();
        options.policy.rejectWorldOnly = true;
        return options;
    }

    ObjectRegistry registry;
    RootRef<Object> root[1];
    PrefabArchetypeCache cache;
    SharedPtr<const PrefabArchetype> archetype;
};

// 상자 충돌이 있는 ±10 정육면체를 컴포넌트에 로드된 메시로 넣는다.
bool ApplyCubeMesh(PlacementScene& scene, World& world, ObjectHandle component) noexcept {
    ObjectRegistry registry(scene.env.allocator, scene.env.types, MeshContext);
    bool applied = false;
    {
        auto made = registry.NewObject<StaticMesh>(registry.OwnerAccess(), TypeIdOf<StaticMesh>());
        if (!made) {
            return false;
        }

        auto borrow =
            registry.ResolveForWrite<StaticMesh>(registry.OwnerAccess(), made.Value().Handle());
        auto mesh = borrow ? borrow.Value().Get()
                           : Result<StaticMesh*>::Failure(ErrorCode::InvalidArgument);
        if (mesh) {
            StaticMesh& cube = *mesh.Value();
            cube.renderData.box.min = Vec3d(-MeshHalf, -MeshHalf, -MeshHalf);
            cube.renderData.box.max = Vec3d(MeshHalf, MeshHalf, MeshHalf);
            cube.renderData.sphereRadius = MeshHalf;
            CollisionBox box;
            box.size = Vec3d(MeshHalf, MeshHalf, MeshHalf) * 2.0;
            StaticMeshLoadInfo info(scene.env.allocator);
            applied = cube.simpleCollision.boxes.TryPushBack(box) &&
                      ReadStaticMeshLoadInfo(cube, nullptr, info) &&
                      world.With<StaticMeshComponent>(
                          component, [&](StaticMeshComponent& value) noexcept {
                              return value.ApplyLoadedMeshInfo(FixedId(ChairMesh), info);
                          });
        }
    }

    CHECK(registry.Shutdown(registry.OwnerAccess()));
    return applied;
}

} // namespace

TEST(MeshBatchCook_SourceLevelIsNotCooked) {
    MeshBatchScene scene("mesh-batch-cook");
    REQUIRE(scene.ready && SaveThreeChairs(scene));
    REQUIRE(scene.Batch());
    CookRig rig(scene.scene.env.allocator, scene.scene.env.types);
    REQUIRE(rig.ready);
    CookOutput out(scene.scene.env.allocator);
    REQUIRE(CookAsset(scene.scene, rig.prefab, BatchPrefabId, out));
    PackageReadOptions read;
    auto contents = ReadPackage(scene.scene.env.allocator, out.sink.Bytes(), read);
    REQUIRE(contents);
    for (const PackageDependencyEntry& entry : contents.Value().dependencies) {
        CHECK(entry.asset != FixedId(LevelId));
    }

    for (const PackageImportEntry& entry : contents.Value().imports) {
        CHECK(entry.asset != FixedId(LevelId));
    }

    // 본문 어디에도 원본 레벨의 id가 남지 않는다. 메시의 id는 있어야 찾는 법이 맞는 것이다.
    const auto contains = [&](uint64 id) noexcept {
        ArchiveWriter needle(scene.scene.env.allocator);
        CHECK(needle.WriteGuid(FixedId(id).value));
        const Span<const uint8> sought = needle.View();
        const Span<const uint8> bytes = out.sink.Bytes();
        for (usize start = 0; start + sought.Size() <= bytes.Size(); ++start) {
            bool same = true;
            for (usize index = 0; index < sought.Size() && same; ++index) {
                same = bytes[start + index] == sought[index];
            }

            if (same) {
                return true;
            }
        }

        return false;
    };
    CHECK(contains(ChairMesh));
    CHECK(!contains(LevelId));
}

TEST(MeshBatchCook_InstancesCollideInGame) {
    MeshBatchScene scene("mesh-batch-game");
    REQUIRE(scene.ready && SaveThreeChairs(scene));
    REQUIRE(scene.Batch());
    CookRig rig(scene.scene.env.allocator, scene.scene.env.types);
    REQUIRE(rig.ready);
    CookOutput out(scene.scene.env.allocator);
    REQUIRE(CookAsset(scene.scene, rig.prefab, BatchPrefabId, out));
    CookedPrefab cooked(scene.scene, out.sink.Bytes());
    REQUIRE(cooked.archetype.Get() != nullptr);

    const WorldSubsystemType subsystems[] = {PhysicsWorldSubsystem::Type()};
    WorldDesc desc;
    desc.name = "MeshBatchGame";
    desc.kind = WorldKind::Game;
    desc.context = GameContext;
    desc.objects.names = &scene.scene.env.names;
    desc.timeStep = {1.0 / 60.0, 0.25, 8};
    desc.subsystems = Span<const WorldSubsystemType>(subsystems, 1);
    World world(scene.scene.env.allocator, scene.scene.env.types, desc);
    REQUIRE(world.Initialize());
    REQUIRE(world.BeginPlay());
    {
        PrefabWorldDesc prefabDesc;
        prefabDesc.world = &world;
        prefabDesc.cache = &cooked.cache;
        prefabDesc.configuration = ClassDefaultsConfiguration::Cooked;
        auto prefabs = PrefabWorld::Create(scene.scene.env.allocator, prefabDesc);
        REQUIRE(prefabs);
        SpawnPrefabParams params;
        params.level = world.PersistentLevel();
        params.transform = At(0.0, PlacedY, 0.0);
        auto spawned = SpawnPrefabArchetype(*prefabs.Value(), cooked.archetype, params);
        REQUIRE(spawned);
        const PrefabInstanceRecord* record =
            prefabs.Value()->FindInstance(spawned.Value().instance);
        REQUIRE(record != nullptr && record->actors.Size() == 1);
        const ObjectHandle batch =
            prefab_level_cook_test::FindComponent<InstancedStaticMeshComponent>(world,
                                                                                record->actors[0]);
        REQUIRE(!batch.IsNull());
        REQUIRE(ApplyCubeMesh(scene.scene, world, batch));
        for (int32 index = 0; index < 3; ++index) {
            const double x = CookSpacing * double(index);
            HitResult hit;
            CHECK(LineTraceFirst(
                world, Vec3d(x, PlacedY, TraceHeight), Vec3d(x, PlacedY, -TraceHeight),
                QueryFilter::ByChannel(CollisionChannel::Visibility), QueryParams{}, hit));
            CHECK(hit.component == batch);
            // 인스턴스 사이는 비어 있다.
            HitResult gap;
            CHECK(!LineTraceFirst(world, Vec3d(x + CookSpacing * 0.5, PlacedY, TraceHeight),
                                  Vec3d(x + CookSpacing * 0.5, PlacedY, -TraceHeight),
                                  QueryFilter::ByChannel(CollisionChannel::Visibility),
                                  QueryParams{}, gap));
        }

        prefabs.Value().Reset();
    }

    CHECK(world.Shutdown());
}

TEST(MeshBatchCook_RebatchReachesPlacedInstances) {
    MeshBatchScene scene("mesh-batch-rebase");
    REQUIRE(scene.ready && SaveThreeChairs(scene));
    REQUIRE(scene.Batch());
    LevelAuthor placed(scene.scene, PlacedLevelId, PlacedLevelPath, PlacedSalt);
    REQUIRE(placed.ready);
    REQUIRE(placed.PlacePrefab(FirstInstance, BatchPrefabId, At(0.0, PlacedY, 0.0)));
    {
        LevelAuthor author(scene.scene, LevelId, LevelPath, AuthorSalt);
        REQUIRE(author.ready);
        author.Mesh(ChairMesh, CookSlot(3));
        author.Mesh(TableMesh, CookSlot(4));
        REQUIRE(author.Save());
    }

    REQUIRE(scene.Batch());
    // 도구는 열린 World를 바꾸지 않는다. 호출자가 퍼뜨린다.
    World& world = placed.GetWorld();
    const auto count = [&]() noexcept {
        const PrefabInstanceId id = placed.side.prefabs->FindInstanceByGuid(FirstInstance);
        const PrefabInstanceRecord* record =
            id.IsValid() ? placed.side.prefabs->FindInstance(id) : nullptr;
        int32 total = 0;
        if (record == nullptr || record->actors.Size() != 1) {
            return total;
        }

        Array<ObjectHandle> components(scene.scene.env.allocator);
        CHECK(world.With<Actor>(record->actors[0], [&](Actor& value) noexcept {
            return components.TryAppend(value.Components());
        }));
        for (const ObjectHandle component : components) {
            (void)world.With<InstancedStaticMeshComponent>(
                component, [&](InstancedStaticMeshComponent& value) noexcept {
                    total += value.GetInstanceCount();
                    auto first = value.GetInstanceTransform(0, true);
                    CHECK(first && first.Value().translation.y == PlacedY);
                });
        }

        return total;
    };
    CHECK(count() == 3);
    Array<PrefabRebaseResult> results(scene.scene.env.allocator);
    REQUIRE(RebasePrefabWorldInstances(*placed.side.placements, placed.side.sync.Get(), {}, {}, {},
                                       results));
    REQUIRE(results.Size() == 1);
    CHECK(results[0].rebased && results[0].error == ErrorCode::None);
    CHECK(count() == 5);
}

} // namespace rocks::mesh_batch_test::mesh_batch_cook_file
