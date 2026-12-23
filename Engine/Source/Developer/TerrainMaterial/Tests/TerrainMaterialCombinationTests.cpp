#include "../../MaterialCook/Tests/MaterialLayerWeightSceneTestSupport.h"

#include <AssetDatabase/DerivedAssetGeneratorTable.h>
#include <AssetDatabase/DerivedAssetResolve.h>
#include <AssetRuntime/AssetTypeHooks.h>
#include <AssetRuntime/DerivedAsset.h>
#include <AssetRuntime/PackageReader.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Diagnostics/LogSystem.h>
#include <Core/Diagnostics/RuntimeLogSink.h>
#include <Core/Optional.h>
#include <Material/MaterialAssetHooks.h>
#include <MaterialSchema/VertexInputUsage.h>
#include <Terrain/Render/TerrainMaterialCombinationText.h>
#include <TerrainMaterial/TerrainMaterialCombination.h>
#include <TerrainMaterial/TerrainMaterialHoles.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 지형 조합 생성기의 시험이다(Docs/Design/Terrain 14.5.1절): 레시피 값의 검사, 색인 항목과 실제
// 패키지의 대조, 만든 instance의 값, 원본이 틀렸을 때의 오류.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr usize CombinationPackageCount = 3;
constexpr uint64 CombinationParentId = VariantScene::FirstIdValue;
constexpr StringView CombinationFiles[CombinationPackageCount] = {"Terrain.rasset", "Brick.rasset",
                                                                  "EmptyWeightmap.rasset"};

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

// 지형 머티리얼 로그의 Warning을 센다.
class CombinationWarnings final : public RuntimeLogSink {
public:
    Result<void> Write(const LogEvent& event) noexcept override {
        count += event.level == LogLevel::Warning && event.category == StringView("TerrainMaterial")
                     ? 1u
                     : 0u;
        return Result<void>::Success();
    }

    uint32 count = 0;
};

bool HasEntryDependency(const AssetIndexEntry& entry, AssetId id,
                        PackageDependencyKind kind) noexcept {
    for (const PackageDependencyEntry& dependency : entry.dependencies) {
        if (dependency.asset == id && dependency.kind == kind) {
            return true;
        }
    }

    return false;
}

} // namespace

// 인코더가 냈을 글만 받는다. 받은 글의 항목 내용은 layer가 있는지에 따라 다르다.
TEST(TerrainMaterialCombination_DescribesOnlyCanonicalValues) {
    CombinationScene scene;
    REQUIRE(scene.ready);
    const AssetId material = asset_test::FixedId(MaterialIdValue);
    const StringView invalid[] = {"grass",
                                  "0:",
                                  ":grass",
                                  "0:Grass",
                                  "00:grass",
                                  "0:grass,",
                                  ",0:grass",
                                  "1:rock,0:grass",
                                  "0:rock,1:grass",
                                  "0:grass,0:grass",
                                  "1:grass,0:grass",
                                  "0:grass,holes",
                                  "holes,holes",
                                  "holes,",
                                  "Holes",
                                  "holes0:grass",
                                  "0:a%2cb",
                                  "0:a%2",
                                  "0:a%41b",
                                  "-1:grass",
                                  "4294967296:grass",
                                  "0 :grass",
                                  "0:a%GGb",
                                  "0:a%FF"};
    for (const StringView value : invalid) {
        DerivedAssetDescription description(scene.Memory());
        const Result<void> described =
            scene.generator.Describe({TerrainMaterialGeneratorName, material, value}, description);
        CHECK(!described && described.Error() == ErrorCode::InvalidArgument);
    }

    for (const StringView value : {StringView("0:a%2Cb,3:rock"), StringView("0:젖은%2Cgrass%25흙"),
                                   StringView("0:grass,1:grass"), StringView("holes,0:holes"),
                                   StringView("holes"), StringView()}) {
        DerivedAssetDescription description(scene.Memory());
        REQUIRE(
            scene.generator.Describe({TerrainMaterialGeneratorName, material, value}, description));
        CHECK(description.type == GeneratedType<MaterialInstance>::Id());
        CHECK(description.dependencies.Size() == (value.Contains(":") ? 3u : 2u));
        CHECK(description.exportTypes.IsEmpty() && description.tags.Size() == 1);
    }
}

// 만든 instance는 원본을 부모로 하고 layer 자리와 지형 정점 입력을 갖는다. 색인 항목은 저장 hook과
// 실제 패키지가 내는 태그와 의존을 모두 담는다.
TEST(TerrainMaterialCombination_BuildsMatchingInstance) {
    CombinationScene scene;
    REQUIRE(scene.ready);
    Allocator& allocator = scene.Memory();
    const TerrainCombinationLayer layers[] = {{"Rock", 1}, {"Grass", 0}};
    String painted(allocator);
    REQUIRE(EncodeTerrainMaterialCombination(allocator, layers, false, painted));
    AssetTypeHookTable hooks(allocator, scene.Env().types);
    Array<AssetTypeHookRegistration> registrations(allocator);
    REQUIRE(RegisterMaterialAssetHooks(hooks, registrations));
    ObjectRegistry& registry = scene.set.Registry();
    for (const StringView value : {painted.View(), StringView()}) {
        const AssetId id = scene.Resolve(MaterialIdValue, value);
        REQUIRE(!id.IsNull());
        AssetDiagnostic failure;
        auto package = scene.set.Open(id, nullptr, &failure);
        REQUIRE(package);
        const ObjectHandle material = editor_set_test::RepresentativeOf(scene.set, MaterialIdValue);
        auto instance = registry.FindChild(scene.set.Access(), package.Value(), "");
        REQUIRE(instance && !material.IsNull());
        const bool matched = asset_test::WithBorrow<MaterialInstance>(
            registry, instance.Value(), [&](MaterialInstance& made) noexcept {
                NamePool& names = *registry.Names();
                CHECK(made.parent.Handle() == material);
                const usize count = value.IsEmpty() ? 0 : 2;
                CHECK(made.staticLayerWeights.Size() == count);
                CHECK(made.layerTextures.Size() == (value.IsEmpty() ? 0u : 1u));
                if (made.staticLayerWeights.Size() == count && count != 0) {
                    CHECK(made.staticLayerWeights[0].layerName ==
                              names.TryIntern("grass").Value() &&
                          made.staticLayerWeights[0].weightmapIndex == 0);
                    CHECK(made.staticLayerWeights[1].layerName == names.TryIntern("rock").Value() &&
                          made.staticLayerWeights[1].weightmapIndex == 1);
                }

                const auto& traits = made.traitOverrides;
                CHECK(!traits.blendMode.HasValue());
                CHECK(traits.addedVertexInputs.Size() == 1 &&
                      traits.addedVertexInputs[0] ==
                          names.TryIntern(material::TerrainVertexInputName).Value());
                CHECK(traits.removedVertexInputs.Size() ==
                      Span<const StringView>(material::MeshVertexInputNames).Size());
                return true;
            });
        CHECK(matched);

        auto entry = scene.project.index.FindById(id);
        REQUIRE(entry);
        AssetTagSink tags(allocator);
        AssetDependencySink builds(allocator);
        const TypeId type = GeneratedType<MaterialInstance>::Id();
        REQUIRE(hooks.CollectTags(registry, scene.set.Access(), instance.Value(), type, id, tags));
        REQUIRE(hooks.CollectBuildDependencies(registry, scene.set.Access(), instance.Value(), type,
                                               id, builds));
        REQUIRE(tags.Tags().Size() == entry.Value()->tags.Size());
        for (usize index = 0; index < tags.Tags().Size(); ++index) {
            CHECK(tags.Tags()[index].key.View() == entry.Value()->tags[index].key.View());
            CHECK(tags.Tags()[index].value.View() == entry.Value()->tags[index].value.View());
        }

        for (const PackageDependencyEntry& dependency : builds.Dependencies()) {
            CHECK(HasEntryDependency(*entry.Value(), dependency.asset, dependency.kind));
        }

        const Array<uint8> bytes =
            asset_test::Write(allocator, registry, package.Value(), asset_test::EditorOptions());
        PackageReadOptions reading;
        reading.expectedKind = PackageKind::Editor;
        auto contents = ReadPackage(allocator, bytes.View(), reading);
        REQUIRE(contents);
        CHECK(!contents.Value().dependencies.IsEmpty());
        for (const PackageDependencyEntry& dependency : contents.Value().dependencies) {
            CHECK(HasEntryDependency(*entry.Value(), dependency.asset, dependency.kind));
        }

        REQUIRE(scene.set.CloseOpened({}));
    }
}

// 구멍 마커가 있으면 부모 사슬이 정한 blend mode가 Opaque일 때만 Masked로 덮는다. 값마다 다른
// 조합이라 매번 새로 만들어진다.
TEST(TerrainMaterialCombination_MasksOpaqueSources) {
    CombinationScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = scene.set.Registry();
    REQUIRE(scene.set.Open(asset_test::FixedId(CombinationParentId)));
    const ObjectHandle root = editor_set_test::RepresentativeOf(scene.set, MaterialIdValue);
    const ObjectHandle parent = editor_set_test::RepresentativeOf(scene.set, CombinationParentId);
    REQUIRE(!root.IsNull() && !parent.IsNull());
    const auto setRoot = [&](BlendMode mode, bool engineDefault) noexcept {
        return asset_test::WithBorrow<Material>(registry, root, [&](Material& value) noexcept {
            value.traits.blendMode = mode;
            value.traits.engineDefaultMaterial = engineDefault;
            return true;
        });
    };
    const auto setParent = [&](Optional<BlendMode> mode) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(registry, parent,
                                                        [&](MaterialInstance& value) noexcept {
                                                            value.traitOverrides.blendMode = mode;
                                                            return true;
                                                        });
    };

    REQUIRE(setRoot(BlendMode::Opaque, false));
    CHECK(!scene.OpenBlendMode(MaterialIdValue, "0:grass").HasValue());
    CHECK(scene.OpenBlendMode(MaterialIdValue, "holes,0:grass") == BlendMode::Masked);
    CHECK(scene.OpenBlendMode(CombinationParentId, "holes,0:grass") == BlendMode::Masked);
    // instance가 덮은 값이 루트 값보다 먼저다.
    REQUIRE(setParent(BlendMode::Translucent));
    CHECK(!scene.OpenBlendMode(CombinationParentId, "holes,1:grass").HasValue());
    REQUIRE(setRoot(BlendMode::Masked, false));
    CHECK(!scene.OpenBlendMode(MaterialIdValue, "holes,1:grass").HasValue());
    REQUIRE(setParent(BlendMode::Opaque));
    CHECK(scene.OpenBlendMode(CombinationParentId, "holes,2:grass") == BlendMode::Masked);

    // 엔진 기본 머티리얼은 덮지 않고 알린다.
    CombinationWarnings warnings;
    LogSystemConfig config;
    config.mode = LogMode::Manual;
    LogSystem logs(scene.Memory(), config);
    REQUIRE(logs.Start());
    REQUIRE(logs.AddSink(warnings));
    const LogInstallScope installed(logs);
    REQUIRE(setRoot(BlendMode::Opaque, true));
    REQUIRE(setParent({}));
    CHECK(!scene.OpenBlendMode(MaterialIdValue, "holes,3:grass").HasValue());
    (void)logs.Pump();
    CHECK(warnings.count == 1);
    CHECK(!scene.OpenBlendMode(CombinationParentId, "holes,3:grass").HasValue());
    (void)logs.Pump();
    CHECK(warnings.count == 2);
    REQUIRE(setRoot(BlendMode::Opaque, false));
}

// 에디터의 알림도 생성기와 같은 판단을 쓴다. 루트 머티리얼과 instance를 모두 받는다.
TEST(TerrainMaterialCombination_ResolvesHoleMasking) {
    CombinationScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = scene.set.Registry();
    REQUIRE(scene.set.Open(asset_test::FixedId(CombinationParentId)));
    const ObjectHandle root = editor_set_test::RepresentativeOf(scene.set, MaterialIdValue);
    const ObjectHandle parent = editor_set_test::RepresentativeOf(scene.set, CombinationParentId);
    REQUIRE(!root.IsNull() && !parent.IsNull());
    const struct {
        BlendMode rootMode;
        bool engineDefault;
        Optional<BlendMode> parentMode;
        TerrainHoleMasking ofRoot;
        TerrainHoleMasking ofParent;
    } cases[] = {
        {BlendMode::Opaque,
         false,
         {},
         TerrainHoleMasking::OverrideToMasked,
         TerrainHoleMasking::OverrideToMasked},
        {BlendMode::Opaque, false, BlendMode::Masked, TerrainHoleMasking::OverrideToMasked,
         TerrainHoleMasking::Unchanged},
        {BlendMode::Masked, false, BlendMode::Opaque, TerrainHoleMasking::Unchanged,
         TerrainHoleMasking::OverrideToMasked},
        {BlendMode::Opaque,
         true,
         {},
         TerrainHoleMasking::Impossible,
         TerrainHoleMasking::Impossible},
        {BlendMode::Opaque, true, BlendMode::Masked, TerrainHoleMasking::Impossible,
         TerrainHoleMasking::Unchanged},
    };
    for (const auto& item : cases) {
        REQUIRE(asset_test::WithBorrow<Material>(registry, root, [&](Material& value) noexcept {
            value.traits.blendMode = item.rootMode;
            value.traits.engineDefaultMaterial = item.engineDefault;
            return true;
        }));
        REQUIRE(asset_test::WithBorrow<MaterialInstance>(
            registry, parent, [&](MaterialInstance& value) noexcept {
                value.traitOverrides.blendMode = item.parentMode;
                return true;
            }));
        auto ofRoot = ResolveTerrainHoleMasking(registry, scene.set.Access(), root);
        auto ofParent = ResolveTerrainHoleMasking(registry, scene.set.Access(), parent);
        REQUIRE(ofRoot && ofParent);
        CHECK(ofRoot.Value() == item.ofRoot);
        CHECK(ofParent.Value() == item.ofParent);
    }

    CHECK(ResolveTerrainHoleMasking(registry, scene.set.Access(), ObjectHandle{}).Error() ==
          ErrorCode::InvalidArgument);
    REQUIRE(scene.set.Open(asset_test::FixedId(BrickIdValue)));
    const ObjectHandle brick = editor_set_test::RepresentativeOf(scene.set, BrickIdValue);
    CHECK(ResolveTerrainHoleMasking(registry, scene.set.Access(), brick).Error() ==
          ErrorCode::TypeMismatch);
}

// 원본이 머티리얼이 아니면 TypeMismatch다.
TEST(TerrainMaterialCombination_RejectsWrongSource) {
    CombinationScene scene;
    REQUIRE(scene.ready);
    const AssetId wrong = scene.Resolve(BrickIdValue, "0:grass");
    REQUIRE(!wrong.IsNull());
    CHECK(scene.set.Open(wrong).Error() == ErrorCode::TypeMismatch);
    CHECK(scene.set.Count() == 0);
}

// 빈 weightmap이 없으면 layer가 있는 조합만 막힌다. 장면은 프로세스의 노드 목록에 지형 노드를
// 등록하므로 시험 하나에 하나만 만든다.
TEST(TerrainMaterialCombination_NeedsEmptyWeightmap) {
    CombinationScene missing(false);
    REQUIRE(missing.ready);
    const AssetId painted = missing.Resolve(MaterialIdValue, "0:grass");
    REQUIRE(!painted.IsNull());
    AssetDiagnostic failure;
    CHECK(!missing.set.Open(painted, nullptr, &failure));
    CHECK(failure.code == AssetDiagnosticCode::MissingDependency &&
          failure.asset == material::EmptyWeightmapTextureId && failure.related == painted);
    const AssetId unpainted = missing.Resolve(MaterialIdValue, "");
    REQUIRE(!unpainted.IsNull());
    CHECK(missing.set.Open(unpainted));
}
#endif

} // namespace rocks::material_cook_test
