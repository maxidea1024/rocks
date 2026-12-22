// 지형 머티리얼의 레벨 태그 시험이다(Docs/Design/Terrain 3.10.4절 TN4d): proxy·component의 머티리얼
// 네 필드가 레벨 패키지의 TerrainMaterial 태그와 Hard 의존이 되고, 빈 칸은 내지 않으며, 같은
// 머티리얼은 하나다. 머티리얼을 비우고 다시 저장하면 태그가 없어진다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "TerrainEditLayerOpsTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Terrain/Render/TerrainPerLodMaterial.generated.h>
#include <Terrain/TerrainModule.h>
#include <TerrainTools/World/TerrainLevelTags.h>

namespace rocks::test::terrain_level_tags_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::test::terrain_edit_layer_ops;

namespace {

constexpr uint64 LevelTagsMainId = 5471;
// 색인에 있는 에셋 넷이다(시험은 id만 본다 — 필드마다 하나).
constexpr uint64 LevelTagsMaterialIds[] = {BaseId, DerivedId, VillainId, LeafId};

// 지형 주인과 region을 놓은 레벨이다.
struct LevelTagsScene {
    LevelTagsScene() noexcept
        : root("terrain-level-tags"), project(env.allocator, root.Root()), sources(env.allocator),
          hooks(env.allocator, env.types), tokens(env.allocator) {
        if (!env.Ready() || !RegisterWorldTypes(env.modules) ||
            !RegisterLevelAssetsTypes(env.modules) || !RegisterTerrainTypes(env.modules) ||
            !MakeSources(env, sources) || !root.made || !project.ready ||
            !project.files.AddFile("Base.rasset", sources.base.View()) ||
            !project.files.AddFile("Derived.rasset", sources.derived.View()) ||
            !project.files.AddFile("Villain.rasset", sources.villain.View()) ||
            !project.files.AddFile("Leaf.rasset", sources.leaf.View()) || !project.Rebuild()) {
            return;
        }

        auto registered = RegisterLevelAssetHooks(hooks);
        if (!registered || !tokens.TryPushBack(Move(registered.Value())) ||
            !RegisterTerrainLevelTags(hooks, tokens)) {
            return;
        }

        EditorPackageSetConfig config = Config(env, project);
        config.hooks = &hooks;
        auto made = UniquePtr<EditorPackageSet>::TryMake(env.allocator, env.allocator, config);
        if (!made) {
            return;
        }

        set = Move(made.Value());
        auto path = ParseLogicalPath(env.allocator, "/Game/Maps/Main");
        if (!set->Initialize() || !lock.Acquire(project.layout, 0) || !path ||
            !NewLevelAsset(env.allocator, *set, env.types, path.Value(),
                           FixedId(LevelTagsMainId))) {
            return;
        }

        const WorldSubsystemType subsystems[] = {TerrainWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "TerrainLevelTags";
        desc.kind = WorldKind::Editor;
        desc.context = {0x544c54ull, 1};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = subsystems;
        desc.objects.names = &env.names;
        auto opened = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!opened || !opened.Value()->Initialize()) {
            return;
        }

        world = Move(opened.Value());
        auto main = OpenLevel(env.allocator, *set, *world, FixedId(LevelTagsMainId));
        if (!main) {
            return;
        }

        level = main.Value().level;
        OpsSpawned spawned;
        ready = OpsSpawnTerrain(*world, env.names, OpsLayerCount, false, {}, spawned,
                                OpsTerrainGuid(), level)
                    .IsOk() &&
                OpsSpawnRegion(*world, OpsLayerCount, false, region, component, level).IsOk();
        owner = spawned.owner;
    }

    // 필드 넷에 머티리얼 id를 넣는다(0이면 비운다).
    bool SetMaterials(const uint64 (&ids)[4]) noexcept {
        const auto assign = [](SoftObjectRef<MaterialBase>& field, uint64 id) noexcept {
            return field.TryAssign(id != 0 ? FixedId(id) : AssetId{}, StringView());
        };
        const auto perLod = [&](Array<TerrainPerLodMaterial>& list,
                                uint64 id) noexcept -> Result<void> {
            list.Clear();
            TerrainPerLodMaterial entry(list.GetAllocator());
            entry.lodIndex = 1;
            if (auto assigned = assign(entry.material, id); !assigned) {
                return assigned;
            }

            return list.TryPushBack(Move(entry));
        };
        const bool proxySet =
            world
                ->With<TerrainProxy>(owner,
                                     [&](TerrainProxy& proxy) noexcept -> Result<void> {
                                         if (auto set = assign(proxy.terrainMaterial, ids[0]);
                                             !set) {
                                             return set;
                                         }

                                         return perLod(proxy.perLodOverrideMaterials, ids[1]);
                                     })
                .IsOk();
        return proxySet &&
               world
                   ->With<TerrainComponent>(
                       component,
                       [&](TerrainComponent& value) noexcept -> Result<void> {
                           if (auto set = assign(value.overrideMaterial, ids[2]); !set) {
                               return set;
                           }

                           return perLod(value.perLodOverrideMaterials, ids[3]);
                       })
                   .IsOk();
    }

    bool Save() noexcept {
        return SaveLevel(env.allocator, *set, lock, *world, level, FixedId(LevelTagsMainId)).IsOk();
    }

    usize TagCount() noexcept {
        usize count = 0;
        auto entry = project.index.FindById(FixedId(LevelTagsMainId));
        CHECK(entry);
        if (entry) {
            for (const PackageTag& tag : entry.Value()->tags) {
                count += tag.key.View() == material::TerrainMaterialTagKey ? 1 : 0;
            }
        }

        return count;
    }

    // id가 태그이면서 레벨 패키지의 Hard 의존인지다.
    bool TaggedAndHard(uint64 id) noexcept {
        auto entry = project.index.FindById(FixedId(LevelTagsMainId));
        if (!entry) {
            return false;
        }

        bool tagged = false;
        for (const PackageTag& tag : entry.Value()->tags) {
            if (tag.key.View() == material::TerrainMaterialTagKey) {
                auto parsed = AssetId::TryParse(tag.value.View());
                tagged = tagged || (parsed && parsed.Value() == FixedId(id));
            }
        }

        bool hard = false;
        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            hard = hard || (dependency.asset == FixedId(id) &&
                            dependency.kind == PackageDependencyKind::Hard);
        }

        return tagged && hard;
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
    ObjectHandle owner{};
    ObjectHandle region{};
    ObjectHandle component{};
    bool ready = false;
};

} // namespace

TEST(TerrainLevelTags_SaveTagsMaterials) {
    LevelTagsScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 0);

    REQUIRE(scene.SetMaterials(LevelTagsMaterialIds));
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 4);
    for (const uint64 id : LevelTagsMaterialIds) {
        CHECK(scene.TaggedAndHard(id));
    }

    // 같은 머티리얼은 하나이고 빈 칸은 내지 않는다.
    REQUIRE(scene.SetMaterials({BaseId, 0, BaseId, 0}));
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 1 && scene.TaggedAndHard(BaseId));

    REQUIRE(scene.SetMaterials({0, 0, 0, 0}));
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 0);
    REQUIRE(scene.world->Shutdown());
}

} // namespace rocks::test::terrain_level_tags_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
