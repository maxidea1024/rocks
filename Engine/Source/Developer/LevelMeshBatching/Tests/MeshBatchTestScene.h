#pragma once

#include "../../PrefabEditor/Tests/PrefabPlacementTestScene.h"

#include <Core/Memory/UniquePtr.h>
#include <LevelAssets/LevelInstanceActor.generated.h>
#include <LevelAssets/LevelInstanceActor.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelMeshBatching/LevelMeshBatch.h>
#include <Mesh/StaticMesh/StaticMesh.generated.h>
#include <PrefabEditor/EditorLevelWorld.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <TestSupport/Test.h>
#include <World/Component.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/Components/StaticMeshComponent.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// 레벨 메시 묶기 시험의 공용 장면이다(Docs/Design/Prefab/35-Pf9cMeshBatch.ko.md 16.43.6절): 배치
// 장면의 패키지 집합 위에 원본 레벨 여럿을 저작하고(LevelAuthor), 묶고(MeshBatchScene::Batch),
// 저장된 prefab을 다시 열어 읽는다(OpenedBatch).
namespace rocks::mesh_batch_test {

using namespace prefab_placement_test;

inline constexpr uint64 BatchPrefabId = 5801;
inline constexpr const char* BatchPrefabPath = "/Game/Prefabs/Batch";
// 색인에 없는 메시 에셋이다. 저장은 없는 참조를 막지 않고, 묶기는 값만 본다.
inline constexpr uint64 ChairMesh = 5811;
inline constexpr uint64 TableMesh = 5812;
inline constexpr ContextId BatchingContext{0x4d424154ull, 1};
inline constexpr ContextId ReadingContext{0x4d424154ull, 2};
inline constexpr ContextId MeshContext{0x4d424154ull, 3};
inline constexpr double PlaceTolerance = 1.0e-6;

inline SoftObjectRef<StaticMesh> MeshRef(Allocator& allocator, uint64 mesh) noexcept {
    SoftObjectRef<StaticMesh> out(allocator);
    CHECK(out.TryAssign(FixedId(mesh), StringView()));
    return out;
}

inline ErrorCode BatchErrorOf(const Result<void>& result) noexcept {
    return result ? ErrorCode::None : result.Error();
}

// 레벨 하나를 편집 World에 열어 저작한다. 없는 레벨이면 만든다. 같은 레벨을 둘이 함께 열지 않는다.
//
// 예:
//   LevelAuthor author(scene.scene, LevelId, LevelPath, 10);
//   REQUIRE(author.ready);
//   author.Mesh(ChairMesh, At(1.0, 0.0, 0.0));
//   REQUIRE(author.Save());
struct LevelAuthor {
    LevelAuthor(PlacementScene& owner, uint64 id, StringView path, uint64 salt) noexcept
        : side(owner), asset(id) {
        PlacementScene& scene = side.scene;
        if (scene.set->Find(FixedId(id)) == nullptr && !scene.project.index.FindById(FixedId(id))) {
            auto logical = ParseLogicalPath(scene.env.allocator, path);
            if (!logical || !NewLevelAsset(scene.env.allocator, *scene.set, scene.env.types,
                                           logical.Value(), FixedId(id))) {
                return;
            }
        }

        if (!side.Start(salt)) {
            return;
        }

        auto opened = OpenLevel(scene.env.allocator, *scene.set, *side.world, FixedId(id));
        if (!opened) {
            return;
        }

        side.level = opened.Value().level;
        ready = true;
    }

    World& GetWorld() noexcept {
        return *side.world;
    }

    template <class T>
    ObjectHandle Spawn(const Transform& at = {}) noexcept {
        auto actor = GetWorld().SpawnActor<T>(SpawnParams::At(at, side.level));
        CHECK(actor);
        return actor ? actor.Value() : ObjectHandle{};
    }

    // 메시 Actor 하나를 놓고 그 컴포넌트를 돌려준다.
    ObjectHandle Mesh(uint64 mesh, const Transform& at) noexcept {
        return MeshAs(Guid{}, mesh, at);
    }

    // Entity ID를 정해 놓는다(빈 값이면 World가 무작위로 정한다). 묶음 안의 순서는 이 ID를 따른다.
    ObjectHandle MeshAs(Guid entity, uint64 mesh, const Transform& at) noexcept {
        SpawnParams params = SpawnParams::At(at, side.level);
        params.entityGuid = entity;
        auto actor = GetWorld().SpawnActor<StaticMeshActor>(params);
        CHECK(actor);
        if (!actor) {
            return ObjectHandle{};
        }

        const ObjectHandle component = RootOf(GetWorld(), actor.Value());
        CHECK(Edit<StaticMeshComponent>(component, [&](StaticMeshComponent& value) noexcept {
            return value.SetStaticMesh(MeshRef(side.scene.env.allocator, mesh));
        }));
        return component;
    }

    // SceneComponent root만 있는 Actor다.
    ObjectHandle Host(const Transform& at) noexcept {
        World& world = GetWorld();
        const ObjectHandle actor = Spawn<Actor>();
        auto root = world.AddComponent<SceneComponent>(actor);
        CHECK(root);
        if (!root) {
            return ObjectHandle{};
        }

        CHECK(Edit<Actor>(
            actor, [&](Actor& value) noexcept { return value.SetRootComponent(root.Value()); }));
        CHECK(Edit<SceneComponent>(root.Value(), [&](SceneComponent& value) noexcept {
            return value.SetRelativeTransform(at);
        }));
        return actor;
    }

    // actor의 root 아래에 T 컴포넌트를 붙인다.
    template <class T>
    ObjectHandle AttachMesh(ObjectHandle actor, uint64 mesh, const Transform& relative) noexcept {
        World& world = GetWorld();
        const ObjectHandle root = RootOf(world, actor);
        auto added = world.AddComponent<T>(actor);
        CHECK(added);
        if (!added) {
            return ObjectHandle{};
        }

        CHECK(Edit<T>(added.Value(), [&](T& value) noexcept -> Result<void> {
            // 기본이 Static인 종류(SplineMeshComponent)는 Movable인 root에 붙지 못한다.
            value.SetMobility(ComponentMobility::Movable);
            if (!root.IsNull()) {
                if (auto attached = value.AttachTo(root); !attached) {
                    return attached;
                }
            }

            if (auto placed = value.SetRelativeTransform(relative); !placed) {
                return placed;
            }

            return value.SetStaticMesh(MeshRef(side.scene.env.allocator, mesh));
        }));
        return added.Value();
    }

    // 인스턴스 컴포넌트 하나인 Actor를 놓는다.
    ObjectHandle Instanced(uint64 mesh, const Transform& at,
                           Span<const Transform> instances) noexcept {
        const ObjectHandle actor = Host(at);
        const ObjectHandle component =
            AttachMesh<InstancedStaticMeshComponent>(actor, mesh, Transform{});
        CHECK(Edit<InstancedStaticMeshComponent>(component,
                                                 [&](InstancedStaticMeshComponent& value) noexcept {
                                                     return value.AddInstances(instances);
                                                 }));
        return component;
    }

    // 다른 레벨을 놓는다(id가 0이면 빈 값이다).
    ObjectHandle PlaceLevel(uint64 level, const Transform& at) noexcept {
        const ObjectHandle actor = Spawn<LevelInstanceActor>(at);
        if (level != 0) {
            CHECK(Edit<LevelInstanceActor>(actor, [&](LevelInstanceActor& value) noexcept {
                return value.level.TryAssign(FixedId(level), StringView());
            }));
        }

        return actor;
    }

    // prefab 하나를 놓는다.
    bool PlacePrefab(Guid instance, uint64 prefab, const Transform& at) noexcept {
        PrefabPlacement placement(side.scene.env.allocator);
        placement.instanceGuid = instance;
        placement.transform = at;
        return placement.prefab.TryAssign(FixedId(prefab), StringView()).IsOk() &&
               SpawnPrefabPlacement(*side.placements, side.level, placement).IsOk();
    }

    ObjectHandle OwnerOf(ObjectHandle component) noexcept {
        auto owner = GetWorld().With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        return owner ? owner.Value() : ObjectHandle{};
    }

    template <class T, class Fn>
    bool Edit(ObjectHandle object, Fn&& fn) noexcept {
        return static_cast<bool>(GetWorld().With<T>(object, fn));
    }

    bool Save() noexcept {
        PlacementScene& scene = side.scene;
        return GetWorld().Settle().IsOk() && SaveLevel(scene.env.allocator, *scene.set, scene.lock,
                                                       GetWorld(), side.level, FixedId(asset))
                                                 .IsOk();
    }

    EditorSide side;
    uint64 asset = 0;
    bool ready = false;
};

// 저장된 묶음 prefab을 읽기용 World에 연 것이다.
struct OpenedBatch {
    OpenedBatch(PlacementScene& scene, uint64 prefab) noexcept
        : world(scene.env.allocator), session(scene.env.allocator),
          components(scene.env.allocator) {
        EditorLevelWorldDesc desc;
        desc.packages = scene.set.Get();
        desc.types = &scene.env.types;
        desc.names = &scene.env.names;
        desc.name = "MeshBatchReading";
        desc.context = ReadingContext;
        if (!world.Open(desc)) {
            return;
        }

        PrefabEditOpenInput input;
        input.set = scene.set.Get();
        input.placements = &world.Placements();
        input.asset = FixedId(prefab);
        input.level = world.Get().PersistentLevel();
        if (!OpenPrefabAssetForEditing(input, session) || !world.Get().Settle() ||
            session.Actors().Size() != 1) {
            return;
        }

        actor = session.Actors()[0];
        root = RootOf(world.Get(), actor);
        auto read = world.Get().With<LevelMeshBatchActor>(
            actor, [&](LevelMeshBatchActor& value) noexcept -> Result<void> {
                key = value.batchKey;
                source = value.sourceLevel.asset;
                for (const ObjectHandle component : value.Components()) {
                    if (component == root) {
                        continue;
                    }

                    if (auto added = components.TryPushBack(component); !added) {
                        return added;
                    }
                }

                return Result<void>::Success();
            });
        ready = static_cast<bool>(read);
    }

    template <class Fn>
    bool Read(usize component, Fn&& fn) noexcept {
        return component < components.Size() &&
               static_cast<bool>(
                   world.Get().With<InstancedStaticMeshComponent>(components[component], fn));
    }

    // 묶음의 메시 id다(읽지 못하면 null id).
    AssetId MeshOf(usize component) noexcept {
        AssetId out;
        (void)Read(component, [&](InstancedStaticMeshComponent& value) noexcept {
            out = value.GetStaticMesh().asset;
        });
        return out;
    }

    int32 CountOf(usize component) noexcept {
        int32 out = -1;
        (void)Read(component, [&](InstancedStaticMeshComponent& value) noexcept {
            out = value.GetInstanceCount();
        });
        return out;
    }

    // 메시가 mesh인 첫 묶음의 자리다(없으면 Size()).
    usize Find(uint64 mesh) noexcept {
        for (usize index = 0; index < components.Size(); ++index) {
            if (MeshOf(index) == FixedId(mesh)) {
                return index;
            }
        }

        return components.Size();
    }

    // 어느 묶음이든 at에 mesh 인스턴스가 정확히 하나 있는지다(prefab 좌표).
    bool HasInstance(uint64 mesh, const Transform& at) noexcept {
        usize matches = 0;
        for (usize index = 0; index < components.Size(); ++index) {
            if (MeshOf(index) != FixedId(mesh)) {
                continue;
            }

            (void)Read(index, [&](InstancedStaticMeshComponent& value) noexcept {
                for (int32 instance = 0; instance < value.GetInstanceCount(); ++instance) {
                    auto placed = value.GetInstanceTransform(instance, true);
                    if (placed && SameMatrix(placed.Value(), at)) {
                        ++matches;
                    }
                }
            });
        }

        return matches == 1;
    }

    // 반사된 축을 다르게 나눌 수 있으므로 행렬로 견준다.
    static bool SameMatrix(const Transform& left, const Transform& right) noexcept {
        const Mat4d first = left.ToMatrix();
        const Mat4d second = right.ToMatrix();
        constexpr usize Cells = sizeof(first.m) / sizeof(first.m[0]);
        for (usize cell = 0; cell < Cells; ++cell) {
            const double gap = first.m[cell] - second.m[cell];
            if (!(gap <= PlaceTolerance && gap >= -PlaceTolerance)) {
                return false;
            }
        }

        return true;
    }

    Guid NodeOf(usize component) noexcept {
        auto node = session.NodeGuid(components[component]);
        return node ? node.Value() : Guid{};
    }

    // 본문 root Actor의 노드 번호는 세션이 따로 두지 않는다. Entity ID가 그 번호다.
    Guid RootNode() noexcept {
        return world.Get().GetEntityId(actor);
    }

    // 모든 묶음이 root에 붙어 있는지다.
    bool AreAttached() noexcept {
        for (usize index = 0; index < components.Size(); ++index) {
            bool attached = false;
            (void)Read(index, [&](InstancedStaticMeshComponent& value) noexcept {
                attached = value.Parent() == root;
            });
            if (!attached) {
                return false;
            }
        }

        return true;
    }

    EditorLevelWorld world;
    PrefabEditSession session;
    ObjectHandle actor;
    ObjectHandle root;
    Array<ObjectHandle> components;
    AssetId source;
    Guid key;
    bool ready = false;
};

// 빈 레벨(LevelId)과 빈 결과 prefab(BatchPrefabId)이 있는 장면이다.
struct MeshBatchScene {
    explicit MeshBatchScene(const char* name) noexcept : scene(name), report(scene.env.allocator) {
        scene.worldNames = &scene.env.names;
        ready = scene.ready && RegisterWorldIntegrationTypes(scene.env.modules).IsOk() &&
                NewPrefab(BatchPrefabId, BatchPrefabPath);
    }

    bool NewPrefab(uint64 id, StringView path) noexcept {
        auto logical = ParseLogicalPath(scene.env.allocator, path);
        return logical &&
               scene.set->Create(logical.Value(), GeneratedType<PrefabAsset>::Id(), FixedId(id))
                   .IsOk();
    }

    LevelMeshBatchInput Input(uint64 level, uint64 prefab) noexcept {
        LevelMeshBatchInput input;
        input.sourceLevel = FixedId(level);
        input.prefab = FixedId(prefab);
        input.types = &scene.env.types;
        input.names = &scene.env.names;
        input.context = BatchingContext;
        return input;
    }

    Result<void> Batch(uint64 level = LevelId, uint64 prefab = BatchPrefabId) noexcept {
        return SaveLevelMeshBatch(scene.env.allocator, *scene.set, scene.lock, Input(level, prefab),
                                  report, &failure);
    }

    bool IsCurrent(uint64 level = LevelId, uint64 prefab = BatchPrefabId) noexcept {
        auto current = IsLevelMeshBatchCurrent(scene.env.allocator, *scene.set,
                                               Input(level, prefab), report, &failure);
        CHECK(current);
        return current && current.Value();
    }

    // 저장된 본문의 revision이다. 다시 쓰지 않았는지 견준다.
    ContentHash Revision(uint64 id = BatchPrefabId) noexcept {
        auto package = scene.set->Open(FixedId(id));
        if (!package) {
            return ContentHash{};
        }

        auto representative =
            scene.set->Registry().FindChild(scene.set->Access(), package.Value(), StringView());
        const PrefabAsset* asset =
            representative ? Pointer<PrefabAsset>(scene.set->Registry(), representative.Value())
                           : nullptr;
        return asset != nullptr ? asset->contentRevision : ContentHash{};
    }

    // 패키지가 저장한 그대로인지다(편집도 읽기 전용도 아니다).
    bool IsClean(uint64 id) noexcept {
        const EditorPackageInfo* info = scene.set->Find(FixedId(id));
        return info != nullptr && !info->dirty && !info->readOnly;
    }

    PlacementScene scene;
    MeshBatchReport report;
    AssetDiagnostic failure;
    bool ready = false;
};

// 상자 충돌이 있는 한 변 half * 2 cm인 정육면체를 컴포넌트에 로드된 메시로 넣는다.
inline bool ApplyCubeMesh(PlacementScene& scene, World& world, ObjectHandle component,
                          double half) noexcept {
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
            cube.renderData.box.min = Vec3d(-half, -half, -half);
            cube.renderData.box.max = Vec3d(half, half, half);
            cube.renderData.sphereRadius = half;
            CollisionBox box;
            box.size = Vec3d(half, half, half) * 2.0;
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

} // namespace rocks::mesh_batch_test
