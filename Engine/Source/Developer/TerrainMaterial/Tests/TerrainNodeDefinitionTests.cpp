#include "TerrainMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/MaterialUnrealClassEntry.h>
#include <NodeGraph/GraphIdSource.h>
#include <NodeGraph/GraphReadView.h>
#include <NodeGraph/NodePropertyReader.h>
#include <TerrainMaterial/Nodes/TerrainGrassInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainGrassOutputProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialInput.generated.h>
#include <TerrainMaterial/Nodes/TerrainPhysicalMaterialOutputProperties.generated.h>

// 지형 노드의 정의와 핀, 새 노드 속성의 시험이다(Docs/Design/Terrain 14.6.3절).
namespace rocks::terrain_material_test {

namespace terrain_node_definition_tests_file {

namespace {

constexpr usize TerrainNodeCount = 8;
constexpr StringView TerrainNodePrefix = "Terrain.";
constexpr float LayerValue = 0.3f;

bool PinIs(TranslatorEnv& env, const nodegraph::PinDescriptor& pin, StringView key,
           MaterialPinType type, StringView display) noexcept {
    return pin.key == env.Intern(key) && pin.direction == nodegraph::PinDirection::Input &&
           pin.type == ToPinTypeId(type) && pin.displayName == display &&
           pin.valuePolicy == nodegraph::PinValuePolicy::Hidden;
}

Result<void> PinsOf(TerrainNodeEnv& scene, GraphFixture& fixture, Guid node,
                    nodegraph::PinList& out) noexcept {
    const nodegraph::GraphNode* found = fixture.Find(node);
    if (!fixture.ready || found == nullptr) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    return scene.env.registry.CollectPins(fixture.document, fixture.Main(), *found, out);
}

} // namespace

// 노드 8개가 Unreal 클래스 테이블의 지형 행과 짝이 맞는다. 등록을 놓으면 모르는 노드가 된다.
TEST(TerrainNodes_MatchUnrealClasses) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    auto registered = RegisterMaterialNodes(TerrainMaterialNodes(), library);
    REQUIRE(registered);
    auto nodes = library.Current();
    REQUIRE(nodes);
    usize rows = 0;
    for (const MaterialUnrealClassEntry& entry : MaterialUnrealClassEntries()) {
        if (!entry.node.StartsWith(TerrainNodePrefix)) {
            continue;
        }

        ++rows;
        CHECK(entry.status == MaterialUnrealClassStatus::Plugin);
        const MaterialNodeDefinition* definition = nodes.Value()->Find(entry.node);
        REQUIRE(definition != nullptr);
        CHECK(definition->type == entry.node);
    }

    CHECK(rows == TerrainNodeCount);
    usize definitions = 0;
    for (const MaterialNodeGroup& group : nodes.Value()->RegisteredGroups()) {
        for (const Span<const MaterialNodeDefinition> list : group.definitions) {
            definitions += list.Size();
        }
    }

    CHECK(definitions == TerrainNodeCount);
    registered.Value().Reset();
    auto remaining = library.Current();
    REQUIRE(remaining);
    CHECK(remaining.Value()->Find(TerrainLayerBlendNodeType) == nullptr);
}

// LayerBlend의 핀: 배열 순서, HeightBlend에만 있는 height 핀, 표시 이름.
TEST(TerrainNodes_LayerBlendPins) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const BlendSpec specs[] = {{"Grass"},
                               {"Rock", TerrainLayerBlendType::HeightBlend},
                               {"Snow", TerrainLayerBlendType::AlphaBlend}};
    const Guid blend = AddLayerBlend(fixture, specs);
    nodegraph::PinList pins(scene.env.allocator);
    REQUIRE(PinsOf(scene, fixture, blend, pins));
    REQUIRE(pins.Size() == 5);
    const Span<const nodegraph::PinDescriptor> list = pins.View();
    CHECK(list[0].key == scene.env.Intern("Result"));
    CHECK(PinIs(scene.env, list[1], TerrainPinKey(scene.env, LayerPinPrefix, 0),
                MaterialPinType::Any, "Layer Grass"));
    CHECK(PinIs(scene.env, list[2], TerrainPinKey(scene.env, LayerPinPrefix, 1),
                MaterialPinType::Any, "Layer Rock"));
    CHECK(PinIs(scene.env, list[3], TerrainPinKey(scene.env, HeightPinPrefix, 1),
                MaterialPinType::Float1, "Height Rock"));
    CHECK(PinIs(scene.env, list[4], TerrainPinKey(scene.env, LayerPinPrefix, 2),
                MaterialPinType::Any, "Layer Snow"));
}

// 핀 키는 원소 id라서 layer 이름을 바꾸고 순서를 옮겨도 연결이 자기 layer를 따라간다.
TEST(TerrainNodes_ConnectionsFollowLayers) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    GraphMath math(fixture);
    const BlendSpec specs[] = {{"Dirt"}, {"Snow"}};
    const Guid blend = AddLayerBlend(fixture, specs);
    math.Connect(math.Varying(LayerValue), blend, TerrainPinKey(scene.env, LayerPinPrefix, 0));
    math.Emit(Term{blend});

    // 첫 원소의 이름을 바꾸고 뒤로 옮긴다.
    TerrainLayerBlendProperties edited(scene.env.allocator);
    const BlendSpec renamed[] = {{"Grass"}, {"Snow"}};
    REQUIRE(FillBlendProperties(scene.env, renamed, edited));
    const TerrainBlendLayer first = edited.layers[0];
    edited.layers[0] = edited.layers[1];
    edited.layers[1] = first;
    nodegraph::GraphNode* node = fixture.Find(blend);
    REQUIRE(node != nullptr);
    node->properties.bytes.Clear();
    REQUIRE(node->properties.bytes.TryAppend(scene.env.Save(edited).View()));
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, fixture, WeightInput{PaintedLayers}, out));
    REQUIRE(out.succeeded);

    GraphFixture builtin(scene.env);
    GraphMath builtinMath(builtin);
    builtinMath.Emit(
        builtinMath.Add(builtinMath.Constant(0.0f),
                        builtinMath.Multiply(builtinMath.Varying(LayerValue),
                                             builtinMath.Weight("Grass", GrassWeightmap))));
    MaterialTranslation expected(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, builtin, WeightInput{}, expected));
    REQUIRE(expected.succeeded);
    CHECK(out.module.Hash() == expected.module.Hash());
}

// 원소 id가 겹치거나 비면 핀을 계산하지 못하고, 번역은 그 노드를 진단한다.
TEST(TerrainNodes_InvalidElementIds) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    for (const bool repeated : {true, false}) {
        TerrainLayerBlendProperties properties(scene.env.allocator);
        const BlendSpec specs[] = {{"Grass"}, {"Rock"}};
        REQUIRE(FillBlendProperties(scene.env, specs, properties));
        properties.layers[1].id = repeated ? properties.layers[0].id : Guid{};
        GraphFixture fixture(scene.env);
        const Guid blend = fixture.Add(TerrainLayerBlendNodeType, scene.env.Save(properties));
        nodegraph::PinList pins(scene.env.allocator);
        CHECK(PinsOf(scene, fixture, blend, pins).Error() == ErrorCode::InvalidArgument);
        EmitEmissive(fixture, blend, "Result");
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, fixture, WeightInput{PaintedLayers}, out));
        CHECK(!out.succeeded);
        bool located = false;
        for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
            located = located || (diagnostic.node == blend &&
                                  diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error);
        }

        CHECK(located);
    }
}

// 출력 노드의 핀: grass는 이름 그대로, 물리 재질은 1부터 세는 번호다.
TEST(TerrainNodes_OutputPins) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    TerrainGrassOutputProperties grass(scene.env.allocator);
    TerrainPhysicalMaterialOutputProperties physical(scene.env.allocator);
    const StringView names[] = {"Meadow", "Reeds"};
    for (usize index = 0; index < 2; ++index) {
        TerrainGrassInput input;
        input.id = ElementId(index);
        input.name = scene.env.Intern(names[index]);
        REQUIRE(grass.grassTypes.TryPushBack(input));
        TerrainPhysicalMaterialInput material;
        material.id = ElementId(index);
        REQUIRE(physical.inputs.TryPushBack(material));
    }

    const Guid grassNode = fixture.Add(TerrainGrassOutputNodeType, scene.env.Save(grass));
    const Guid physicalNode =
        fixture.Add(TerrainPhysicalMaterialOutputNodeType, scene.env.Save(physical));
    nodegraph::PinList grassPins(scene.env.allocator);
    nodegraph::PinList physicalPins(scene.env.allocator);
    REQUIRE(PinsOf(scene, fixture, grassNode, grassPins));
    REQUIRE(PinsOf(scene, fixture, physicalNode, physicalPins));
    REQUIRE(grassPins.Size() == 2 && physicalPins.Size() == 2);
    const StringView numbers[] = {"Input 1", "Input 2"};
    for (usize index = 0; index < 2; ++index) {
        CHECK(PinIs(scene.env, grassPins.View()[index],
                    TerrainPinKey(scene.env, GrassPinPrefix, index), MaterialPinType::Float1,
                    names[index]));
        CHECK(PinIs(scene.env, physicalPins.View()[index],
                    TerrainPinKey(scene.env, PhysicalMaterialPinPrefix, index),
                    MaterialPinType::Float1, numbers[index]));
    }
}

// 메뉴로 만든 GrassOutput에는 이름이 Grass인 원소 하나가 있다. 메뉴를 거르는 시험 노드(id 소스
// 없음)에는 쓰지 않는다.
TEST(TerrainNodes_NewGrassOutput) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const nodegraph::GraphReadView view(fixture.document, scene.env.registry);
    const nodegraph::RegisteredNodeType* type = scene.env.registry.FindNodeType(
        scene.env.schema.Domain(), scene.env.Intern(TerrainGrassOutputNodeType));
    REQUIRE(type != nullptr);
    nodegraph::SeededGraphIdSource ids(0x54524e44ull, TestAssetId);
    nodegraph::GraphIdSource* const sources[] = {&ids, nullptr};
    for (nodegraph::GraphIdSource* source : sources) {
        Array<uint8> bytes(scene.env.allocator);
        REQUIRE(scene.env.schema.WriteNewNodeProperties(view, type->descriptor, source,
                                                        scene.env.allocator, bytes));
        auto reader = nodegraph::NodePropertyReader::Open(
            scene.env.allocator, bytes.View(),
            GeneratedType<TerrainGrassOutputProperties>::Schema());
        REQUIRE(reader);
        auto list = reader.Value().OpenStructArray("grassTypes",
                                                   GeneratedType<TerrainGrassInput>::Schema());
        REQUIRE(list);
        if (source == nullptr) {
            CHECK(list.Value().Count() == 0);
            continue;
        }

        REQUIRE(list.Value().Count() == 1);
        auto element = list.Value().Element(0);
        REQUIRE(element);
        auto id = element.Value().ReadGuid("id", Guid{});
        auto name = element.Value().ReadText("name");
        REQUIRE(id && name);
        CHECK(!(id.Value() == Guid{}));
        CHECK(name.Value() == StringView("Grass"));
    }
}

} // namespace terrain_node_definition_tests_file

} // namespace rocks::terrain_material_test
