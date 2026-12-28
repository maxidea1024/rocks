// 지형 조합 머티리얼과 Polyte 메시의 레벨 태그 시험이다(Docs/Design/Terrain 14.7.1·16.2절):
// component마다 쓰는 조합이 레벨 패키지의 파생 에셋 태그와 원본의 Hard 의존이 되고, 쓰지 않는
// 머티리얼과 빈 칸은 내지 않으며, 같은 조합은 하나다. 다시 열어 저장하거나 배치를 되돌려도 같은
// 태그다.
#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "../../AssetDatabase/Tests/AssetDatabaseTestSupport.h"
#include "../../AssetDatabase/Tests/EditorPackageSetTestSupport.h"
#include "TerrainEditLayerOpsTestSupport.h"

#include <AssetDatabase/AssetDatabaseLock.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/DerivedAssetRecipe.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Move.h>
#include <LevelAssets/LevelAssetsModule.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <LevelAssetsEditor/LevelEditing.h>
#include <LevelAssetsEditor/LevelNodeTags.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Terrain/Actors/TerrainRegion.generated.h>
#include <Terrain/Components/TerrainComponent.generated.h>
#include <Terrain/Polyte/TerrainPolyteGroup.h>
#include <Terrain/Polyte/TerrainPolyteRecipe.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <Terrain/Render/TerrainPerLodMaterial.generated.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <Terrain/TerrainModule.h>
#include <TerrainTools/World/TerrainLevelTags.h>
#include <World/Actor.generated.h>

namespace rocks::test::terrain_level_tags_tests_file {

using namespace rocks::editor_set_test;
using namespace rocks::test::terrain_edit_layer_ops;

namespace {

constexpr uint64 LevelTagsMainId = 5471;
constexpr uint64 LevelTagsFirstLayerId = 5480;
constexpr uint64 LevelTagsContextHigh = 0x544c54ull;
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

        if (!OpenWorld()) {
            return;
        }

        OpsSpawned spawned;
        ready = OpsSpawnTerrain(*world, env.names, OpsLayerCount, false, {}, spawned,
                                OpsTerrainGuid(), level)
                    .IsOk() &&
                OpsSpawnRegion(*world, OpsLayerCount, false, region, component, level).IsOk();
        owner = spawned.owner;
        ownerComponent = spawned.component;
    }

    // 새 World에 디스크의 레벨을 연다. 앞의 World와 그 handle은 없어진다.
    bool OpenWorld() noexcept {
        if (world && !world->Shutdown()) {
            return false;
        }

        world.Reset();
        const WorldSubsystemType subsystems[] = {TerrainWorldSubsystem::Type()};
        WorldDesc desc;
        desc.name = "TerrainLevelTags";
        desc.kind = WorldKind::Editor;
        desc.context = {LevelTagsContextHigh, ++contexts};
        desc.timeStep = {1.0 / 60.0, 0.25, 8};
        desc.subsystems = subsystems;
        desc.objects.names = &env.names;
        auto opened = UniquePtr<World>::TryMake(env.allocator, env.allocator, env.types, desc);
        if (!opened || !opened.Value()->Initialize()) {
            return false;
        }

        world = Move(opened.Value());
        auto main = OpenLevel(env.allocator, *set, *world, FixedId(LevelTagsMainId));
        if (!main) {
            return false;
        }

        level = main.Value().level;
        return true;
    }

    // target component의 배치를 칠 layer 이름들로 바꾼다(번호는 모두 0). hole이면 구멍 layer를
    // 더한다.
    bool Paint(ObjectHandle target, Span<const StringView> layers, bool hole) noexcept {
        return world
            ->With<TerrainComponent>(
                target,
                [&](TerrainComponent& value) noexcept -> Result<void> {
                    auto& allocations = value.weightmapLayerAllocations;
                    allocations.Clear();
                    const usize count = layers.Size() + (hole ? 1 : 0);
                    for (usize index = 0; index < count; ++index) {
                        const bool isHole = index == layers.Size();
                        auto name =
                            env.names.TryIntern(isHole ? StringView("Hole") : layers[index]);
                        if (!name) {
                            return Result<void>::Failure(name.Error());
                        }

                        TerrainWeightmapAllocation allocation(allocations.GetAllocator());
                        allocation.layerName = name.Value();
                        allocation.channel = static_cast<int32>(index);
                        const AssetId layer = isHole ? EngineTerrainHoleLayerId
                                                     : FixedId(LevelTagsFirstLayerId + index);
                        if (auto assigned = allocation.layerInfo.TryAssign(layer, StringView());
                            !assigned) {
                            return assigned;
                        }

                        if (auto pushed = allocations.TryPushBack(Move(allocation)); !pushed) {
                            return pushed;
                        }
                    }

                    return Result<void>::Success();
                })
            .IsOk();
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
                count += IsDerivedAssetTagKey(tag.key.View()) ? 1 : 0;
            }
        }

        return count;
    }

    // 원본 id와 값 layers의 조합이 태그이면서 원본이 레벨 패키지의 Hard 의존인지다.
    bool TaggedAndHard(uint64 id, StringView layers = "") noexcept {
        auto entry = project.index.FindById(FixedId(LevelTagsMainId));
        if (!entry) {
            return false;
        }

        bool tagged = false;
        for (const PackageTag& tag : entry.Value()->tags) {
            DerivedAssetRecipe recipe(env.allocator);
            auto read = ReadDerivedAssetTag(tag.key.View(), tag.value.View(), recipe);
            CHECK(read);
            if (read && read.Value()) {
                const DerivedAssetRecipeView view = recipe.View();
                tagged = tagged || (view.generator == TerrainMaterialGeneratorName &&
                                    view.source == FixedId(id) && view.value == layers);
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
    ObjectHandle ownerComponent{};
    ObjectHandle region{};
    ObjectHandle component{};
    uint64 contexts = 0;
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

    // 같은 조합은 하나이고 빈 칸은 내지 않는다.
    REQUIRE(scene.SetMaterials({BaseId, 0, BaseId, 0}));
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 1 && scene.TaggedAndHard(BaseId));

    REQUIRE(scene.SetMaterials({0, 0, 0, 0}));
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 0);
    REQUIRE(scene.world->Shutdown());
}

// 태그는 component가 쓰는 조합이다. component가 머티리얼을 덮으면 그 proxy의 머티리얼은 내지
// 않는다.
TEST(TerrainLevelTags_SaveTagsCombinations) {
    LevelTagsScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetMaterials({BaseId, 0, VillainId, 0}));
    const StringView layers[] = {"Rock", "Grass"};
    REQUIRE(scene.Paint(scene.ownerComponent, layers, false));
    REQUIRE(scene.Paint(scene.component, Span<const StringView>(layers, 1), true));
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 2);
    CHECK(scene.TaggedAndHard(BaseId, "0:grass,0:rock"));
    CHECK(scene.TaggedAndHard(VillainId, "holes,0:hole,0:rock"));

    // 배치를 바꾸었다가 되돌리면 태그도 돌아온다.
    REQUIRE(scene.Paint(scene.ownerComponent, Span<const StringView>(layers, 1), false));
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 2);
    CHECK(scene.TaggedAndHard(BaseId, "0:rock"));
    REQUIRE(scene.Paint(scene.ownerComponent, layers, false));
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 2);
    CHECK(scene.TaggedAndHard(BaseId, "0:grass,0:rock"));

    // 디스크에서 다시 열어 저장해도 같다.
    REQUIRE(scene.OpenWorld());
    REQUIRE(scene.Save());
    CHECK(scene.TagCount() == 2);
    CHECK(scene.TaggedAndHard(BaseId, "0:grass,0:rock"));
    CHECK(scene.TaggedAndHard(VillainId, "holes,0:hole,0:rock"));
    REQUIRE(scene.world->Shutdown());
}

// Polyte를 켠 proxy의 component는 heightmap의 조합에 더해 Polyte의 조합도 낸다. 끄면 낸 태그가
// 없어진다(16.5절).
TEST(TerrainLevelTags_SaveTagsPolyteCombinations) {
    LevelTagsScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.SetMaterials({BaseId, DerivedId, VillainId, 0}));
    const StringView layers[] = {"Rock", "Grass"};
    REQUIRE(scene.Paint(scene.ownerComponent, layers, true));
    REQUIRE(scene.Paint(scene.component, Span<const StringView>(layers, 1), false));
    const auto enable = [&](bool enabled) noexcept {
        return scene.world
            ->With<TerrainProxy>(scene.owner,
                                 [&](TerrainProxy& proxy) noexcept {
                                     proxy.enablePolyte = enabled;
                                     return Result<void>::Success();
                                 })
            .IsOk();
    };
    REQUIRE(scene.Save());
    const usize heightmapTags = scene.TagCount();
    CHECK(scene.TaggedAndHard(BaseId, "holes,0:grass,0:hole,0:rock"));
    CHECK(scene.TaggedAndHard(DerivedId, "holes,0:grass,0:hole,0:rock"));
    CHECK(scene.TaggedAndHard(VillainId, "0:rock"));

    // LOD 0의 원본 하나뿐이고 구멍이 없다. 여기서는 주인의 값만 바꾸고 region으로 퍼뜨리지 않으므로
    // region의 component는 내지 않는다.
    REQUIRE(enable(true) && scene.Save());
    CHECK(scene.TagCount() == heightmapTags + 1);
    CHECK(scene.TaggedAndHard(BaseId, "polyte,0:grass,0:rock"));
    CHECK(scene.TaggedAndHard(BaseId, "holes,0:grass,0:hole,0:rock"));
    REQUIRE(enable(false) && scene.Save());
    CHECK(scene.TagCount() == heightmapTags);
    CHECK(!scene.TaggedAndHard(BaseId, "polyte,0:grass,0:rock"));
    REQUIRE(scene.world->Shutdown());
}

// 쿠킹처럼 World가 없는 Registry의 component도 같은 조합을 낸다. 지형 밖의 component는 내지 않는다.
TEST(TerrainLevelTags_ReadsWithoutAWorld) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterWorldTypes(env.modules) && RegisterTerrainTypes(env.modules));
    AssetTypeHookTable hooks(env.allocator, env.types);
    Array<AssetTypeHookRegistration> tokens(env.allocator);
    REQUIRE(RegisterTerrainLevelTags(hooks, tokens));
    RegistryOptions options;
    options.names = &env.names;
    ObjectRegistry registry(env.allocator, env.types, ContextId{LevelTagsContextHigh, 1}, options);
    const ObjectAccessContext access = registry.OwnerAccess();
    ObjectAccessScope scope(access);
    {
        auto region = registry.NewObject<TerrainRegion>(access, GeneratedType<TerrainRegion>::Id(),
                                                        ObjectHandle{}, "Region");
        auto plain =
            registry.NewObject<Actor>(access, GeneratedType<Actor>::Id(), ObjectHandle{}, "Plain");
        REQUIRE(region && plain);
        TerrainRegion* proxy = Pointer<TerrainRegion>(registry, region.Value().Handle());
        REQUIRE(proxy != nullptr);
        REQUIRE(proxy->terrainMaterial.TryAssign(FixedId(BaseId), StringView()));
        const TypeId type = GeneratedType<TerrainComponent>::Id();
        auto inside = registry.NewObject<TerrainComponent>(access, type, region.Value().Handle(),
                                                           "Component");
        auto outside =
            registry.NewObject<TerrainComponent>(access, type, plain.Value().Handle(), "Component");
        REQUIRE(inside && outside);
        TerrainComponent* component = Pointer<TerrainComponent>(registry, inside.Value().Handle());
        REQUIRE(component != nullptr && component->GetOwner().IsNull());
        const ObjectHandle nodes[] = {region.Value().Handle(), inside.Value().Handle(),
                                      outside.Value().Handle()};
        LevelNodeTagSink sink(env.allocator);
        REQUIRE(CollectLevelNodeTags(env.allocator, hooks, registry, access, nodes, sink));
        REQUIRE(sink.Tags().Size() == 1);
        CHECK(sink.Tags()[0].asset.asset == FixedId(BaseId));
    }

    CHECK(registry.Shutdown(access));
}

// Polyte를 켠 proxy는 저장된 묶음마다 메시 하나를 낸다. 끄면 목록이 남아 있어도 내지 않는다.
// 레벨을 적지 않은 묶음은 저장을 막는다.
TEST(TerrainLevelTags_PolyteGroups) {
    AssetEnv env;
    REQUIRE(env.Ready() && RegisterWorldTypes(env.modules) && RegisterTerrainTypes(env.modules));
    AssetTypeHookTable hooks(env.allocator, env.types);
    Array<AssetTypeHookRegistration> tokens(env.allocator);
    REQUIRE(RegisterTerrainLevelTags(hooks, tokens));
    RegistryOptions options;
    options.names = &env.names;
    ObjectRegistry registry(env.allocator, env.types, ContextId{LevelTagsContextHigh, 2}, options);
    const ObjectAccessContext access = registry.OwnerAccess();
    ObjectAccessScope scope(access);
    {
        auto region = registry.NewObject<TerrainRegion>(access, GeneratedType<TerrainRegion>::Id(),
                                                        ObjectHandle{}, "Region");
        REQUIRE(region);
        TerrainRegion* proxy = Pointer<TerrainRegion>(registry, region.Value().Handle());
        REQUIRE(proxy != nullptr);
        proxy->terrainGuid = OpsTerrainGuid();
        for (int32 index = 0; index < 2; ++index) {
            TerrainPolyteGroup group(proxy->polyteGroups.GetAllocator());
            group.firstCell = IntVec2(index * 8, -8);
            REQUIRE(group.level.TryAssign(FixedId(LevelTagsMainId), StringView()));
            REQUIRE(proxy->polyteGroups.TryPushBack(Move(group)));
        }

        const ObjectHandle nodes[] = {region.Value().Handle()};
        const auto collect = [&](LevelNodeTagSink& sink) noexcept {
            return CollectLevelNodeTags(env.allocator, hooks, registry, access, nodes, sink);
        };
        LevelNodeTagSink off(env.allocator);
        REQUIRE(collect(off));
        CHECK(off.Tags().IsEmpty());

        proxy->enablePolyte = true;
        LevelNodeTagSink on(env.allocator);
        REQUIRE(collect(on));
        REQUIRE(on.Tags().Size() == 2);
        for (const TerrainPolyteGroup& group : proxy->polyteGroups) {
            String value(env.allocator);
            REQUIRE(TerrainPolyteRecipe::Of(OpsTerrainGuid(), group).Encode(env.allocator, value));
            usize found = 0;
            for (const LevelNodeTag& tag : on.Tags()) {
                CHECK(tag.asset.asset == FixedId(LevelTagsMainId));
                found += tag.value.View() == value.View() ? 1 : 0;
            }

            CHECK(found == 1);
        }

        // 모두 구멍인 묶음은 메시가 없다.
        proxy->polyteGroups[0].isEmpty = true;
        LevelNodeTagSink holes(env.allocator);
        REQUIRE(collect(holes));
        CHECK(holes.Tags().Size() == 1);
        REQUIRE(proxy->polyteGroups[1].level.TryAssign(AssetId{}, StringView()));
        LevelNodeTagSink unnamed(env.allocator);
        CHECK(collect(unnamed).Error() == ErrorCode::InvalidArgument);
    }

    CHECK(registry.Shutdown(access));
}

} // namespace rocks::test::terrain_level_tags_tests_file

#endif // ROCKS_WITH_EDITOR_DATA
