#include "MaterialCookProcessorTestSupport.h"

#include <Material/ParameterCollection.generated.h>
#include <Material/ParameterCollection.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialNodePreview.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialSchema/Nodes/Constants/Constant3Properties.generated.h>
#include <MaterialSchema/Nodes/Constants/Constant3Properties.h>
#include <MaterialSchema/Nodes/Parameters/ParameterCollectionValueProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ParameterCollectionValueProperties.h>

// 노드 하나를 그리는 머티리얼을 메모리에서 만드는 시험이다(Docs/Design/MaterialEditor 12.5b절).
namespace rocks::material_cook_test {

namespace {

constexpr Guid PreviewBrokenNodeId{0x11, 0x50};
constexpr Guid PreviewUnknownNodeId{0x11, 0x51};

struct NodePreviewScene {
    NodePreviewScene() noexcept
        : catalog(scene.env.allocator, *scene.env.source->Names()), prepared(scene.env.allocator),
          references(scene.env.allocator) {
        ready = scene.ready && catalog.Initialize().IsOk();
        target =
            MakeMaterialTranslationTarget(material::MaterialQualityLevel::None, scene.formats[0]);
    }

    // 지금 그래프를 모은다. 참조 표는 필드가 아니라 모은 결과에서 만든다.
    bool Prepare() noexcept {
        const MaterialCookGatherContext gather{scene.env.source.Get(),
                                               scene.env.source->OwnerAccess(), &scene.opener,
                                               &catalog.Nodes()};
        return prepared.Prepare(gather, catalog, scene.material).IsOk() &&
               CollectMaterialReferenceTables(prepared.Sources(), references).IsOk();
    }

    Result<void> Build(Guid node, MaterialNodePreview& out) noexcept {
        return BuildMaterialNodePreview(scene.env.allocator,
                                        {.names = *scene.env.source->Names(),
                                         .catalog = catalog,
                                         .prepared = prepared,
                                         .references = references,
                                         .formatId = "TEST_PC",
                                         .target = target},
                                        node, out);
    }

    template <typename Edit>
    bool EditGraph(Edit&& edit) noexcept {
        return asset_test::WithBorrow<Material>(
            *scene.env.source, scene.material,
            [&](Material& value) noexcept { return edit(value); });
    }

    ProcessorScene scene;
    MaterialCookCatalog catalog;
    MaterialTranslationPrepared prepared;
    MaterialReferenceTables references;
    material::MaterialTranslationTarget target{};
    bool ready = false;
};

} // namespace

// 텍스처 표본 노드: 텍스처 하나를 읽는 artifact와 셰이더 묶음이 나오고, UI pass의 셰이더만 만든다.
// 다시 만들어도 같은 셰이더 집합이다.
TEST(MaterialNodePreviewBuild_MakesUiMaterial) {
    NodePreviewScene scene;
    REQUIRE(scene.ready && scene.Prepare());
    Allocator& allocator = scene.scene.env.allocator;
    MaterialNodePreview preview(allocator);
    REQUIRE(scene.Build(SampleNodeId, preview));
    REQUIRE(preview.IsReady());
    CHECK(preview.problem.IsEmpty());
    CHECK(preview.components == 3);
    REQUIRE(preview.artifacts.Size() == 1 && preview.formatArtifacts.Size() == 1);
    CHECK(preview.formatArtifacts[0].formatId.View() == "TEST_PC");
    CHECK(preview.formatArtifacts[0].quality == material::MaterialQualityLevel::None);
    CHECK(preview.formatArtifacts[0].artifact == 0);
    CHECK(preview.artifacts[0].textures.Size() == 1);
    REQUIRE(scene.references.textures.Size() == 1);
    CHECK(scene.references.textures[0] == scene.scene.brick);
    CHECK(preview.bundle->formatId.View() == "TEST_PC");
    CHECK(preview.bundle->shaderSetId == preview.artifacts[0].shaderSetId);
    CHECK(preview.bundle->vertexInputTypes.IsEmpty());
    CHECK(preview.bundle->asset == asset_test::FixedId(MaterialIdValue));

    shader::ShaderTypeRegistry registry(allocator);
    REQUIRE(registry.Register(render::RendererShaderTypes()));
    REQUIRE(registry.Register(ui::UiShaderTypes()));
    REQUIRE(registry.RegisterVertexInputTypes(render::RendererVertexInputTypes()));
    REQUIRE(registry.Freeze());
    Array<shader::ShaderLibraryCombination> plans(allocator);
    REQUIRE(shader::EnumerateMaterialShaderCombinations(
        registry.Types(), {}, scene.scene.formats[0], preview.bundle->traits.View(),
        shader::MaterialShaderBundleId(preview.bundle->shaderSetId), false, plans));
    CHECK(plans.Size() == 1 + ui::UiMaterialPixelPermutationCount);
    for (const shader::ShaderLibraryCombination& plan : plans) {
        CHECK(plan.type->nameHash == ui::UiMaterialVertexType.hash ||
              plan.type->nameHash == ui::UiMaterialPixelType.hash);
    }

    MaterialNodePreview again(allocator);
    REQUIRE(scene.Build(SampleNodeId, again));
    REQUIRE(again.IsReady());
    CHECK(again.bundle->shaderSetId == preview.bundle->shaderSetId);
}

// 파라미터 노드: 표에 그 파라미터와 기본값이 있다. 기본값만 바꾸면 셰이더 집합은 그대로다.
TEST(MaterialNodePreviewBuild_KeepsParameterDefaults) {
    NodePreviewScene scene;
    REQUIRE(scene.ready && scene.Prepare());
    Allocator& allocator = scene.scene.env.allocator;
    MaterialNodePreview first(allocator);
    REQUIRE(scene.Build(ParameterNodeId, first));
    REQUIRE(first.IsReady());
    CHECK(first.components == 1);
    REQUIRE(first.parameters.Size() == 1);
    CHECK(first.artifacts[0].textures.IsEmpty());

    REQUIRE(scene.EditGraph([&](Material& value) noexcept {
        const material::ScalarParameterProperties next = scene.scene.Gloss(OtherDefault);
        for (nodegraph::GraphNode& node : value.graph.graphs[0].nodes) {
            if (node.id == ParameterNodeId) {
                node.properties.bytes.Clear();
                return scene.scene.Save(next, node.properties.bytes);
            }
        }

        return false;
    }));
    REQUIRE(scene.Prepare());
    MaterialNodePreview second(allocator);
    REQUIRE(scene.Build(ParameterNodeId, second));
    REQUIRE(second.IsReady());
    CHECK(second.bundle->shaderSetId == first.bundle->shaderSetId);
    REQUIRE(second.parameters.Size() == 1);
    CHECK(first.parameters[0].defaults[0] == GlossDefault);
    CHECK(second.parameters[0].defaults[0] == OtherDefault);
}

// 저장하기 전이라 참조 필드가 비어 있어도 그린다(표는 그래프에서 모은다).
TEST(MaterialNodePreviewBuild_IgnoresStaleReferenceFields) {
    NodePreviewScene scene;
    REQUIRE(scene.ready);
    ObjectRegistry& registry = *scene.scene.env.source;
    REQUIRE(scene.EditGraph([&](Material& value) noexcept {
        return registry
            .ClearReferences(registry.OwnerAccess(), scene.scene.material, value.referencedTextures)
            .IsOk();
    }));
    REQUIRE(scene.Prepare());
    CHECK(!(scene.prepared.MissingReference() == AssetId{}));
    MaterialNodePreview preview(scene.scene.env.allocator);
    REQUIRE(scene.Build(SampleNodeId, preview));
    CHECK(preview.IsReady());
}

// 틀린 노드는 까닭을 남기고, 그래프의 다른 노드는 그대로 그린다. 없는 노드는 오류다.
TEST(MaterialNodePreviewBuild_ReportsProblems) {
    NodePreviewScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditGraph([&](Material& value) noexcept {
        // 텍스처를 고르지 않은 표본이다.
        const material::TextureSampleProperties empty(scene.scene.env.source->ObjectAllocator());
        return scene.scene.AddNode(value.graph, PreviewBrokenNodeId, "Material.TextureSample",
                                   &empty);
    }));
    REQUIRE(scene.Prepare());
    Allocator& allocator = scene.scene.env.allocator;
    MaterialNodePreview preview(allocator);
    REQUIRE(scene.Build(PreviewBrokenNodeId, preview));
    CHECK(!preview.IsReady());
    CHECK(!preview.problem.IsEmpty());
    CHECK(preview.artifacts.IsEmpty());

    REQUIRE(scene.Build(SampleNodeId, preview));
    CHECK(preview.IsReady() && preview.problem.IsEmpty());

    CHECK(scene.Build(PreviewUnknownNodeId, preview).Error() == ErrorCode::InvalidArgument);
    CHECK(!preview.IsReady());
    CHECK(scene.Build(Guid{}, preview).Error() == ErrorCode::InvalidArgument);
}

// 그래프의 다른 곳에서 같은 이름의 custom primitive data 파라미터 둘이 어긋나도 그림은 나온다.
// 표에는 번역이 읽은 파라미터만 있다.
TEST(MaterialNodePreviewBuild_IgnoresUnusedPrimitiveData) {
    constexpr Guid FirstNode{0x11, 0x52};
    constexpr Guid SecondNode{0x11, 0x53};
    constexpr Guid FirstParameter{0x67, 0x52};
    constexpr Guid SecondParameter{0x67, 0x53};
    NodePreviewScene scene;
    REQUIRE(scene.ready);
    REQUIRE(scene.EditGraph([&](Material& value) noexcept {
        material::ScalarParameterProperties first =
            scene.scene.Parameter("Wear", FirstParameter, GlossDefault);
        first.useCustomPrimitiveData = true;
        first.primitiveDataIndex = 1;
        material::ScalarParameterProperties second =
            scene.scene.Parameter("Wear", SecondParameter, OtherDefault);
        second.useCustomPrimitiveData = true;
        second.primitiveDataIndex = 2;
        return scene.scene.AddNode(value.graph, FirstNode, "Material.ScalarParameter", &first) &&
               scene.scene.AddNode(value.graph, SecondNode, "Material.ScalarParameter", &second);
    }));
    REQUIRE(scene.Prepare());
    MaterialNodePreview preview(scene.scene.env.allocator);
    REQUIRE(scene.Build(ParameterNodeId, preview));
    CHECK(preview.IsReady() && preview.problem.IsEmpty());
    CHECK(preview.parameters.Size() == 1);
}

// UI 렌더러가 그리지 못하는 값을 읽는 노드는 셰이더를 만들지 않고 그 까닭을 남긴다.
TEST(MaterialNodePreviewBuild_ExplainsUiLimits) {
    constexpr uint64 SkyIdValue = 0x9f0;
    constexpr uint64 CollectionIdValue = 0x9f1;
    constexpr Guid DirectionNode{0x11, 0x54};
    constexpr Guid SkyNode{0x11, 0x55};
    constexpr Guid CollectionNode{0x11, 0x56};
    constexpr Guid FogParameter{0x73, 1};
    NodePreviewScene scene;
    REQUIRE(scene.ready);
    ProcessorScene& cook = scene.scene;
    const ObjectHandle sky = cook.MakeAsset<TextureCube>(SkyIdValue, 2);
    const ObjectHandle collection = cook.MakeAsset<ParameterCollection>(CollectionIdValue, 3);
    REQUIRE(!sky.IsNull() && !collection.IsNull());
    REQUIRE(asset_test::WithBorrow<ParameterCollection>(
        *cook.env.source, collection, [&](ParameterCollection& value) noexcept {
            material::ScalarCollectionParameter fog;
            fog.id = FogParameter;
            return value.scalars.TryPushBack(fog).IsOk();
        }));
    REQUIRE(scene.EditGraph([&](Material& value) noexcept {
        const material::Constant3Properties direction;
        material::TextureSampleProperties sample(cook.env.source->ObjectAllocator());
        sample.texture.assetId = asset_test::FixedId(SkyIdValue);
        material::ParameterCollectionValueProperties fog;
        fog.collection.assetId = asset_test::FixedId(CollectionIdValue);
        fog.parameterId = FogParameter;
        return cook.AddNode(value.graph, DirectionNode, "Material.Constant3", &direction) &&
               cook.AddNode(value.graph, SkyNode, "Material.TextureSample", &sample) &&
               cook.Connect(value.graph, DirectionNode, "Result", SkyNode, "Coordinates") &&
               cook.AddNode(value.graph, CollectionNode, "Material.ParameterCollectionValue", &fog);
    }));
    REQUIRE(scene.Prepare());
    MaterialNodePreview preview(cook.env.allocator);
    REQUIRE(scene.Build(SkyNode, preview));
    CHECK(!preview.IsReady() && preview.artifacts.IsEmpty());
    CHECK(preview.problem.View() == "Only 2D textures can be previewed on a node");
    REQUIRE(scene.Build(CollectionNode, preview));
    CHECK(!preview.IsReady());
    CHECK(preview.problem.View() == "A node that uses a parameter collection cannot be previewed");
    REQUIRE(scene.Build(SampleNodeId, preview));
    CHECK(preview.IsReady());
}

} // namespace rocks::material_cook_test
