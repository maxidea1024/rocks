#include "ExchangeMaterialGraphTestSupport.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/InitializerList.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <MaterialSchema/MaterialNodeLibrary.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/ConstantProperties.h>
#include <NodeGraph/GraphDiagnostic.h>
#include <ObjectSerialization/StructRecord.h>
#include <Platform/Memory.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerCoordsProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSampleProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSwitchProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 지형 머티리얼 노드의 교환 시험이다(Docs/Design/UnrealExchange 8.7절 15번, Docs/Design/Terrain
// 14.6.3절): 노드 8개의 속성과 연결, 같은 이름의 layer 둘, 구멍 layer 이름, 버린 칸의 경고, 입력
// 수가 다른 덤프, 다시 번역한 결과, 모듈이 없을 때.
namespace rocks::exchange_terrain_material_test {

using namespace rocks::exchange_material_test;

namespace {

constexpr StringView LayerPinPrefix = "L_";
constexpr StringView HeightPinPrefix = "H_";
constexpr StringView GrassPinPrefix = "G_";
constexpr StringView PhysicalMaterialPinPrefix = "M_";
constexpr StringView RockMaterialPath = "/Game/Physics/PM_Rock.PM_Rock";
constexpr AssetId RockMaterialId{Guid{0x504dull, 1}};
constexpr AssetId MossGrassId{Guid{0x4754ull, 1}};

// data.nodes 번호다.
constexpr uint64 BlendIndex = 3;
constexpr uint64 PhysicalMaterialIndex = 10;
constexpr usize TerrainNodeCount = 8;

// Blend의 layer 배열과 입력이다. 이름이 같은 Rock 둘(둘째는 height도 있다)과 구멍 layer다.
constexpr StringView BlendLayers =
    R"([{"LayerName": "Rock", "BlendType": "LB_WeightBlend", "PreviewWeight": 0.5,)"
    R"( "ConstLayerInput": {"X": 1, "Y": 2, "Z": 3}, "ConstHeightInput": 0},)"
    R"( {"LayerName": "Rock", "BlendType": "LB_HeightBlend", "PreviewWeight": 0,)"
    R"( "ConstLayerInput": {"X": 0, "Y": 0, "Z": 0}, "ConstHeightInput": 0.25},)"
    R"( {"LayerName": "__LANDSCAPE_VISIBILITY__", "BlendType": "LB_AlphaBlend",)"
    R"( "PreviewWeight": 0, "ConstLayerInput": {"X": 0, "Y": 0, "Z": 0}, "ConstHeightInput": 0}])";
constexpr StringView BlendInputs =
    R"([{"name": "Layer Rock", "from": {"node": "A", "output": 0}, "mask": null},)"
    R"( {"name": "Layer Rock", "from": {"node": "B", "output": 0}, "mask": null},)"
    R"( {"name": "Height Rock", "from": {"node": "C", "output": 0}, "mask": null},)"
    R"( {"name": "Layer __LANDSCAPE_VISIBILITY__", "from": null, "mask": null}])";
constexpr StringView NodesHead =
    R"([{"name": "A", "class": "MaterialExpressionConstant", "position": [0, 0], "inputs": [],)"
    R"( "outputs": [{"name": "", "mask": null}], "properties": {"R": 0.25}},)"
    R"( {"name": "B", "class": "MaterialExpressionConstant", "position": [0, 100], "inputs": [],)"
    R"( "outputs": [{"name": "", "mask": null}], "properties": {"R": 0.5}},)"
    R"( {"name": "C", "class": "MaterialExpressionConstant", "position": [0, 200], "inputs": [],)"
    R"( "outputs": [{"name": "", "mask": null}], "properties": {"R": 0.75}},)"
    R"( {"name": "Blend", "class": "MaterialExpressionLandscapeLayerBlend", "position": [200, 0],)"
    R"( "outputs": [{"name": "", "mask": null}], "properties": {"Layers": )";
constexpr StringView NodesTail =
    R"(}, {"name": "Weight", "class": "MaterialExpressionLandscapeLayerWeight",)"
    R"( "position": [400, 0], "inputs": [{"name": "Base", "from": null, "mask": null},)"
    R"( {"name": "Layer", "from": {"node": "Blend", "output": 0}, "mask": null}],)"
    R"( "outputs": [{"name": "", "mask": null}], "properties": {"ParameterName": "Snow",)"
    R"( "PreviewWeight": 0.5, "ConstBase": {"X": 0.1, "Y": 0.2, "Z": 0.3}}},)"
    R"( {"name": "Switch", "class": "MaterialExpressionLandscapeLayerSwitch",)"
    R"( "position": [600, 0], "inputs": [{"name": "LayerUsed", "from": {"node": "Weight",)"
    R"( "output": 0}, "mask": null}, {"name": "LayerNotUsed", "from": {"node": "A",)"
    R"( "output": 0}, "mask": null}], "outputs": [{"name": "", "mask": null}],)"
    R"( "properties": {"ParameterName": "Rock", "PreviewUsed": false}},)"
    R"( {"name": "Sample", "class": "MaterialExpressionLandscapeLayerSample",)"
    R"( "position": [400, 200], "inputs": [], "outputs": [{"name": "", "mask": null}],)"
    R"( "properties": {"ParameterName": "__landscape_visibility__", "PreviewWeight": 1}},)"
    R"( {"name": "Mask", "class": "MaterialExpressionLandscapeVisibilityMask",)"
    R"( "position": [400, 300], "inputs": [], "outputs": [{"name": "", "mask": null}],)"
    R"( "properties": {}},)"
    R"( {"name": "Coords", "class": "MaterialExpressionLandscapeLayerCoords",)"
    R"( "position": [400, 400], "inputs": [], "outputs": [{"name": "", "mask": null}],)"
    R"( "properties": {"MappingType": "TCMT_XZ", "CustomUVType": "LCCT_WeightMapUV",)"
    R"( "MappingScale": 4, "MappingRotation": 90, "MappingPanU": 0.5, "MappingPanV": 0.25}},)"
    R"( {"name": "Grass", "class": "MaterialExpressionLandscapeGrassOutput",)"
    R"( "position": [600, 200], "inputs": [{"name": "Moss", "from": {"node": "Sample",)"
    R"( "output": 0}, "mask": null}, {"name": "Fern", "from": {"node": "A", "output": 0},)"
    R"( "mask": null}], "outputs": [], "properties": {"GrassTypes": [{"Name": "Moss",)"
    R"( "GrassType": {"objectPath": "/Game/Grass/GT_Moss.GT_Moss"}}, {"Name": "Fern",)"
    R"( "GrassType": null}]}},)"
    R"( {"name": "Physical", "class": "MaterialExpressionLandscapePhysicalMaterialOutput",)"
    R"( "position": [600, 300], "inputs": [{"name": "PM_Rock", "from": {"node": "Sample",)"
    R"( "output": 0}, "mask": null}, {"name": "PM_Lost", "from": {"node": "C", "output": 0},)"
    R"( "mask": null}], "outputs": [], "properties": {"Inputs": [{"PhysicalMaterial":)"
    R"( {"objectPath": "/Game/Physics/PM_Rock.PM_Rock"}}, {"PhysicalMaterial":)"
    R"( {"objectPath": "/Game/Physics/PM_Lost.PM_Lost"}}]}}])";
constexpr StringView TerrainOutputs =
    R"([{"name": "Metallic", "from": {"node": "Switch", "output": 0}, "mask": null,)"
    R"( "constant": null}, {"name": "OpacityMask", "from": {"node": "Mask", "output": 0},)"
    R"( "mask": null, "constant": null}])";

// 지형 노드와 그 속성 타입을 더한 그래프 환경과 교환 에셋이다.
struct TerrainExchangeScene {
    explicit TerrainExchangeScene(Allocator& allocator, bool terrain = true) noexcept
        : allocator(allocator), env(allocator), library(allocator), bundle(allocator),
          references(allocator) {
        ready = env.ready && (!terrain || AddTerrainNodes()) &&
                OpenFixture(allocator, "Golden.rxbundle", bundle);
        String path(allocator);
        ready = ready && path.TryAssign(RockMaterialPath) &&
                references.Insert(Move(path), RockMaterialId);
        String grass(allocator);
        ready = ready && grass.TryAssign("/Game/Grass/GT_Moss.GT_Moss") &&
                references.Insert(Move(grass), MossGrassId);
    }

    bool AddTerrainNodes() noexcept {
        auto registered = material::RegisterMaterialNodes(TerrainMaterialNodes(), library);
        if (!registered || !RegisterTerrainMaterialTypes(env.modules)) {
            return false;
        }

        registration = Move(registered.Value());
        auto current = library.Current();
        if (!current) {
            return false;
        }

        nodes = Move(current.Value());
        for (const material::MaterialNodeGroup& group : nodes->RegisteredGroups()) {
            if (!env.nodes.RegisterGroups(env.registry, env.schema, group.definitions, {}) ||
                !env.nodes.RegisterGroups(env.registry, env.functionSchema, group.definitions,
                                          {})) {
                return false;
            }
        }

        return true;
    }

    // 지형 노드 8개를 쓰는 머티리얼을 번역한다.
    void Translate(Attempt& out, StringView layers = BlendLayers,
                   StringView inputs = BlendInputs) noexcept {
        StringBuilder<> text(allocator);
        text << NodesHead << layers << R"(}, "inputs": )" << inputs << NodesTail;
        const JsonEdit edits[] = {{"data.nodes", text.View()}, {"data.outputs", TerrainOutputs}};
        const uint32 golden = FindAsset(bundle, GoldenMaterialPath);
        if (!text.Status() || golden >= bundle.Assets().Size()) {
            return;
        }

        RunWith(env, allocator, bundle.Assets()[golden], edits, out, &references, false, false);
    }

    const nodegraph::GraphNode* Find(const Attempt& attempt, StringView type) noexcept {
        return FindType(env, attempt, type);
    }

    // type 노드의 속성을 읽는다.
    template <class T>
    bool Load(const Attempt& attempt, StringView type, T& out) noexcept {
        const nodegraph::GraphNode* node = Find(attempt, type);
        auto lease = env.types.AcquireValueType(GeneratedType<T>::Id(), TypeKind::Struct);
        return node != nullptr && lease &&
               LoadStructRecord(allocator, env.objects, env.access, node->properties.bytes.View(),
                                lease.Value(), &out);
    }

    // from의 Result가 to의 "<prefix><id>" 핀에 이어졌는가.
    bool Linked(const Attempt& attempt, const nodegraph::GraphNode* from,
                const nodegraph::GraphNode* to, StringView prefix, Guid id) noexcept {
        auto key = material::MaterialGuidPinKey(env.names, prefix, id);
        auto text = key ? env.names.Acquire(key.Value()) : Result<NameLease>::Failure(key.Error());
        return text && HasEdge(env, attempt, from, "Result", to, text.Value().View());
    }

    // 값이 value인 Constant 노드다(노드는 id 순이라 덤프의 순서로는 고를 수 없다).
    const nodegraph::GraphNode* FindConstant(const Attempt& attempt, float value) noexcept {
        auto name = env.names.TryFind("Material.Constant");
        auto lease = env.types.AcquireValueType(GeneratedType<material::ConstantProperties>::Id(),
                                                TypeKind::Struct);
        for (const nodegraph::GraphNode& node : Main(attempt).nodes) {
            material::ConstantProperties properties;
            if (name && lease && node.type == name.Value() &&
                LoadStructRecord(allocator, env.objects, env.access, node.properties.bytes.View(),
                                 lease.Value(), &properties) &&
                properties.r == value) {
                return &node;
            }
        }

        return nullptr;
    }

    bool NameIs(Name name, StringView text) noexcept {
        auto found = env.names.TryFind(text);
        return found && found.Value() == name;
    }

    Allocator& allocator;
    GraphEnv env;
    material::MaterialNodeLibrary library;
    material::MaterialNodeRegistration registration;
    SharedPtr<const material::MaterialNodeSnapshot> nodes;
    ExchangeBundle bundle;
    OrderedMap<String, AssetId> references;
    bool ready = false;
};

bool SameGraph(const nodegraph::Graph& left, const nodegraph::Graph& right) noexcept {
    if (left.nodes.Size() != right.nodes.Size() || left.edges.Size() != right.edges.Size()) {
        return false;
    }

    for (usize index = 0; index < left.nodes.Size(); ++index) {
        const Span<const uint8> a = left.nodes[index].properties.bytes.View();
        const Span<const uint8> b = right.nodes[index].properties.bytes.View();
        if (!(left.nodes[index].id == right.nodes[index].id) || a.Size() != b.Size() ||
            !platform::MemoryEquals(a.Data(), b.Data(), a.Size())) {
            return false;
        }
    }

    for (usize index = 0; index < left.edges.Size(); ++index) {
        const nodegraph::GraphEdge& a = left.edges[index];
        const nodegraph::GraphEdge& b = right.edges[index];
        if (!(a.fromNode == b.fromNode) || a.fromPin != b.fromPin || !(a.toNode == b.toNode) ||
            a.toPin != b.toPin) {
            return false;
        }
    }

    return true;
}

} // namespace

// 노드 8개의 속성과 연결이 옮겨진다.
TEST(UnrealExchange_TerrainMaterialNodes) {
    SystemAllocator allocator;
    {
        TerrainExchangeScene scene(allocator);
        REQUIRE(scene.ready);
        Attempt attempt(allocator);
        scene.Translate(attempt);
        REQUIRE(attempt.prepared && attempt.error == ErrorCode::None);
        CHECK(SchemaClean(scene.env, allocator, attempt));
        const nodegraph::GraphNode* a = scene.FindConstant(attempt, 0.25f);
        const nodegraph::GraphNode* b = scene.FindConstant(attempt, 0.5f);
        const nodegraph::GraphNode* c = scene.FindConstant(attempt, 0.75f);
        REQUIRE(a != nullptr && b != nullptr && c != nullptr);
        const nodegraph::GraphNode* blend = scene.Find(attempt, TerrainLayerBlendNodeType);
        const nodegraph::GraphNode* weight = scene.Find(attempt, TerrainLayerWeightNodeType);
        const nodegraph::GraphNode* select = scene.Find(attempt, TerrainLayerSwitchNodeType);
        const nodegraph::GraphNode* sample = scene.Find(attempt, TerrainLayerSampleNodeType);
        const nodegraph::GraphNode* mask = scene.Find(attempt, TerrainVisibilityMaskNodeType);

        TerrainLayerBlendProperties layers(allocator);
        REQUIRE(scene.Load(attempt, TerrainLayerBlendNodeType, layers));
        REQUIRE(layers.layers.Size() == 3);
        CHECK(scene.NameIs(layers.layers[0].layerName, "Rock"));
        CHECK(layers.layers[0].blendType == TerrainLayerBlendType::WeightBlend);
        CHECK(layers.layers[0].previewWeight == 0.5f);
        CHECK(layers.layers[0].constLayerInput.x == 1.0f &&
              layers.layers[0].constLayerInput.y == 2.0f &&
              layers.layers[0].constLayerInput.z == 3.0f);
        CHECK(scene.NameIs(layers.layers[1].layerName, "Rock"));
        CHECK(layers.layers[1].blendType == TerrainLayerBlendType::HeightBlend);
        CHECK(layers.layers[1].constHeightInput == 0.25f);
        CHECK(scene.NameIs(layers.layers[2].layerName, EngineTerrainHoleLayerName));
        CHECK(layers.layers[2].blendType == TerrainLayerBlendType::AlphaBlend);
        CHECK(!(layers.layers[0].id == layers.layers[1].id));

        // 이름이 같은 layer 둘의 연결이 섞이지 않는다.
        CHECK(scene.Linked(attempt, a, blend, LayerPinPrefix, layers.layers[0].id));
        CHECK(scene.Linked(attempt, b, blend, LayerPinPrefix, layers.layers[1].id));
        CHECK(scene.Linked(attempt, c, blend, HeightPinPrefix, layers.layers[1].id));

        TerrainLayerWeightProperties weightValues;
        REQUIRE(scene.Load(attempt, TerrainLayerWeightNodeType, weightValues));
        CHECK(scene.NameIs(weightValues.parameterName, "Snow"));
        CHECK(weightValues.previewWeight == 0.5f && weightValues.constBase.y == 0.2f);
        CHECK(HasEdge(scene.env, attempt, blend, "Result", weight, "Layer"));
        CHECK(!HasEdgeInto(scene.env, attempt, weight, "Base"));

        TerrainLayerSwitchProperties switchValues;
        REQUIRE(scene.Load(attempt, TerrainLayerSwitchNodeType, switchValues));
        CHECK(scene.NameIs(switchValues.parameterName, "Rock") && !switchValues.previewUsed);
        CHECK(HasEdge(scene.env, attempt, weight, "Result", select, "LayerUsed"));
        CHECK(HasEdge(scene.env, attempt, a, "Result", select, "LayerNotUsed"));

        TerrainLayerSampleProperties sampleValues;
        REQUIRE(scene.Load(attempt, TerrainLayerSampleNodeType, sampleValues));
        CHECK(scene.NameIs(sampleValues.parameterName, EngineTerrainHoleLayerName));
        CHECK(sampleValues.previewWeight == 1.0f);

        TerrainLayerCoordsProperties coords;
        REQUIRE(scene.Load(attempt, TerrainLayerCoordsNodeType, coords));
        CHECK(coords.mappingType == TerrainCoordMappingType::XZ);
        CHECK(coords.customUvType == TerrainCustomUvType::WeightmapUv);
        CHECK(coords.mappingScale == 4.0f && coords.mappingRotation == 90.0f);
        CHECK(coords.mappingPanU == 0.5f && coords.mappingPanV == 0.25f);

        TerrainGrassOutputProperties grass(allocator);
        REQUIRE(scene.Load(attempt, TerrainGrassOutputNodeType, grass));
        REQUIRE(grass.grassTypes.Size() == 2);
        CHECK(scene.NameIs(grass.grassTypes[0].name, "Moss"));
        CHECK(scene.NameIs(grass.grassTypes[1].name, "Fern"));
        CHECK(grass.grassTypes[0].grassType.assetId == MossGrassId);
        CHECK(grass.grassTypes[1].grassType.assetId == AssetId{});
        const nodegraph::GraphNode* grassNode = scene.Find(attempt, TerrainGrassOutputNodeType);
        CHECK(scene.Linked(attempt, sample, grassNode, GrassPinPrefix, grass.grassTypes[0].id));
        CHECK(scene.Linked(attempt, a, grassNode, GrassPinPrefix, grass.grassTypes[1].id));

        TerrainPhysicalMaterialOutputProperties physical(allocator);
        REQUIRE(scene.Load(attempt, TerrainPhysicalMaterialOutputNodeType, physical));
        REQUIRE(physical.inputs.Size() == 2);
        CHECK(physical.inputs[0].physicalMaterial.assetId == RockMaterialId);
        CHECK(physical.inputs[1].physicalMaterial.assetId == AssetId{});
        const nodegraph::GraphNode* output =
            scene.Find(attempt, TerrainPhysicalMaterialOutputNodeType);
        CHECK(scene.Linked(attempt, sample, output, PhysicalMaterialPinPrefix,
                           physical.inputs[0].id));
        CHECK(scene.Linked(attempt, c, output, PhysicalMaterialPinPrefix, physical.inputs[1].id));
        CHECK(HasEdge(scene.env, attempt, mask, "Result", scene.Find(attempt, "Material.Output"),
                      "OpacityMask"));

        // 버린 칸은 이번 임포트에 없는 물리 재질뿐이다. null인 칸은 경고하지 않는다.
        REQUIRE(attempt.warnings.Size() == 1);
        CHECK(CountWarningKey(attempt, AssetDiagnosticCode::UnsupportedSetting,
                              "PhysicalMaterial") == 1);
        CHECK(attempt.warnings[0].detail == PhysicalMaterialIndex);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 옮긴 그래프는 번역기가 오류 없이 번역한다. 빈 물리 재질은 번역 오류라서 두 재질을 다 등록한다.
TEST(UnrealExchange_TerrainMaterialCompiles) {
    SystemAllocator allocator;
    {
        TerrainExchangeScene scene(allocator);
        REQUIRE(scene.ready);
        String path(allocator);
        REQUIRE(path.TryAssign("/Game/Physics/PM_Lost.PM_Lost"));
        REQUIRE(scene.references.Insert(Move(path), AssetId{Guid{0x504dull, 2}}));
        Attempt attempt(allocator);
        scene.Translate(attempt);
        REQUIRE(attempt.error == ErrorCode::None);
        material::MaterialTranslationInput input{attempt.document, scene.env.nodes, scene.env.names,
                                                 attempt.traits, Guid{}};
        input.nodes = scene.nodes.Get();
        material::MaterialTranslation translation(allocator);
        REQUIRE(material::TranslateMaterial(allocator, input, translation));
        usize errors = 0;
        for (const nodegraph::GraphDiagnostic& item : translation.diagnostics.items) {
            errors += item.severity == nodegraph::GraphDiagnosticSeverity::Error ? 1 : 0;
        }

        CHECK(errors == 0);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 같은 덤프를 다시 번역하면 원소 id와 연결까지 같다.
TEST(UnrealExchange_TerrainMaterialIsStable) {
    SystemAllocator allocator;
    {
        TerrainExchangeScene scene(allocator);
        REQUIRE(scene.ready);
        Attempt first(allocator);
        Attempt second(allocator);
        scene.Translate(first);
        scene.Translate(second);
        REQUIRE(first.error == ErrorCode::None && second.error == ErrorCode::None);
        CHECK(SameGraph(Main(first), Main(second)));
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 입력 수가 배열과 다르거나 배열을 읽지 못하면 연결을 추측하지 않고 손상된 묶음으로 끝낸다.
TEST(UnrealExchange_TerrainMaterialCorruptLayers) {
    SystemAllocator allocator;
    {
        TerrainExchangeScene scene(allocator);
        REQUIRE(scene.ready);
        constexpr StringView OneInput =
            R"([{"name": "Layer Rock", "from": {"node": "A", "output": 0}, "mask": null}])";
        constexpr StringView OneLayer = R"([{"LayerName": "Rock", "BlendType": "LB_WeightBlend"}])";
        struct Case {
            StringView layers;
            StringView inputs;
        };

        const Case cases[] = {
            {BlendLayers, OneInput},
            {OneLayer, BlendInputs},
            {"{}", OneInput},
            {"[1]", OneInput},
            {R"([{"LayerName": "Rock", "BlendType": 7}])", OneInput},
        };
        for (const Case& item : cases) {
            Attempt attempt(allocator);
            scene.Translate(attempt, item.layers, item.inputs);
            CHECK(Rejected(attempt, AssetDiagnosticCode::CorruptBundle, ErrorCode::CorruptData,
                           BlendIndex));
        }

        // 짝이 맞는 가장 작은 배열은 번역된다.
        Attempt small(allocator);
        scene.Translate(small, OneLayer, OneInput);
        CHECK(small.error == ErrorCode::None);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

// 모듈이 노드를 등록하지 않은 프로그램에서는 번역 못 한 노드다.
TEST(UnrealExchange_TerrainMaterialNeedsModule) {
    SystemAllocator allocator;
    {
        TerrainExchangeScene scene(allocator, false);
        REQUIRE(scene.ready);
        Attempt attempt(allocator);
        scene.Translate(attempt);
        CHECK(attempt.prepared && attempt.error == ErrorCode::Unsupported);
        CHECK(attempt.failure.code == AssetDiagnosticCode::UntranslatedMaterialNode);
        CHECK(CountWarnings(attempt, AssetDiagnosticCode::UntranslatedMaterialNode) ==
              TerrainNodeCount);
    }

    CHECK(allocator.Stats().liveAllocations == 0);
}

} // namespace rocks::exchange_terrain_material_test
