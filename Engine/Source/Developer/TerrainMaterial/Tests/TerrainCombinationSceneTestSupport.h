#pragma once

#include "../../MaterialCook/Tests/MaterialLayerWeightSceneTestSupport.h"

#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/Compiler.h>
#include <Core/Optional.h>
#include <Material/MaterialAssetHooks.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <TerrainMaterial/TerrainMaterialCombination.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 지형 노드를 등록하고 원본 머티리얼을 패키지 집합에서 여는 시험 장면이다(Docs/Design/Terrain
// 14.5.1절). 조합 생성기와 칠 layer 이름의 시험이 함께 쓴다.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
inline constexpr usize CombinationPackageCount = 3;
inline constexpr uint64 CombinationParentId = VariantScene::FirstIdValue;
inline constexpr StringView CombinationFiles[CombinationPackageCount] = {
    "Terrain.rasset", "Brick.rasset", "EmptyWeightmap.rasset"};

// 원본 머티리얼, 텍스처, 빈 weightmap(선택)이 디스크에 있고 생성기를 건 패키지 집합이다.
struct CombinationScene {
    explicit CombinationScene(bool hasEmptyWeightmap = true) noexcept
        : source(TerrainMaterialNodes(), hasEmptyWeightmap), project(Memory()),
          generators(Memory()), set(Memory(), editor_set_test::Config(Env(), project)) {
        ready = source.ready && project.ready && project.files.Ready() && generators.Add(generator);
        for (usize slot = 0; ready && slot < (hasEmptyWeightmap ? CombinationPackageCount
                                                                : CombinationPackageCount - 1);
             ++slot) {
            const Array<uint8> bytes = asset_test::Write(
                Memory(), source.Registry(), source.variants.scene.packages[slot].Handle(),
                asset_test::EditorOptions());
            ready = !bytes.IsEmpty() && project.files.AddFile(CombinationFiles[slot], bytes.View());
        }

        // 원본을 부모로 하는 보통 instance다(그것도 원본이 될 수 있다).
        ready = ready && source.variants.Setup(0, source.variants.scene.material, -1, NoEdit);
        if (ready) {
            const Array<uint8> bytes =
                asset_test::Write(Memory(), source.Registry(), source.variants.packages[0].Handle(),
                                  asset_test::EditorOptions());
            ready = !bytes.IsEmpty() && project.files.AddFile("Parent.rasset", bytes.View());
        }

        ready = ready && project.Rebuild() && set.Initialize();
        (void)set.SetDerivedGenerators(&generators);
    }

    asset_test::AssetEnv& Env() noexcept {
        return source.variants.scene.env;
    }

    Allocator& Memory() noexcept {
        return Env().allocator;
    }

    // 원본 sourceId와 값 value의 조합 하나를 색인에 두고 그 id를 돌려준다. 실패하면 null이다.
    AssetId Resolve(uint64 sourceId, StringView value) noexcept {
        const DerivedAssetRecipeView recipes[] = {
            {TerrainMaterialGeneratorName, asset_test::FixedId(sourceId), value}};
        auto id = DerivedAssetId(recipes[0]);
        return id && AddDerivedAsset(project.index, generators, recipes[0]) &&
                       ResolveDerivedAssets(project.index, generators, recipes)
                   ? id.Value()
                   : AssetId{};
    }

    // 원본 sourceId와 값 value의 조합을 열어 blend mode 덮어쓰기를 돌려준다. 열지 못하면 시험이
    // 실패하고 없음을 돌려준다.
    Optional<BlendMode> OpenBlendMode(uint64 sourceId, StringView value) noexcept {
        const AssetId id = Resolve(sourceId, value);
        auto package = set.Open(id);
        CHECK(!id.IsNull() && package);
        if (!package) {
            return {};
        }

        auto instance = set.Registry().FindChild(set.Access(), package.Value(), "");
        CHECK(instance);
        Optional<BlendMode> result;
        if (instance) {
            CHECK(asset_test::WithBorrow<MaterialInstance>(
                set.Registry(), instance.Value(), [&](MaterialInstance& made) noexcept {
                    result = made.traitOverrides.blendMode;
                    return true;
                }));
        }

        return result;
    }

    WeightedMaterialScene source;
    editor_set_test::Project project;
    TerrainMaterialCombination generator;
    DerivedAssetGeneratorTable generators;
    EditorPackageSet set;
    bool ready = false;
};

inline bool HasEntryDependency(const AssetIndexEntry& entry, const AssetId& id,
                               PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        if (dependency.asset == id && dependency.kind == kind) {
            return true;
        }
    }

    return false;
}

// 색인 항목 entry가 연 패키지 package의 instance에서 저장 hook이 모으는 태그와 의존, 저장한 byte의
// 의존을 모두 담는가다. 틀린 것은 시험 실패로 적는다.
inline bool CheckEntryMatchesPackage(CombinationScene& scene, const AssetId& id,
                                     ObjectHandle package, ObjectHandle instance) noexcept {
    Allocator& allocator = scene.Memory();
    ObjectRegistry& registry = scene.set.Registry();
    AssetTypeHookTable hooks(allocator, scene.Env().types);
    Array<AssetTypeHookRegistration> registrations(allocator);
    auto entry = scene.project.index.FindById(id);
    AssetTagSink tags(allocator);
    AssetDependencySink builds(allocator);
    const TypeId type = GeneratedType<MaterialInstance>::Id();
    if (!entry || !RegisterMaterialAssetHooks(hooks, registrations) ||
        !hooks.CollectTags(registry, scene.set.Access(), instance, type, id, tags) ||
        !hooks.CollectBuildDependencies(registry, scene.set.Access(), instance, type, id, builds) ||
        tags.Tags().Size() != entry.Value()->tags.Size()) {
        return false;
    }

    for (usize index = 0; index < tags.Tags().Size(); ++index) {
        CHECK(tags.Tags()[index].key.View() == entry.Value()->tags[index].key.View());
        CHECK(tags.Tags()[index].value.View() == entry.Value()->tags[index].value.View());
    }

    for (const PackageDependencyEntry& dependency : builds.Dependencies()) {
        CHECK(HasEntryDependency(*entry.Value(), dependency.asset, dependency.kind));
    }

    const Array<uint8> bytes =
        asset_test::Write(allocator, registry, package, asset_test::EditorOptions());
    PackageReadOptions reading;
    reading.expectedKind = PackageKind::Editor;
    auto contents = ReadPackage(allocator, bytes.View(), reading);
    if (!contents || contents.Value().dependencies.IsEmpty()) {
        return false;
    }

    for (const PackageDependencyEntry& dependency : contents.Value().dependencies) {
        CHECK(HasEntryDependency(*entry.Value(), dependency.asset, dependency.kind));
    }

    return true;
}
#endif

} // namespace rocks::material_cook_test
