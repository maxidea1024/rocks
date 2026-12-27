// 스플라인 메시의 레벨·prefab 태그 시험이다(Docs/Design/Renderer 56.8절): 레벨은 휘어 놓은 메시와
// 바꾼 머티리얼의 id를 하나씩 내고, prefab은 타입 이름 하나를 낸다. 메시 없는 스플라인 메시와
// 휘지 않은 메시는 내지 않는다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "StaticMeshPackageTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Base/InitializerList.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <MeshComponentCook/SplineMeshAssetTags.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabModule.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabEditing.h>
#include <TestSupport/Test.h>
#include <World/Actor.generated.h>
#include <World/World.h>
#include <WorldIntegration/Actors/StaticMeshActor.generated.h>
#include <WorldIntegration/Actors/StaticMeshActor.h>
#include <WorldIntegration/Components/SplineMeshComponent.generated.h>
#include <WorldIntegration/Components/SplineMeshComponent.h>
#include <WorldIntegration/Components/StaticMeshComponent.generated.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

namespace rocks::test::spline_mesh_asset_tags_tests_file {

using namespace rocks::editor_set_test;
using rocks::test::spline_mesh_cook::SplineCookMesh;
using rocks::test::spline_mesh_cook::StaticMeshPackageWriter;

namespace {

constexpr uint64 SplineTagsLevelId = 5701;
constexpr uint64 SplineTagsPrefabId = 5702;
constexpr uint64 SplineTagsRoadId = 5710;
constexpr uint64 SplineTagsRailId = 5711;
constexpr uint64 SplineTagsContextHigh = 0x53504c5447ull;
constexpr Guid SplineTagsAddedNode{0x53504c4e4f4445ull, 1};

// prefab에 담는 Actor에 더한 Component 하나의 NodeGuid를 준다.
struct SplineTagsNodeGuid {
    static Result<Guid> Lookup(ObjectHandle handle, void* user) noexcept {
        const auto* self = static_cast<const SplineTagsNodeGuid*>(user);
        return handle == self->added ? Result<Guid>::Success(SplineTagsAddedNode)
                                     : Result<Guid>::Failure(ErrorCode::NotFound);
    }

    ObjectHandle added{};
};

// 메시 둘이 있는 프로젝트와 편집 World다. 태그 hook은 제품과 같은 등록 함수가 넣는다.
struct SplineTagsScene {
    SplineTagsScene() noexcept
        : root("spline-mesh-tags"), project(env.allocator, root.Root()), sources(env.allocator),
          hooks(env.allocator, env.types), tokens(env.allocator) {
        if (!env.Ready() || !RegisterWorldIntegrationTypes(env.modules) ||
            !RegisterLevelAssetsTypes(env.modules) || !RegisterPrefabTypes(env.modules) ||
            !MakeSources(env, sources) || !root.made || !project.ready || !AddFiles() ||
            !project.Rebuild() || !AddHooks()) {
            return;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator, config);
        if (!made || !made.Value()->Initialize() || !lock.Acquire(project.layout, 0)) {
            return;
        }

        set = Move(made.Value());
        ready = AddPackages() && OpenWorld();
    }

    ~SplineTagsScene() {
        if (world.Get() != nullptr) {
            CHECK(world->Shutdown());
        }
    }

    // 메시 둘과, 머티리얼 자리에 쓸 에셋 둘이다(시험은 id만 본다).
    bool AddFiles() noexcept {
        StaticMeshPackageWriter writer(env, project.files, "");
        SplineCookMesh road;
        road.id = SplineTagsRoadId;
        SplineCookMesh rail;
        rail.id = SplineTagsRailId;
        return writer.Add(road) && writer.Add(rail) &&
               project.files.AddFile("Base.rasset", sources.base.View()) &&
               project.files.AddFile("Derived.rasset", sources.derived.View()) &&
               project.files.AddFile("Leaf.rasset", sources.leaf.View());
    }

    bool AddHooks() noexcept {
        auto levels = RegisterLevelAssetHooks(hooks);
        if (!levels || !tokens.TryPushBack(Move(levels.Value()))) {
            return false;
        }

        auto prefabs = RegisterPrefabAssetHooks(hooks);
        return prefabs && tokens.TryPushBack(Move(prefabs.Value())).IsOk() &&
               RegisterSplineMeshAssetTags(hooks, tokens).IsOk();
    }

    bool AddPackages() noexcept {
        auto levelPath = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
        auto prefabPath = ParseLogicalPath(env.allocator, "/Game/Prefabs/Road");
        return levelPath && prefabPath &&
               NewLevelAsset(env.allocator, *set, env.types, levelPath.Value(),
                             FixedId(SplineTagsLevelId))
                   .IsOk() &&
               set->Create(prefabPath.Value(), GeneratedType<PrefabAsset>::Id(),
                           FixedId(SplineTagsPrefabId))
                   .IsOk();
    }

    bool OpenWorld() noexcept {
        WorldDesc desc;
        desc.name = "SplineMeshTags";
        desc.kind = WorldKind::Editor;
        desc.context = {SplineTagsContextHigh, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.objects.names = &env.names;
        auto opened = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!opened || !opened.Value()->Initialize()) {
            return false;
        }

        world = Move(opened.Value());
        auto main = OpenLevel(env.allocator, *set, *world, FixedId(SplineTagsLevelId));
        if (!main) {
            return false;
        }

        level = main.Value().level;
        return true;
    }

    // 레벨에 T 컴포넌트를 단 Actor를 놓는다. mesh가 0이면 메시가 없다.
    template <class T>
    ObjectHandle Add(uint64 mesh) noexcept {
        SpawnParams params;
        params.level = level;
        auto actor = world->SpawnActor<StaticMeshActor>(params);
        if (!actor) {
            return {};
        }

        auto added = world->AddComponent<T>(actor.Value());
        return added && SetMesh(added.Value(), mesh) ? added.Value() : ObjectHandle{};
    }

    bool SetMesh(ObjectHandle component, uint64 mesh) noexcept {
        SoftObjectRef<StaticMesh> reference(env.allocator);
        return reference.TryAssign(mesh != 0 ? FixedId(mesh) : AssetId{}, StringView()) &&
               world
                   ->With<StaticMeshComponent>(component,
                                               [&](StaticMeshComponent& value) noexcept {
                                                   return value.SetStaticMesh(reference);
                                               })
                   .IsOk();
    }

    bool SetMaterial(ObjectHandle component, int32 slot, uint64 material) noexcept {
        SoftObjectRef<MaterialBase> reference(env.allocator);
        return reference.TryAssign(material != 0 ? FixedId(material) : AssetId{}, StringView()) &&
               world
                   ->With<StaticMeshComponent>(component,
                                               [&](StaticMeshComponent& value) noexcept {
                                                   return value.SetMaterial(slot, reference);
                                               })
                   .IsOk();
    }

    bool SaveLevelNow() noexcept {
        return SaveLevel(env.allocator, *set, lock, *world, level, FixedId(SplineTagsLevelId))
            .IsOk();
    }

    bool SavePrefabOf(ObjectHandle component) noexcept {
        const ObjectHandle roots[] = {world->GetOwningActor(component)};
        SplineTagsNodeGuid node{component};
        const PrefabNodeGuids guids{&SplineTagsNodeGuid::Lookup, &node};
        return SavePrefab(env.allocator, *set, lock, *world, MakePrefabBodySaveInput(roots, guids),
                          FixedId(SplineTagsPrefabId))
            .IsOk();
    }

    // package가 key로 낸 태그 수다.
    usize Count(uint64 package, StringView key) noexcept {
        usize count = 0;
        auto entry = project.index.FindById(FixedId(package));
        CHECK(entry);
        if (entry) {
            for (const PackageTag& tag : entry.Value()->tags) {
                count += tag.key.View() == key ? 1u : 0u;
            }
        }

        return count;
    }

    // 레벨이 휘어 놓은 에셋으로 asset을 알리는지다. 알리면 그 에셋은 레벨의 Hard 의존이어야 한다.
    bool Bends(uint64 asset) noexcept {
        auto entry = project.index.FindById(FixedId(SplineTagsLevelId));
        if (!entry) {
            return false;
        }

        bool tagged = false;
        for (const PackageTag& tag : entry.Value()->tags) {
            if (tag.key.View() == material::SplineMeshAssetTagKey) {
                auto id = AssetId::TryParse(tag.value.View());
                CHECK(id);
                tagged = tagged || (id && id.Value() == FixedId(asset));
            }
        }

        bool hard = false;
        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            hard = hard || (dependency.asset == FixedId(asset) &&
                            dependency.kind == PackageDependencyKind::Hard);
        }

        CHECK(!tagged || hard);
        return tagged;
    }

    AssetEnv env;
    TempProject root;
    Project project;
    Sources sources;
    AssetTypeHookTable hooks;
    Array<AssetTypeHookRegistration> tokens;
    UniquePtr<EditorPackageSet> set;
    AssetDatabaseLock lock;
    UniquePtr<World> world;
    ObjectHandle level{};
    bool ready = false;
};

} // namespace

// 레벨은 휘어 놓은 메시와 바꾼 머티리얼을 하나씩 낸다. 같은 메시를 둘 놓아도 태그는 하나고, 빈
// 슬롯은 내지 않으며, 지우면 태그도 없어진다.
TEST(SplineMeshAssetTags_LevelsNameMeshAndMaterials) {
    SplineTagsScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SaveLevelNow());
    CHECK(scene.Count(SplineTagsLevelId, material::SplineMeshAssetTagKey) == 0);

    const ObjectHandle road = scene.Add<SplineMeshComponent>(SplineTagsRoadId);
    const ObjectHandle again = scene.Add<SplineMeshComponent>(SplineTagsRoadId);
    REQUIRE((!road.IsNull() && !again.IsNull()));
    REQUIRE(scene.SaveLevelNow());
    CHECK(scene.Count(SplineTagsLevelId, material::SplineMeshAssetTagKey) == 1);
    CHECK(scene.Bends(SplineTagsRoadId));

    // 슬롯 0은 비고 1과 2만 바꾸었다.
    REQUIRE((scene.SetMaterial(road, 1, BaseId) && scene.SetMaterial(road, 2, LeafId)));
    REQUIRE(scene.SetMesh(again, SplineTagsRailId));
    REQUIRE(scene.SaveLevelNow());
    CHECK(scene.Count(SplineTagsLevelId, material::SplineMeshAssetTagKey) == 4);
    for (const uint64 asset :
         {SplineTagsRoadId, SplineTagsRailId, uint64{BaseId}, uint64{LeafId}}) {
        CHECK(scene.Bends(asset));
    }

    REQUIRE(scene.world->DestroyActor(scene.world->GetOwningActor(road)));
    REQUIRE(scene.world->Settle());
    REQUIRE(scene.SaveLevelNow());
    CHECK(scene.Count(SplineTagsLevelId, material::SplineMeshAssetTagKey) == 1);
    CHECK(scene.Bends(SplineTagsRailId));
}

// 휘지 않은 메시와, 메시 없이 머티리얼만 바꾼 스플라인 메시는 그려질 때 휘는 것이 없다.
TEST(SplineMeshAssetTags_LevelsSkipWhatIsNotBent) {
    SplineTagsScene scene;
    REQUIRE(scene.ready);
    REQUIRE(!scene.Add<StaticMeshComponent>(SplineTagsRoadId).IsNull());
    const ObjectHandle empty = scene.Add<SplineMeshComponent>(0);
    REQUIRE(!empty.IsNull());
    REQUIRE(scene.SetMaterial(empty, 0, BaseId));
    REQUIRE(scene.SaveLevelNow());
    CHECK(scene.Count(SplineTagsLevelId, material::SplineMeshAssetTagKey) == 0);
    CHECK(scene.Count(SplineTagsLevelId, material::MeshVertexInputTypeTagKey) == 0);
}

// prefab은 스플라인 메시가 있으면 타입 이름 하나를 내고, 없으면 내지 않는다. 본문 타입 태그는
// 그대로다.
TEST(SplineMeshAssetTags_PrefabsNameTheInput) {
    SplineTagsScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle plain = scene.Add<StaticMeshComponent>(SplineTagsRoadId);
    REQUIRE(!plain.IsNull());
    REQUIRE(scene.SavePrefabOf(plain));
    CHECK(scene.Count(SplineTagsPrefabId, material::MeshVertexInputTypeTagKey) == 0);
    const usize plainTypes = scene.Count(SplineTagsPrefabId, PrefabBodyTypeTagKey);
    CHECK(plainTypes != 0);

    const ObjectHandle bent = scene.Add<SplineMeshComponent>(SplineTagsRoadId);
    REQUIRE(!bent.IsNull());
    REQUIRE(scene.SavePrefabOf(bent));
    CHECK(scene.Count(SplineTagsPrefabId, PrefabBodyTypeTagKey) != 0);
    CHECK(scene.Count(SplineTagsPrefabId, material::SplineMeshAssetTagKey) == 0);
    REQUIRE(scene.Count(SplineTagsPrefabId, material::MeshVertexInputTypeTagKey) == 1);
    auto entry = scene.project.index.FindById(FixedId(SplineTagsPrefabId));
    REQUIRE(entry);
    for (const PackageTag& tag : entry.Value()->tags) {
        if (tag.key.View() == material::MeshVertexInputTypeTagKey) {
            CHECK(tag.value.View() == material::SplineMeshVertexInputName);
        }
    }

    // 머티리얼 쿠킹은 prefab이 참조하는 메시를 거쳐 머티리얼을 찾는다.
    bool references = false;
    for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
        references = references || (dependency.asset == FixedId(SplineTagsRoadId) &&
                                    dependency.kind == PackageDependencyKind::Hard);
    }

    CHECK(references);
}

// 같은 테이블에 두 번 등록할 수 없고, 등록 handle을 놓으면 다시 등록할 수 있다.
TEST(SplineMeshAssetTags_RegisterOnce) {
    AssetEnv env;
    REQUIRE((env.Ready() && RegisterWorldIntegrationTypes(env.modules)));
    AssetTypeHookTable hooks(env.allocator, env.types);
    Array<AssetTypeHookRegistration> tokens(env.allocator);
    REQUIRE(RegisterSplineMeshAssetTags(hooks, tokens));
    CHECK(tokens.Size() == 2);
    Array<AssetTypeHookRegistration> twice(env.allocator);
    const auto refused = RegisterSplineMeshAssetTags(hooks, twice);
    REQUIRE(!refused);
    CHECK(refused.Error() == ErrorCode::AlreadyExists);
    tokens.Clear();
    CHECK(RegisterSplineMeshAssetTags(hooks, twice));
}

} // namespace rocks::test::spline_mesh_asset_tags_tests_file

#endif
