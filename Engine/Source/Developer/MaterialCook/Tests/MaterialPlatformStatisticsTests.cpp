#include "MaterialCookProcessorTestSupport.h"

#include <Base/InitializerList.h>
#include <MaterialCook/MaterialCookTarget.h>
#include <MaterialCook/MaterialPlatformStatistics.h>
#include <MaterialCook/MaterialTranslationPrepared.h>
#include <MaterialCook/MaterialUsageDerivation.h>
#include <MaterialSchema/VertexInputUsage.h>

// (셰이더 형식, 품질)마다 번역해 자원 수와 셰이더 묶음을 얻는 시험이다(Docs/Design/MaterialEditor
// 14.5절 MED95·MED97).
namespace rocks::material_cook_test {

namespace {

constexpr Guid StatisticsSwitchNodeId{0x11, 0x60};
constexpr Guid StatisticsConstantNodeId{0x11, 0x61};
constexpr Guid StatisticsBrokenNodeId{0x11, 0x62};
// 색, 노멀, 거칠기의 DBuffer다.
constexpr uint32 AllDecalBuffers = 3;

struct PlatformStatisticsScene {
    PlatformStatisticsScene() noexcept
        : catalog(scene.env.allocator, *scene.env.source->Names()), prepared(scene.env.allocator) {
        ready = scene.ready && catalog.Initialize().IsOk();
    }

    template <typename Edit>
    bool EditMaterial(Edit&& edit) noexcept {
        return asset_test::WithBorrow<Material>(
            *scene.env.source, scene.material,
            [&](Material& value) noexcept { return edit(value); });
    }

    Result<void> Build(material::MaterialQualityLevel quality,
                       MaterialPlatformStatistics& out) noexcept {
        const MaterialCookGatherContext gather{scene.env.source.Get(),
                                               scene.env.source->OwnerAccess(), &scene.opener,
                                               &catalog.Nodes()};
        if (auto ready = prepared.Prepare(gather, catalog, scene.material); !ready) {
            return ready;
        }

        const shader::VertexInputTypeId inputs[] = {
            shader::ShaderTypeNameHash(material::StaticMeshVertexInputName)};
        return BuildMaterialPlatformStatistics(
            scene.env.allocator,
            {.names = *scene.env.source->Names(),
             .catalog = catalog,
             .prepared = prepared,
             .formatId = "TEST_PC",
             .target = MakeMaterialTranslationTarget(quality, scene.formats[0]),
             .vertexInputTypes = inputs},
            out);
    }

    ProcessorScene scene;
    MaterialCookCatalog catalog;
    MaterialTranslationPrepared prepared;
    bool ready = false;
};

} // namespace

// 자원 수와 묶음: 텍스처 하나와 파라미터 하나를 쓰는 머티리얼이다. 데칼을 받으면 DBuffer 읽기도
// 조회다.
TEST(MaterialPlatformStatistics_CountsResources) {
    PlatformStatisticsScene test;
    REQUIRE(test.ready);
    MaterialPlatformStatistics statistics(test.scene.env.allocator);
    REQUIRE(test.Build(material::MaterialQualityLevel::None, statistics));
    REQUIRE(statistics.IsReady());
    CHECK(statistics.errors.items.IsEmpty());
    CHECK(statistics.samplers == 1);
    CHECK(statistics.maxSamplers ==
          MakeMaterialTranslationTarget(material::MaterialQualityLevel::None, test.scene.formats[0])
              .maxSamplers);
    CHECK(statistics.use.pixel.textureLookups == 1 + AllDecalBuffers);
    CHECK(statistics.use.vertex.textureLookups == 0);
    CHECK(statistics.texCoordInterpolants == 2 && statistics.customInterpolants == 0);
    CHECK(statistics.constantOutputs == 1 && statistics.constantParameters == 1);
    CHECK(statistics.constantOperations >= statistics.constantParameters);
    CHECK(!statistics.source.IsEmpty());
    CHECK(statistics.bundle->source.View() == statistics.source.View());
    CHECK(statistics.bundle->formatId.View() == "TEST_PC");
    CHECK(statistics.bundle->vertexInputTypes.Size() == 1);
    CHECK(statistics.bundle->asset == asset_test::FixedId(MaterialIdValue));

    REQUIRE(test.EditMaterial([](Material& value) noexcept {
        value.traits.decalResponse = material::DecalResponse::None;
        return true;
    }));
    REQUIRE(test.Build(material::MaterialQualityLevel::None, statistics));
    CHECK(statistics.IsReady() && statistics.use.pixel.textureLookups == 1);
}

// 품질을 읽는 머티리얼은 품질마다 다른 셰이더이고, 읽지 않으면 같은 셰이더 집합이다.
TEST(MaterialPlatformStatistics_FollowsTheQuality) {
    PlatformStatisticsScene test;
    REQUIRE(test.ready);
    Allocator& allocator = test.scene.env.allocator;
    MaterialPlatformStatistics low(allocator);
    MaterialPlatformStatistics high(allocator);
    REQUIRE(test.Build(material::MaterialQualityLevel::Low, low));
    REQUIRE(test.Build(material::MaterialQualityLevel::High, high));
    REQUIRE(low.IsReady() && high.IsReady());
    CHECK(low.bundle->shaderSetId == high.bundle->shaderSetId);

    // Low만 상수를, 나머지는 Gloss를 쓴다.
    REQUIRE(test.EditMaterial([&](Material& value) noexcept {
        material::ConstantProperties constant;
        constant.r = 2.0f;
        auto result = test.scene.env.source->Names()->TryIntern("Result");
        if (!result ||
            !test.scene.AddNode<material::ConstantProperties>(value.graph, StatisticsSwitchNodeId,
                                                              "Material.QualitySwitch", nullptr) ||
            !test.scene.AddNode(value.graph, StatisticsConstantNodeId, "Material.Constant",
                                &constant) ||
            !test.scene.Connect(value.graph, ParameterNodeId, "Result", StatisticsSwitchNodeId,
                                "Default") ||
            !test.scene.Connect(value.graph, StatisticsConstantNodeId, "Result",
                                StatisticsSwitchNodeId, "Low")) {
            return false;
        }

        nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
        edge.fromNode = StatisticsSwitchNodeId;
        edge.fromPin = result.Value();
        return true;
    }));
    REQUIRE(test.Build(material::MaterialQualityLevel::Low, low));
    REQUIRE(test.Build(material::MaterialQualityLevel::High, high));
    REQUIRE(low.IsReady() && high.IsReady());
    CHECK(!(low.bundle->shaderSetId == high.bundle->shaderSetId));
    CHECK(low.constantParameters == 0 && high.constantParameters == 1);
}

// 그래프의 잘못은 오류 진단이고 앞 결과는 남지 않는다.
TEST(MaterialPlatformStatistics_ReportsGraphErrors) {
    PlatformStatisticsScene test;
    REQUIRE(test.ready);
    MaterialPlatformStatistics statistics(test.scene.env.allocator);
    REQUIRE(test.Build(material::MaterialQualityLevel::None, statistics));
    REQUIRE(statistics.IsReady());
    REQUIRE(test.EditMaterial([&](Material& value) noexcept {
        // 텍스처를 고르지 않은 표본이다.
        const material::TextureSampleProperties empty(test.scene.env.source->ObjectAllocator());
        nodegraph::GraphEdge& edge = value.graph.graphs[0].edges[0];
        edge.fromNode = StatisticsBrokenNodeId;
        edge.fromPin = test.scene.env.source->Names()->TryIntern("R").Value();
        return test.scene.AddNode(value.graph, StatisticsBrokenNodeId, "Material.TextureSample",
                                  &empty);
    }));
    REQUIRE(test.Build(material::MaterialQualityLevel::None, statistics));
    CHECK(!statistics.IsReady());
    REQUIRE(!statistics.errors.items.IsEmpty());
    CHECK(statistics.errors.items[0].severity == nodegraph::GraphDiagnosticSeverity::Error);
    CHECK(statistics.errors.items[0].node == StatisticsBrokenNodeId);
    CHECK(statistics.source.IsEmpty() && statistics.samplers == 0);
    CHECK(statistics.use == material::MaterialResourceUse{});
}

// 스킨이나 입자 입력이 있으면 StaticMesh를 한 번만 더한다. Polyte를 켠 대상에서는 StaticMesh가 있을
// 때만 Polyte도 더한다.
TEST(MaterialPlatformStatistics_SkinnedMaterialsAlsoUseStaticMesh) {
    SystemAllocator allocator;
    const shader::VertexInputTypeId fixed =
        shader::ShaderTypeNameHash(material::StaticMeshVertexInputName);
    const shader::VertexInputTypeId skinned =
        shader::ShaderTypeNameHash(material::SkinnedMeshVertexInputName);
    Array<shader::VertexInputTypeId> inputs(allocator);
    REQUIRE(AddImpliedVertexInputs(inputs, true));
    CHECK(inputs.IsEmpty());
    REQUIRE(AddVertexInputOnce(inputs, skinned));
    REQUIRE(AddVertexInputOnce(inputs, skinned));
    CHECK(inputs.Size() == 1);
    REQUIRE(AddImpliedVertexInputs(inputs, false));
    REQUIRE(AddImpliedVertexInputs(inputs, false));
    CHECK(inputs.Size() == 2 && inputs[0] == skinned && inputs[1] == fixed);
    REQUIRE(AddImpliedVertexInputs(inputs, true));
    REQUIRE(AddImpliedVertexInputs(inputs, true));
    CHECK(inputs.Size() == 3 &&
          inputs[2] == shader::ShaderTypeNameHash(material::PolyteVertexInputName));

    inputs.Clear();
    REQUIRE(AddVertexInputOnce(inputs,
                               shader::ShaderTypeNameHash(material::PlumeSpriteVertexInputName)));
    REQUIRE(AddImpliedVertexInputs(inputs, false));
    CHECK(inputs.Size() == 2 && inputs[1] == fixed);

    inputs.Clear();
    REQUIRE(AddVertexInputOnce(inputs,
                               shader::ShaderTypeNameHash(material::SplineMeshVertexInputName)));
    REQUIRE(AddImpliedVertexInputs(inputs, false));
    CHECK(inputs.Size() == 2 && inputs[1] == fixed);

    // 직접 선언한 Polyte도 끈 대상에서는 빠진다.
    inputs.Clear();
    REQUIRE(
        AddVertexInputOnce(inputs, shader::ShaderTypeNameHash(material::PolyteVertexInputName)));
    REQUIRE(AddImpliedVertexInputs(inputs, true));
    CHECK(inputs.Size() == 1);
    REQUIRE(AddImpliedVertexInputs(inputs, false));
    CHECK(inputs.IsEmpty());
}

} // namespace rocks::material_cook_test
