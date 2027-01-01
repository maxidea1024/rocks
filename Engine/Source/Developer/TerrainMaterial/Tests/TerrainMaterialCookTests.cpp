#include "../../MaterialCook/Tests/MaterialLayerWeightSceneTestSupport.h"

#include <AssetRuntime/AssetTypeHooks.h>
#include <Base/Compiler.h>
#include <Base/InitializerList.h>
#include <Core/Text/NamePool.h>
#include <Material/MaterialAssetHooks.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <PhysicsAssets/PhysicalMaterial.generated.h>
#include <PhysicsAssets/PhysicalMaterial.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 지형 노드가 있는 머티리얼의 쿠킹 시험이다(Docs/Design/Terrain 14.6.3절): 실제 형식 넷의 컴파일과
// 물리 재질 참조의 에셋 의존.
namespace rocks::material_cook_test {

#if ROCKS_WITH_EDITOR_DATA
namespace {

constexpr Guid TerrainBlendNodeId{0x5442ull, 1};
constexpr Guid TerrainMaskNodeId{0x5442ull, 2};
constexpr Guid TerrainPhysicalNodeId{0x5442ull, 3};
constexpr uint64 PhysicalMaterialIdValue = 0x9e0;
constexpr usize PhysicalMaterialSlot = 3;

constexpr Guid TerrainElementId(usize index) noexcept {
    return Guid{0x5445ull, index + 1};
}

// 지형 노드를 등록하고 그 속성 타입을 아는 장면이다.
struct TerrainMaterialScene : WeightedMaterialScene {
    TerrainMaterialScene() noexcept : WeightedMaterialScene(TerrainMaterialNodes()) {
        ready = ready && RegisterTerrainMaterialTypes(variants.scene.env.modules).IsOk();
    }

    // Emissive = LayerBlend(Grass weight, Rock height, Snow alpha), OpacityMask =
    // VisibilityMask이고 첫 instance는 Masked다.
    bool BuildBlend() noexcept {
        struct Layer {
            StringView name;
            TerrainLayerBlendType type;
        };
        const Layer layers[] = {{"Grass", TerrainLayerBlendType::WeightBlend},
                                {"Rock", TerrainLayerBlendType::HeightBlend},
                                {"Snow", TerrainLayerBlendType::AlphaBlend}};
        ProcessorScene& scene = variants.scene;
        NamePool& names = *Registry().Names();
        TerrainLayerBlendProperties properties(scene.env.allocator);
        for (usize index = 0; index < Span<const Layer>(layers).Size(); ++index) {
            auto name = names.TryIntern(layers[index].name);
            if (!name) {
                return false;
            }

            TerrainBlendLayer layer;
            layer.id = TerrainElementId(index);
            layer.layerName = name.Value();
            layer.blendType = layers[index].type;
            layer.constLayerInput = Vec3(0.25f, 0.5f, 0.75f);
            if (!properties.layers.TryPushBack(layer)) {
                return false;
            }
        }

        auto grass = material::MaterialGuidPinKey(names, "L_", TerrainElementId(0));
        auto height = material::MaterialGuidPinKey(names, "H_", TerrainElementId(1));
        auto result = names.TryIntern("Result");
        if (!grass || !height || !result) {
            return false;
        }

        const bool built = asset_test::WithBorrow<Material>(
            Registry(), scene.material, [&](Material& value) noexcept {
                if (!scene.AddNode(value.graph, TerrainBlendNodeId, TerrainLayerBlendNodeType,
                                   &properties) ||
                    !scene.AddNode<TerrainLayerBlendProperties>(
                        value.graph, TerrainMaskNodeId, TerrainVisibilityMaskNodeType, nullptr) ||
                    !scene.Connect(value.graph, TerrainMaskNodeId, "Result", OutputNodeId,
                                   "OpacityMask")) {
                    return false;
                }

                // 벽돌 텍스처는 Grass로, Gloss는 Rock의 height로 가고 Emissive는 섞은 결과가 된다.
                Array<nodegraph::GraphEdge>& edges = value.graph.graphs[0].edges;
                bool replaced = false;
                for (nodegraph::GraphEdge& edge : edges) {
                    if (edge.fromNode != SampleNodeId) {
                        continue;
                    }

                    nodegraph::GraphEdge emissive = edge;
                    emissive.fromNode = TerrainBlendNodeId;
                    emissive.fromPin = result.Value();
                    edge.toNode = TerrainBlendNodeId;
                    edge.toPin = grass.Value();
                    replaced = edges.TryPushBack(emissive).IsOk();
                    break;
                }

                nodegraph::GraphEdge gloss;
                gloss.fromNode = ParameterNodeId;
                gloss.fromPin = result.Value();
                gloss.toNode = TerrainBlendNodeId;
                gloss.toPin = height.Value();
                return replaced && edges.TryPushBack(gloss).IsOk();
            });
        return built && asset_test::WithBorrow<MaterialInstance>(
                            Registry(), variants.handles[0], [](MaterialInstance& value) noexcept {
                                value.traitOverrides.blendMode = BlendMode::Masked;
                                return true;
                            });
    }

    // grass 종류 asset을 참조하는 GrassOutput 하나를 둔다. 입력은 Gloss다.
    bool BuildGrassOutput(AssetId asset) noexcept {
        ProcessorScene& scene = variants.scene;
        NamePool& names = *Registry().Names();
        TerrainGrassOutputProperties properties(scene.env.allocator);
        TerrainGrassInput input;
        input.id = TerrainElementId(0);
        input.grassType.assetId = asset;
        auto pin = material::MaterialGuidPinKey(names, "G_", TerrainElementId(0));
        return pin && properties.grassTypes.TryPushBack(input) &&
               AddOutput(TerrainGrassOutputNodeType, pin.Value(), properties);
    }

    // 물리 재질 asset을 참조하는 PhysicalMaterialOutput 하나를 둔다. 입력은 Gloss다.
    bool BuildPhysicalOutput(AssetId asset) noexcept {
        ProcessorScene& scene = variants.scene;
        NamePool& names = *Registry().Names();
        TerrainPhysicalMaterialOutputProperties properties(scene.env.allocator);
        TerrainPhysicalMaterialInput input;
        input.id = TerrainElementId(0);
        input.physicalMaterial.assetId = asset;
        auto pin = material::MaterialGuidPinKey(names, "M_", TerrainElementId(0));
        return pin && properties.inputs.TryPushBack(input) &&
               AddOutput(TerrainPhysicalMaterialOutputNodeType, pin.Value(), properties);
    }

    // type 출력 노드를 더하고 Gloss를 pin에 잇는다.
    template <class Properties>
    bool AddOutput(StringView type, Name pin, const Properties& properties) noexcept {
        ProcessorScene& scene = variants.scene;
        auto result = Registry().Names()->TryIntern("Result");
        if (!result) {
            return false;
        }

        return asset_test::WithBorrow<Material>(
            Registry(), scene.material, [&](Material& value) noexcept {
                nodegraph::GraphEdge edge;
                edge.fromNode = ParameterNodeId;
                edge.fromPin = result.Value();
                edge.toNode = TerrainPhysicalNodeId;
                edge.toPin = pin;
                return scene.AddNode(value.graph, TerrainPhysicalNodeId, type, &properties) &&
                       value.graph.graphs[0].edges.TryPushBack(edge).IsOk();
            });
    }
};

} // namespace

// layer 셋을 섞고 구멍을 뚫는 지형 머티리얼이 형식 넷에서 컴파일된다.
TEST(TerrainMaterialCook_CompilesPerFormat) {
    WeightedMaterialCompiler compiler("terrainmaterialcook");
    if (!compiler.available) {
        printf("[SKIP] TerrainMaterialCook_CompilesPerFormat: no shader compile tools\n");
        return;
    }

    const SceneWeight weights[] = {
        {"Grass", 0}, {"Rock", 0}, {"Snow", 1}, {EngineTerrainHoleLayerName, 1}};
    for (const CompiledFormat& one : CompiledFormats) {
        TerrainMaterialScene scene;
        REQUIRE(scene.ready && scene.BuildBlend());
        shader::ShaderLibraryCookReport report(manager_test::TestAllocator());
        const Result<void> compiled =
            compiler.Compile(scene, one.format, one.backend, weights, 0, report);
        if (HasUnsupportedFormat(report)) {
            printf("[SKIP] TerrainMaterialCook_CompilesPerFormat: this host cannot build %.*s\n",
                   static_cast<int>(one.format.ByteCount()), one.format.Data());
            continue;
        }

        PrintCompileFailures(report);
        CHECK(compiled);
        CHECK(report.failures.IsEmpty());
    }
}

namespace {

// 출력 노드의 참조 asset은 쿠킹 입력에 역할 role로 모인다. 쿠킹도 된다(번역은 에셋의 내용을 읽지
// 않는다). 물리 재질은 머티리얼의 테이블이 Hard로 쥐므로 Build 의존이 아니고, 그 밖의 역할은 Build
// 의존이다. object는 모인 참조가 가리켜야 하는 객체다.
void CheckOutputReference(TerrainMaterialScene& scene, AssetId asset,
                          material::MaterialAssetReferenceRole role, ObjectHandle object) noexcept {
    ProcessorScene& base = scene.variants.scene;
    AssetTypeHookTable table(base.env.allocator, base.env.types);
    Array<AssetTypeHookRegistration> registrations(base.env.allocator);
    REQUIRE(RegisterMaterialAssetHooks(table, registrations));
    AssetDependencySink dependencies(base.env.allocator);
    ObjectRegistry& registry = scene.Registry();
    REQUIRE(table.CollectBuildDependencies(registry, registry.OwnerAccess(), base.material,
                                           TypeIdOf<Material>(),
                                           asset_test::FixedId(MaterialIdValue), dependencies));
    if (role == material::MaterialAssetReferenceRole::PhysicalMaterial) {
        CHECK(dependencies.Dependencies().IsEmpty());
        REQUIRE(base.Sync());
        REQUIRE(asset_test::WithBorrow<Material>(
            registry, base.material, [&](Material& value) noexcept {
                const auto& table = value.referencedPhysicalMaterials;
                return object.IsNull() ? table.IsEmpty() : table.Size() == 1 && table[0] == object;
            }));
    } else {
        REQUIRE(dependencies.Dependencies().Size() == 1);
        CHECK(dependencies.Dependencies()[0].asset == asset);
        CHECK(dependencies.Dependencies()[0].kind == PackageDependencyKind::Build);
    }

    auto nodes = material::MaterialNodeLibrary::Get().Current();
    REQUIRE(nodes);
    const MaterialCookGatherContext gather{&registry, registry.OwnerAccess(), &base.opener,
                                           nodes.Value().Get()};
    MaterialCookSources sources(base.env.allocator);
    REQUIRE(
        asset_test::WithBorrow<Material>(registry, base.material, [&](Material& value) noexcept {
            return sources.Gather(gather, value.graph).IsOk();
        }));
    usize found = 0;
    for (const MaterialCookReference& reference : sources.References()) {
        if (reference.role == role) {
            ++found;
            CHECK(reference.asset == asset);
            CHECK(reference.object == object);
        }
    }

    CHECK(found == 1);
    CookOut out(base.env.allocator);
    CHECK(base.Cook(out));
}

} // namespace

// 다른 클래스의 에셋이면 object가 없다.
TEST(TerrainMaterialCook_PhysicalMaterialReference) {
    for (const bool valid : {true, false}) {
        TerrainMaterialScene scene;
        REQUIRE(scene.ready);
        const ObjectHandle physical = scene.variants.scene.MakeAsset<PhysicalMaterial>(
            PhysicalMaterialIdValue, PhysicalMaterialSlot);
        REQUIRE(!physical.IsNull());
        const AssetId asset = asset_test::FixedId(valid ? PhysicalMaterialIdValue : BrickIdValue);
        REQUIRE(scene.BuildPhysicalOutput(asset));
        CheckOutputReference(scene, asset, material::MaterialAssetReferenceRole::PhysicalMaterial,
                             valid ? physical : ObjectHandle{});
    }
}

// grass 종류의 클래스는 머티리얼 쿠킹이 모른다. 어떤 에셋이든 그대로 모은다.
TEST(TerrainMaterialCook_GrassTypeReference) {
    TerrainMaterialScene scene;
    REQUIRE(scene.ready);
    const ObjectHandle other = scene.variants.scene.MakeAsset<PhysicalMaterial>(
        PhysicalMaterialIdValue, PhysicalMaterialSlot);
    REQUIRE(!other.IsNull());
    const AssetId asset = asset_test::FixedId(PhysicalMaterialIdValue);
    REQUIRE(scene.BuildGrassOutput(asset));
    CheckOutputReference(scene, asset, material::MaterialAssetReferenceRole::Opaque, other);
}
#endif

} // namespace rocks::material_cook_test
