#include "../../MaterialCompiler/Tests/MaterialLayerWeightTestNodes.h"
#include "MaterialBundleCompileTestSupport.h"
#include "MaterialCookProcessorTestSupport.h"
#include "MaterialVariantSceneTestSupport.h"

#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <MaterialCompiler/MaterialNodeModule.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCook/MaterialCookSources.h>
#include <MaterialCook/MaterialTranslationKey.h>
#include <MaterialSchema/StaticLayerWeightOverride.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

// 칠 layer weight의 쿠킹 시험이다(Docs/Design/Terrain 14.6.2절): instance 상속과 변형 판정, 빈
// weightmap 참조의 동기화, 쿠킹한 파라미터 테이블, 예약된 이름, 번역 키, 실제 형식 넷의 컴파일, GL
// ES에서 쓸 수 있는 weightmap 수.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

namespace node_test = material_node_test_support;

constexpr Guid LayerWeightNodeId{0x4c57ull, 1};
constexpr Guid LayerWeightProductId{0x4c57ull, 2};
constexpr usize EmptyWeightmapSlot = 2;
constexpr StringView ReservedMaskName = "LAYERMASK_Grass";

struct SceneWeight {
    StringView layer;
    uint32 weightmap = 0;
};

// 머티리얼이 Test.LayerWeight(Grass) × Gloss를 PixelDepthOffset에 내는 인스턴스 장면이다.
struct LayerWeightScene {
    // hasEmptyWeightmap이 거짓이면 엔진의 빈 weightmap이 없는 장면이다.
    explicit LayerWeightScene(bool hasEmptyWeightmap = true) noexcept {
        auto registered = material::RegisterMaterialNodes(node_test::TestLayerWeightModule());
        if (!registered || !variants.ready) {
            return;
        }

        registration = Move(registered.Value());
        if (hasEmptyWeightmap) {
            emptyWeightmap = variants.scene.MakeAsset<Texture2D>(material::EmptyWeightmapTextureId,
                                                                 EmptyWeightmapSlot);
            if (emptyWeightmap.IsNull() || !SetLinear(true)) {
                return;
            }
        }

        ready = BuildLayerGraph();
    }

    ObjectRegistry& Registry() noexcept {
        return *variants.scene.env.source;
    }

    bool SetLinear(bool linear) noexcept {
        return asset_test::WithBorrow<Texture2D>(Registry(), emptyWeightmap,
                                                 [&](Texture2D& value) noexcept {
                                                     value.srgb = linear ? 0 : 1;
                                                     return true;
                                                 });
    }

    bool BuildLayerGraph() noexcept {
        ProcessorScene& scene = variants.scene;
        return asset_test::WithBorrow<Material>(
            Registry(), scene.material, [&](Material& value) noexcept {
                NamePool& names = *Registry().Names();
                const material::Constant4Properties weight =
                    node_test::LayerWeightProperties(node_test::GrassLayer);
                auto result = names.TryIntern("Result");
                auto staticMesh = names.TryIntern(material::StaticMeshVertexInputName);
                if (!result || !staticMesh ||
                    !material::AddVertexInput(value.usage, staticMesh.Value()) ||
                    !scene.AddNode(value.graph, LayerWeightNodeId, node_test::LayerWeightType,
                                   &weight) ||
                    !scene.AddNode<material::ConstantProperties>(value.graph, LayerWeightProductId,
                                                                 "Material.Multiply", nullptr) ||
                    !scene.Connect(value.graph, LayerWeightNodeId, "Result", LayerWeightProductId,
                                   "A") ||
                    !scene.Connect(value.graph, ParameterNodeId, "Result", LayerWeightProductId,
                                   "B")) {
                    return false;
                }

                nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
                edge.fromNode = LayerWeightProductId;
                edge.fromPin = result.Value();
                return true;
            });
    }

    bool RenameGloss(StringView name) noexcept {
        ProcessorScene& scene = variants.scene;
        const material::ScalarParameterProperties renamed =
            scene.Parameter(name, GlossId, GlossDefault);
        return asset_test::WithBorrow<Material>(
            Registry(), scene.material, [&](Material& value) noexcept {
                for (nodegraph::GraphNode& node : value.graph.graphs[0].nodes) {
                    if (node.id == ParameterNodeId) {
                        node.properties.bytes.Clear();
                        return scene.Save(renamed, node.properties.bytes);
                    }
                }

                return false;
            });
    }

    // index 인스턴스의 목록을 바꾼다(부모와 다른 값은 그대로다).
    bool SetWeights(usize index, Span<const SceneWeight> weights) noexcept {
        return asset_test::WithBorrow<MaterialInstance>(
            Registry(), variants.handles[index], [&](MaterialInstance& value) noexcept {
                value.staticLayerWeights.Clear();
                for (const SceneWeight& weight : weights) {
                    material::StaticLayerWeightOverride item;
                    if (!weight.layer.IsEmpty()) {
                        auto name = Registry().Names()->TryIntern(weight.layer);
                        if (!name) {
                            return false;
                        }

                        item.layerName = name.Value();
                    }

                    item.weightmapIndex = weight.weightmap;
                    if (!value.staticLayerWeights.TryPushBack(item)) {
                        return false;
                    }
                }

                return true;
            });
    }

    // 참조를 동기화하고 바뀌었는가를 돌려준다(1·0, 오류는 -1).
    int32 Sync(usize index) noexcept {
        auto nodes = material::MaterialNodeLibrary::Get().Current();
        if (!nodes) {
            return -1;
        }

        const MaterialCookGatherContext gather{&Registry(), Registry().OwnerAccess(),
                                               &variants.scene.opener, nodes.Value().Get()};
        bool changed = false;
        if (!SyncMaterialInstanceReferences(gather, variants.handles[index], changed)) {
            return -1;
        }

        return changed ? 1 : 0;
    }

    // layerTextures가 빈 weightmap 하나인가(1), 비었는가(0), 그 밖(-1)이다.
    int32 LayerTextures(usize index) noexcept {
        int32 result = -1;
        (void)asset_test::WithBorrow<MaterialInstance>(
            Registry(), variants.handles[index], [&](MaterialInstance& value) noexcept {
                if (value.layerTextures.IsEmpty()) {
                    result = 0;
                } else if (value.layerTextures.Size() == 1 &&
                           value.layerTextures[0] == emptyWeightmap) {
                    result = 1;
                }

                return true;
            });
        return result;
    }

    VariantScene variants;
    material::MaterialNodeRegistration registration;
    ObjectHandle emptyWeightmap{};
    bool ready = false;
};

// index 인스턴스의 유효 목록이 expected인가다(정규형).
bool EffectiveWeightsAre(LayerWeightScene& scene, usize index,
                         Span<const SceneWeight> expected) noexcept {
    MaterialStaticVariantInputs inputs(scene.variants.scene.env.allocator);
    if (!ResolveMaterialStaticVariantInputs(scene.Registry(), scene.Registry().OwnerAccess(),
                                            scene.variants.handles[index], inputs) ||
        inputs.layerWeights.Size() != expected.Size()) {
        return false;
    }

    for (usize at = 0; at < expected.Size(); ++at) {
        if (!(inputs.layerWeights[at].layerName.View() == expected[at].layer) ||
            inputs.layerWeights[at].weightmapIndex != expected[at].weightmap) {
            return false;
        }
    }

    return true;
}

} // namespace

// 목록이 있는 가장 가까운 instance의 목록만 쓴다. 이름마다 합치지 않는다.
TEST(MaterialCook_LayerWeightInheritance) {
    LayerWeightScene scene;
    REQUIRE(scene.ready);
    VariantScene& variants = scene.variants;
    REQUIRE(variants.Setup(0, variants.scene.material, -1, NoEdit));
    REQUIRE(variants.Setup(1, variants.handles[0], -1, NoEdit));
    REQUIRE(variants.Setup(2, variants.handles[1], -1, NoEdit));
    const SceneWeight parent[] = {{"Rock", 1}, {"GRASS", 0}};
    const SceneWeight child[] = {{"Dirt", 0}};
    REQUIRE(scene.SetWeights(0, parent));
    REQUIRE(scene.SetWeights(2, child));
    const SceneWeight inherited[] = {{"grass", 0}, {"rock", 1}};
    const SceneWeight own[] = {{"dirt", 0}};
    CHECK(EffectiveWeightsAre(scene, 0, inherited));
    CHECK(EffectiveWeightsAre(scene, 1, inherited));
    CHECK(EffectiveWeightsAre(scene, 2, own));

    // 자기 목록이 있을 때만 변형이다.
    const bool variant[] = {true, false, true};
    for (usize index = 0; index < Span<const bool>(variant).Size(); ++index) {
        auto judged = IsMaterialStaticVariant(scene.Registry(), scene.Registry().OwnerAccess(),
                                              variants.handles[index]);
        REQUIRE(judged);
        CHECK(judged.Value() == variant[index]);
    }

    const SceneWeight unnamed[] = {{"Grass", 0}, {StringView(), 1}};
    REQUIRE(scene.SetWeights(0, unnamed));
    MaterialStaticVariantInputs inputs(variants.scene.env.allocator);
    CHECK(ResolveMaterialStaticVariantInputs(scene.Registry(), scene.Registry().OwnerAccess(),
                                             variants.handles[1], inputs)
              .Error() == ErrorCode::InvalidArgument);
}

// 목록이 있는 instance만 빈 weightmap을 쥔다. 물려받는 자식은 부모의 테이블을 쓴다.
TEST(MaterialCook_LayerWeightReferences) {
    LayerWeightScene scene;
    REQUIRE(scene.ready);
    VariantScene& variants = scene.variants;
    ProcessorScene& base = variants.scene;
    REQUIRE(variants.Setup(0, base.material, -1, NoEdit));
    REQUIRE(variants.Setup(1, variants.handles[0], -1,
                           [](ObjectRegistry&, MaterialInstance& value) noexcept {
                               value.traitOverrides.blendMode = BlendMode::Masked;
                               return true;
                           }));
    const SceneWeight weights[] = {{"Grass", 0}, {"Grass", 1}};
    REQUIRE(scene.SetWeights(0, weights));
    CHECK(scene.LayerTextures(0) == 0);
    {
        CookOut out(base.env.allocator);
        CHECK(!variants.Cook(0, out));
        CHECK(out.failure.code == AssetDiagnosticCode::MaterialReferencesOutOfSync);
        CHECK(out.failure.related == material::EmptyWeightmapTextureId);
    }

    CHECK(scene.Sync(0) == 1);
    CHECK(scene.LayerTextures(0) == 1);
    CHECK(scene.Sync(0) == 0);
    CHECK(scene.Sync(1) == 0);
    CHECK(scene.LayerTextures(1) == 0);
    for (const usize index : {usize{0}, usize{1}}) {
        CookOut out(base.env.allocator);
        CHECK(variants.Cook(index, out));
    }

    REQUIRE(scene.SetWeights(0, {}));
    CHECK(scene.Sync(0) == 1);
    CHECK(scene.LayerTextures(0) == 0);
}

// 자기 목록이 있는 자식(레이어 스택도 덮는다)은 부모의 테이블에 빈 weightmap이 있는 동안 더하지
// 않는다. 부모가 목록을 비우면 자식은 다시 동기화할 때까지 쿠킹이 실패한다.
TEST(MaterialCook_LayerWeightChildReferences) {
    LayerWeightScene scene;
    REQUIRE(scene.ready);
    VariantScene& variants = scene.variants;
    ProcessorScene& base = variants.scene;
    REQUIRE(variants.Setup(0, base.material, -1, NoEdit));
    REQUIRE(variants.Setup(1, variants.handles[0], -1,
                           [](ObjectRegistry&, MaterialInstance& value) noexcept {
                               value.overridesLayerStack = true;
                               return true;
                           }));
    const SceneWeight parent[] = {{"Grass", 0}};
    const SceneWeight child[] = {{"Dirt", 0}, {"Grass", 1}};
    REQUIRE(scene.SetWeights(0, parent));
    REQUIRE(scene.SetWeights(1, child));
    REQUIRE(scene.Sync(0) == 1);
    CHECK(scene.Sync(1) == 0);
    CHECK(scene.LayerTextures(1) == 0);
    {
        CookOut out(base.env.allocator);
        CHECK(variants.Cook(1, out));
    }

    REQUIRE(scene.SetWeights(0, {}));
    REQUIRE(scene.Sync(0) == 1);
    {
        CookOut out(base.env.allocator);
        CHECK(!variants.Cook(1, out));
        CHECK(out.failure.code == AssetDiagnosticCode::MaterialReferencesOutOfSync);
    }

    CHECK(scene.Sync(1) == 1);
    CHECK(scene.LayerTextures(1) == 1);
    CookOut out(base.env.allocator);
    CHECK(variants.Cook(1, out));
}

// 엔진의 빈 weightmap을 열지 못하면 동기화와 쿠킹이 모두 실패한다.
TEST(MaterialCook_LayerWeightMissingEmptyWeightmap) {
    LayerWeightScene scene(false);
    REQUIRE(scene.ready);
    VariantScene& variants = scene.variants;
    REQUIRE(variants.Setup(0, variants.scene.material, -1, NoEdit));
    CHECK(scene.Sync(0) == 0);
    const SceneWeight weights[] = {{"Grass", 0}};
    REQUIRE(scene.SetWeights(0, weights));
    CHECK(scene.Sync(0) == -1);
    CookOut out(variants.scene.env.allocator);
    CHECK(!variants.Cook(0, out));
}

// 쿠킹한 파라미터 테이블에 두 파라미터가 기본값과 함께 있고, 키는 런타임이 만드는 키와 같다. 목록을
// 물려받는 변형 자식의 테이블도 같다.
TEST(MaterialCook_LayerWeightParameterTable) {
    LayerWeightScene scene;
    REQUIRE(scene.ready);
    VariantScene& variants = scene.variants;
    ProcessorScene& base = variants.scene;
    REQUIRE(variants.Setup(0, base.material, -1, NoEdit));
    REQUIRE(variants.Setup(1, variants.handles[0], -1,
                           [](ObjectRegistry&, MaterialInstance& value) noexcept {
                               value.traitOverrides.blendMode = BlendMode::Masked;
                               return true;
                           }));
    const SceneWeight weights[] = {{"Grass", 0}};
    REQUIRE(scene.SetWeights(0, weights));
    REQUIRE(scene.Sync(0) == 1);
    CookOut root(base.env.allocator);
    CookOut instance(base.env.allocator);
    CookOut child(base.env.allocator);
    REQUIRE(base.Cook(root));
    REQUIRE(variants.Cook(0, instance));
    REQUIRE(variants.Cook(1, child));
    DefaultCookProcessor textures;
    CookOut brick(base.env.allocator);
    CookOut empty(base.env.allocator);
    CookContext brickContext = base.Context(base.packages[1].Handle(), BrickIdValue, brick);
    REQUIRE(textures.Cook(brickContext));
    CookContext emptyContext =
        base.Context(base.packages[EmptyWeightmapSlot].Handle(), BrickIdValue, empty);
    base.entry.id = material::EmptyWeightmapTextureId;
    REQUIRE(textures.Cook(emptyContext));

    constexpr usize PackageCount = 5;
    constexpr usize InstanceCount = 2;
    Array<uint8> files[PackageCount] = {asset_test::Copy(base.env.allocator, instance.sink.Bytes()),
                                        asset_test::Copy(base.env.allocator, child.sink.Bytes()),
                                        asset_test::Copy(base.env.allocator, root.sink.Bytes()),
                                        asset_test::Copy(base.env.allocator, brick.sink.Bytes()),
                                        asset_test::Copy(base.env.allocator, empty.sink.Bytes())};
    RootRef<Object> loaded[PackageCount];
    ObjectHandle handles[PackageCount];
    REQUIRE(asset_test::LoadAll(base.env, *base.env.target, files, PackageKind::Cooked, nullptr,
                                loaded, handles));
    material::ParameterKey weightmapKey(base.env.allocator);
    material::ParameterKey maskKey(base.env.allocator);
    material::MakeGeneratedParameterKey("Weightmap0", weightmapKey);
    material::MakeGeneratedParameterKey("LayerMask_grass", maskKey);
    for (usize index = 0; index < InstanceCount; ++index) {
        auto found = base.env.target->FindObject(base.env.target->OwnerAccess(), handles[index],
                                                 StringView());
        REQUIRE(found);
        const MaterialInstance* cooked =
            asset_test::Pointer<MaterialInstance>(*base.env.target, found.Value());
        REQUIRE(cooked != nullptr);
        const Array<material::MaterialParameterInfo>& table = cooked->staticPermutation.parameters;
        CHECK(material::ValidateMaterialParameterTable(table.View()));
        REQUIRE(table.Size() == 3);
        const material::MaterialParameterInfo* weightmap = nullptr;
        const material::MaterialParameterInfo* mask = nullptr;
        for (const material::MaterialParameterInfo& parameter : table) {
            if (material::CompareParameterKeys(parameter.key, weightmapKey) == 0) {
                weightmap = &parameter;
            } else if (material::CompareParameterKeys(parameter.key, maskKey) == 0) {
                mask = &parameter;
            }
        }

        REQUIRE(weightmap != nullptr && mask != nullptr);
        CHECK(weightmap->type == material::MaterialParameterType::Texture);
        // 번호 공간은 루트의 테이블(벽돌 하나) 뒤에 부모 instance의 layerTextures가 온다.
        CHECK(weightmap->texture == 1);
        CHECK(mask->type == material::MaterialParameterType::Vector);
        CHECK(mask->defaults[0] == 1.0 && mask->defaults[1] == 0.0 && mask->defaults[2] == 0.0 &&
              mask->defaults[3] == 0.0);
    }
}

// 그래프의 파라미터가 예약된 이름을 쓰면 오류다. 칠 layer가 없는 변형에서는 막지 않는다.
TEST(MaterialCook_LayerWeightReservedName) {
    LayerWeightScene scene;
    REQUIRE(scene.ready);
    VariantScene& variants = scene.variants;
    ProcessorScene& base = variants.scene;
    REQUIRE(variants.Setup(0, base.material, -1, NoEdit));
    const SceneWeight weights[] = {{"Grass", 0}};
    REQUIRE(scene.SetWeights(0, weights));
    REQUIRE(scene.Sync(0) == 1);
    REQUIRE(scene.RenameGloss(ReservedMaskName));
    CookOut root(base.env.allocator);
    CHECK(base.Cook(root));
    CookOut out(base.env.allocator);
    CHECK(!variants.Cook(0, out));
    CHECK(out.failure.code == AssetDiagnosticCode::MaterialTranslationFailed);
    CHECK(out.failure.detail ==
          static_cast<uint64>(material::MaterialDiagnosticCode::ParameterConflict));
}

// 번역 키: 조합, 미리보기, 빈 weightmap의 사실마다 다르고 순서와 대소문자에는 무관하다. 모르는
// 종류의 static 값은 오류다.
TEST(MaterialCook_LayerWeightTranslationKey) {
    LayerWeightScene scene;
    REQUIRE(scene.ready);
    ProcessorScene& base = scene.variants.scene;
    ObjectRegistry& registry = scene.Registry();
    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    MaterialCookCatalog catalog(base.env.allocator, *registry.Names(), nodes.Value());
    REQUIRE(catalog.Initialize());
    const MaterialCookGatherContext gather{&registry, registry.OwnerAccess(), &base.opener,
                                           nodes.Value().Get()};
    const material::MaterialTraitsDesc traits;
    const auto keyOf =
        [&](Span<const SceneWeight> weights, bool preview = false,
            Span<const material::MaterialStaticParameterValue> statics = {}) noexcept {
            Result<ContentHash> key = Result<ContentHash>::Failure(ErrorCode::NotFound);
            Array<material::MaterialStaticLayerWeight> list(base.env.allocator);
            for (const SceneWeight& weight : weights) {
                CHECK(material::AddStaticLayerWeight(weight.layer, weight.weightmap, list));
            }

            CHECK(material::NormalizeStaticLayerWeights(list));
            (void)asset_test::WithBorrow<Material>(
                registry, base.material, [&](Material& value) noexcept {
                    Array<MaterialCookReference> extra(base.env.allocator);
                    MaterialCookSources sources(base.env.allocator);
                    if (!AddMaterialVariantReferences({}, list.View(), extra) ||
                        !sources.Gather(gather, value.graph, extra.View())) {
                        return false;
                    }

                    MaterialTranslationKeyDesc desc;
                    desc.catalog = &catalog;
                    desc.registry = &registry;
                    desc.access = registry.OwnerAccess();
                    desc.root = &value.graph;
                    desc.traits = &traits;
                    desc.statics = statics;
                    desc.layerWeights = list.View();
                    desc.preview = preview;
                    desc.sources = &sources;
                    key = ComputeMaterialTranslationKey(desc);
                    return true;
                });
            return key;
        };
    const SceneWeight first[] = {{"Grass", 0}, {"Rock", 1}};
    const SceneWeight reordered[] = {{"ROCK", 1}, {"grass", 0}, {"Rock", 1}};
    const SceneWeight moved[] = {{"Grass", 1}, {"Rock", 0}};
    const SceneWeight fewer[] = {{"Grass", 0}};
    auto key = keyOf(first);
    auto same = keyOf(reordered);
    REQUIRE(key && same);
    CHECK(key.Value() == same.Value());
    const Span<const SceneWeight> others[] = {moved, fewer, {}};
    for (const Span<const SceneWeight> other : others) {
        auto different = keyOf(other);
        REQUIRE(different);
        CHECK(!(different.Value() == key.Value()));
    }

    auto preview = keyOf(first, true);
    REQUIRE(preview);
    CHECK(!(preview.Value() == key.Value()));

    material::MaterialStaticParameterValue unknown;
    unknown.parameterId = Guid{0x4c57ull, 9};
    unknown.kind = static_cast<material::MaterialStaticParameterKind>(0xff);
    CHECK(keyOf(first, false, Span<const material::MaterialStaticParameterValue>(&unknown, 1))
              .Error() == ErrorCode::InvalidArgument);

    auto none = keyOf({});
    REQUIRE(none);
    REQUIRE(scene.SetLinear(false));
    auto changed = keyOf(first);
    auto noneAfter = keyOf({});
    REQUIRE(changed && noneAfter);
    CHECK(!(changed.Value() == key.Value()));
    CHECK(noneAfter.Value() == none.Value());
}

namespace {

// weightmap 여러 개를 읽는 instance를 실제 형식으로 쿠킹하고 컴파일하는 도구다.
struct LayerWeightCompiler {
    explicit LayerWeightCompiler(const char* folder) noexcept {
        available = manager_test::WorkerExecutable(worker) && work.Make(folder) &&
                    manager_test::ToolsReady(worker, work);
    }

    // Grass가 weightmap 0..count-1에 있는 instance를 컴파일한다. 준비가 실패하면 InvalidArgument다.
    Result<void> Compile(StringView format, StringView backend, uint32 count,
                         shader::ShaderLibraryCookReport& report) noexcept {
        const auto failed = []() noexcept {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        };
        shader::ShaderFormatSnapshot snapshot(manager_test::TestAllocator());
        LayerWeightScene scene;
        VariantScene& variants = scene.variants;
        ProcessorScene& base = variants.scene;
        if (!scene.ready ||
            !shader::LoadShaderFormatSnapshot(shader::ShaderFormatDirectory, format, snapshot) ||
            !base.UseFormat(shader::MakeShaderFormatFacts(snapshot.definition), backend) ||
            !variants.Setup(0, base.material, -1, NoEdit)) {
            return failed();
        }

        Array<SceneWeight> weights(base.env.allocator);
        for (uint32 index = 0; index < count; ++index) {
            if (!weights.TryPushBack(SceneWeight{"Grass", index})) {
                return failed();
            }
        }

        // 형식을 바꾼 뒤의 사실로 쿠킹한다(장면의 처리기는 만들 때의 형식을 쥔다).
        MaterialShaderBundleTable table(base.env.allocator);
        MaterialCookProcessor materials(
            base.env.allocator, Span<const shader::ShaderFormatFacts>(base.formats), nullptr);
        materials.SetBundleTable(&table);
        MaterialInstanceCookProcessor instances(materials);
        CookOut out(base.env.allocator);
        if (!scene.SetWeights(0, weights.View()) || scene.Sync(0) != 1) {
            return failed();
        }

        CookContext context =
            base.Context(variants.packages[0].Handle(), VariantScene::FirstIdValue, out);
        if (!instances.Cook(context)) {
            return failed();
        }

        char workRoot[manager_test::ManagerPathBytes];
        if (snprintf(workRoot, sizeof(workRoot), "%s/Work%.*s%u", work.Path(),
                     static_cast<int>(backend.ByteCount()), backend.Data(), count) <= 0) {
            return failed();
        }

        return CompileMaterialBundles(base, table, asset_test::FixedId(VariantScene::FirstIdValue),
                                      GeneratedType<MaterialInstance>::Id(), snapshot,
                                      StringView(worker), StringView(workRoot), report);
    }

    char worker[manager_test::ManagerPathBytes] = {};
    shader_source_test::Fixture work;
    bool available = false;
};

void PrintFailures(const shader::ShaderLibraryCookReport& report) noexcept {
    for (const shader::ShaderLibraryCookJobFailure& failure : report.failures) {
        fprintf(stderr, "%s %s: %.*s\n", failure.formatId, failure.typeName,
                static_cast<int>(failure.diagnostics.ByteCount()), failure.diagnostics.Data());
    }
}

} // namespace

// weightmap 둘을 더해 자르는 셰이더가 형식 넷에서 컴파일된다.
TEST(MaterialCook_LayerWeightCompilesPerFormat) {
    LayerWeightCompiler compiler("materialcooklayerweight");
    if (!compiler.available) {
        printf("[SKIP] MaterialCook_LayerWeightCompilesPerFormat: no shader compile tools\n");
        return;
    }

    struct Case {
        StringView format;
        StringView backend;
    };
    const Case cases[] = {{"D3D12_SM6", "D3D12"},
                          {"VULKAN_SM5", "Vulkan"},
                          {"D3D11_SM5", "D3D11"},
                          {"GLES31_PC", "OpenGL"}};
    for (const Case& one : cases) {
        shader::ShaderLibraryCookReport report(manager_test::TestAllocator());
        const Result<void> compiled = compiler.Compile(one.format, one.backend, 2, report);
        if (HasUnsupportedFormat(report)) {
            printf("[SKIP] MaterialCook_LayerWeightCompilesPerFormat: this host cannot build "
                   "%.*s\n",
                   static_cast<int>(one.format.ByteCount()), one.format.Data());
            continue;
        }

        PrintFailures(report);
        CHECK(compiled);
        CHECK(report.failures.IsEmpty());
    }
}

// GL ES는 weightmap마다 결합 sampler 하나를 쓴다. 이 머티리얼(다른 텍스처 하나)이 쓸 수 있는
// weightmap 수를 고정한다. 수가 바뀌면 엔진 셰이더가 쓰는 텍스처 수가 바뀐 것이다(지형 14.6.2절의
// 값도 고친다).
TEST(MaterialCook_LayerWeightGlesTextureSlots) {
    constexpr uint32 GlesWeightmaps = 8;
    constexpr uint32 SampledTextureLimit = 16;
    LayerWeightCompiler compiler("materialcooklayerslots");
    if (!compiler.available) {
        printf("[SKIP] MaterialCook_LayerWeightGlesTextureSlots: no shader compile tools\n");
        return;
    }

    // 1이면 컴파일되고, 0이면 텍스처 수 상한으로만 실패하고, 그 밖은 -1이다. 만들지 못하는
    // 형식이면 skipped를 켠다.
    bool skipped = false;
    const auto fits = [&](uint32 count) noexcept {
        shader::ShaderLibraryCookReport report(manager_test::TestAllocator());
        const Result<void> compiled = compiler.Compile("GLES31_PC", "OpenGL", count, report);
        skipped = skipped || HasUnsupportedFormat(report);
        if (compiled) {
            return 1;
        }

        for (const shader::ShaderLibraryCookJobFailure& failure : report.failures) {
            if (!failure.diagnostics.View().Contains("sampled texture count")) {
                PrintFailures(report);
                return -1;
            }
        }

        return report.failures.IsEmpty() ? -1 : 0;
    };
    const int32 within = fits(GlesWeightmaps);
    if (skipped) {
        printf("[SKIP] MaterialCook_LayerWeightGlesTextureSlots: this host cannot build "
               "GLES31_PC\n");
        return;
    }

    const int32 beyond = fits(GlesWeightmaps + 1);
    CHECK(within == 1);
    CHECK(beyond == 0);
    if (within == 1 && beyond == 0) {
        return;
    }

    // 고정한 수가 틀렸으면 실제 수를 알린다.
    uint32 measured = 0;
    while (measured < SampledTextureLimit && fits(measured + 1) == 1) {
        ++measured;
    }

    fprintf(stderr, "GLES31_PC fits %u weightmaps, expected %u\n", measured, GlesWeightmaps);
}
#endif

} // namespace rocks::material_cook_test
