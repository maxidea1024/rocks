#include "MaterialCollapsedGraphFixture.h"
#include "MaterialFunctionFixture.h"

#include <Base/InitializerList.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 하위 그래프(Graph.Collapsed — UE Composite) 평탄화 시험이다(Docs/Design/MaterialSystem 6.12절
// 개정 56): 안에서 상수 곱, 입력 → 출력 통과, 연결 없는 경계 입력(받는 쪽 기본값), 중첩 둘, 비활성
// 접힌 노드(연결 없음), 함수 안 하위 그래프.
using namespace rocks;
using namespace rocks::material;
namespace material_collapsed_graph_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;
using namespace material_collapsed_fixture;

namespace {

constexpr uint64 CollapsedIdHigh = 0x434f4c4c41505345ull;
constexpr Guid OuterGraphId{CollapsedIdHigh, 1};
constexpr Guid InnerGraphId{CollapsedIdHigh, 2};
constexpr Guid FunctionAsset{CollapsedIdHigh, 3};
constexpr Guid FunctionInputId{CollapsedIdHigh, 4};
constexpr Guid FunctionOutputId{CollapsedIdHigh, 5};
constexpr Guid LayerAsset{CollapsedIdHigh, 6};
constexpr Guid LayerOutputId{CollapsedIdHigh, 7};
constexpr float Half = 0.5f;
constexpr float Two = 2.0f;
constexpr float Quarter = 0.25f;
constexpr float ThreeQuarters = 0.75f;

// 상수 노드를 index 그래프에 만든다.
Guid ConstantIn(GraphFixture& fixture, usize graphIndex, float value) noexcept {
    ConstantProperties properties;
    properties.r = value;
    return AddNodeTo(fixture, graphIndex, "Material.Constant", fixture.env.Save(properties));
}

// 하위 그래프 안: In × 2 → Out.
void MultiplyByTwo(GraphFixture& fixture, const Collapsed& collapsed) noexcept {
    const Guid multiply = AddNodeTo(fixture, collapsed.graphIndex, "Material.Multiply",
                                    Array<uint8>(fixture.env.allocator));
    const Guid two = ConstantIn(fixture, collapsed.graphIndex, Two);
    ConnectIn(fixture, collapsed.graphIndex, collapsed.input, InKey, multiply, "A");
    ConnectIn(fixture, collapsed.graphIndex, two, "Result", multiply, "B");
    ConnectIn(fixture, collapsed.graphIndex, multiply, "Result", collapsed.output, OutKey);
}

float Translate(GraphFixture& fixture, const MaterialSourceProvider* sources = nullptr) noexcept {
    MaterialTranslation out(fixture.env.allocator);
    if (!fixture.ready || !TranslateWithSources(fixture, sources, out) || !out.succeeded) {
        return -1.0f;
    }

    return EmissiveConstant(out);
}

} // namespace

// 0.5 → [In × 2] → Emissive = 1.
TEST(MaterialCollapsed_MultipliesInside) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
    MultiplyByTwo(main, collapsed);
    main.Connect(AddConstant(main, Half), "Result", collapsed.node, InKey);
    EmitEmissive(main, collapsed.node, OutKey);
    CHECK(Translate(main) == Half * Two);
}

// 통과(In → Out)는 부모 입력을 그대로, 연결 없는 경계 입력은 받는 쪽 기본값(Multiply A = 0)이다.
TEST(MaterialCollapsed_PassThroughAndUnconnected) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    {
        GraphFixture main(env);
        const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
        ConnectIn(main, collapsed.graphIndex, collapsed.input, InKey, collapsed.output, OutKey);
        main.Connect(AddConstant(main, Quarter), "Result", collapsed.node, InKey);
        EmitEmissive(main, collapsed.node, OutKey);
        CHECK(Translate(main) == Quarter);
    }

    {
        GraphFixture main(env);
        const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
        MultiplyByTwo(main, collapsed);
        EmitEmissive(main, collapsed.node, OutKey);
        CHECK(Translate(main) == 0.0f);
    }
}

// 노드 미리보기(MaterialEditor 12.5b절 MED42): 하위 그래프 안의 노드도 본다. 접힌 노드 자신은
// 펼치면 사라지므로 보일 출력이 없다고 진단한다.
TEST(MaterialCollapsed_PreviewsNodeInside) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
    const Guid multiply =
        AddNodeTo(main, collapsed.graphIndex, "Material.Multiply", Array<uint8>(env.allocator));
    const Guid two = ConstantIn(main, collapsed.graphIndex, Two);
    ConnectIn(main, collapsed.graphIndex, collapsed.input, InKey, multiply, "A");
    ConnectIn(main, collapsed.graphIndex, two, "Result", multiply, "B");
    ConnectIn(main, collapsed.graphIndex, multiply, "Result", collapsed.output, OutKey);
    main.Connect(AddConstant(main, Quarter), "Result", collapsed.node, InKey);
    REQUIRE(main.ready);
    const MaterialTraitsDesc traits = Traits(BlendMode::Opaque, MaterialDomain::UserInterface);
    MaterialTranslationInput input{main.document, env.catalog, env.names, traits, TestAssetId, {}};
    for (const Guid node : {multiply, two}) {
        input.previewNode = node;
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateMaterial(env.allocator, input, out));
        REQUIRE(out.succeeded);
        CHECK(out.previewComponents == 1);
        CHECK(EmissiveConstant(out) == (node == multiply ? Quarter * Two : Two));
    }

    input.previewNode = collapsed.node;
    MaterialTranslation itself(env.allocator);
    REQUIRE(TranslateMaterial(env.allocator, input, itself));
    CHECK(!itself.succeeded);
    CHECK(HasMessage(itself, "The node has no output to show"));
}

// 펼치지 못한 하위 그래프(비활성)는 그 안의 노드나 그것에 기대는 노드의 그림만 막는다. 닿지 않는
// 노드는 그대로 그린다.
TEST(MaterialCollapsed_PreviewIgnoresUnrelatedProblem) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
    const Guid inside = ConstantIn(main, collapsed.graphIndex, Two);
    ConnectIn(main, collapsed.graphIndex, inside, "Result", collapsed.output, OutKey);
    const Guid apart = AddConstant(main, Quarter);
    const Guid consumer = main.Add("Material.Multiply");
    main.Connect(collapsed.node, OutKey, consumer, "A");
    main.Connect(apart, "Result", consumer, "B");
    nodegraph::GraphNode* node = main.Find(collapsed.node);
    REQUIRE(node != nullptr);
    node->enableState = nodegraph::NodeEnableState::Disabled;
    REQUIRE(main.ready);
    const MaterialTraitsDesc traits = Traits(BlendMode::Opaque, MaterialDomain::UserInterface);
    MaterialTranslationInput input{main.document, env.catalog, env.names, traits, TestAssetId, {}};
    input.previewNode = apart;
    MaterialTranslation shown(env.allocator);
    REQUIRE(TranslateMaterial(env.allocator, input, shown));
    CHECK(shown.succeeded && shown.diagnostics.items.IsEmpty());
    CHECK(EmissiveConstant(shown) == Quarter);

    for (const Guid blocked : {consumer, inside}) {
        input.previewNode = blocked;
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateMaterial(env.allocator, input, out));
        CHECK(!out.succeeded);
        CHECK(CountErrors(out) == 1);
        CHECK(HasMessage(out, "Collapsed graph nodes cannot be disabled"));
    }
}

// 중첩: 바깥 [In → 안쪽 [In × 2] → Out]이고, 비활성 접힌 노드는 연결이 없는 것이다(Emissive 기본
// 0).
TEST(MaterialCollapsed_NestedAndDisabled) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    {
        GraphFixture main(env);
        const Collapsed outer = AddCollapsed(main, 0, OuterGraphId);
        const Collapsed inner = AddCollapsed(main, outer.graphIndex, InnerGraphId);
        MultiplyByTwo(main, inner);
        ConnectIn(main, outer.graphIndex, outer.input, InKey, inner.node, InKey);
        ConnectIn(main, outer.graphIndex, inner.node, OutKey, outer.output, OutKey);
        main.Connect(AddConstant(main, Half), "Result", outer.node, InKey);
        EmitEmissive(main, outer.node, OutKey);
        CHECK(Translate(main) == Half * Two);
    }

    {
        GraphFixture main(env);
        const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
        MultiplyByTwo(main, collapsed);
        main.Connect(AddConstant(main, Half), "Result", collapsed.node, InKey);
        EmitEmissive(main, collapsed.node, OutKey);
        nodegraph::GraphNode* node = main.Find(collapsed.node);
        REQUIRE(node != nullptr);
        node->enableState = nodegraph::NodeEnableState::Disabled;
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, nullptr, out));
        CHECK(!out.succeeded);
        CHECK(HasMessage(out, "Collapsed graph nodes cannot be disabled"));
    }
}

// 경계 기본값: 연결 없는 접힌 노드 입력 In의 기본값(0.75)이 안의 Multiply A로 간다(× 2 = 1.5).
// 하위 그래프가 없는 접힌 노드는 모르는 노드 오류다. 하위 그래프 안 노드의 진단은 그 그래프 id다.
TEST(MaterialCollapsed_DefaultsMissingAndLocation) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    {
        GraphFixture main(env);
        const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
        MultiplyByTwo(main, collapsed);
        main.SetValue(collapsed.node, InKey, PinValue(ThreeQuarters, 1));
        EmitEmissive(main, collapsed.node, OutKey);
        CHECK(Translate(main) == ThreeQuarters * Two);
    }

    {
        GraphFixture main(env);
        const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
        MultiplyByTwo(main, collapsed);
        main.Connect(AddConstant(main, Half), "Result", collapsed.node, InKey);
        EmitEmissive(main, collapsed.node, OutKey);
        REQUIRE(main.document.graphs.TryRemoveAt(collapsed.graphIndex));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, nullptr, out));
        CHECK(!out.succeeded);
    }

    {
        GraphFixture main(env);
        const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
        const Guid unknown = AddNodeTo(main, collapsed.graphIndex, "Material.NoSuchNode",
                                       Array<uint8>(env.allocator));
        ConnectIn(main, collapsed.graphIndex, unknown, "Result", collapsed.output, OutKey);
        EmitEmissive(main, collapsed.node, OutKey);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, nullptr, out));
        CHECK(!out.succeeded);
        bool located = false;
        for (const nodegraph::GraphDiagnostic& item : out.diagnostics.items) {
            located = located || (item.node == unknown && item.graph == OuterGraphId);
        }

        CHECK(located);
    }
}

// 함수 안 하위 그래프: 함수 F = FunctionInput → [In × 2] → FunctionOutput, 0.5를 넣으면 1이다.
TEST(MaterialCollapsed_InsideFunction) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionAsset, "F");
    const Guid input = AddFunctionInput(function.graph, FunctionInputId, FunctionInputType::Scalar);
    const Guid output = AddFunctionOutput(function.graph, FunctionOutputId);
    const Collapsed collapsed = AddCollapsed(function.graph, 0, OuterGraphId);
    MultiplyByTwo(function.graph, collapsed);
    function.graph.Connect(input, "Result", collapsed.node, InKey);
    function.graph.Connect(collapsed.node, OutKey, output, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));

    GraphFixture main(env);
    const Guid inputs[] = {FunctionInputId};
    const Guid outputs[] = {FunctionOutputId};
    const Guid call = AddCall(main, FunctionAsset, inputs, outputs);
    main.Connect(AddConstant(main, Half), "Result", call, PinKey(env, FunctionInputId));
    EmitEmissive(main, call, PinKey(env, FunctionOutputId));
    REQUIRE(function.graph.ready);
    CHECK(Translate(main, &sources) == Half * Two);
}

// 접힌 노드의 출력을 자기 입력에 이으면 순환이다. 안에서 계산하면 안의 노드들이 고리로 남고,
// 지나가기만 하면 접힌 노드의 오류다. 어느 쪽도 연결이 조용히 사라지지 않는다.
TEST(MaterialCollapsed_NodeThatFeedsItselfIsACycle) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto cyclesIn = [](const MaterialTranslation& out, Guid graph) noexcept {
        usize found = 0;
        for (const nodegraph::GraphDiagnostic& item : out.diagnostics.items) {
            found += item.code == static_cast<uint32>(MaterialDiagnosticCode::Cycle) &&
                             item.graph == graph
                         ? 1
                         : 0;
        }

        return found;
    };
    {
        GraphFixture main(env);
        const Collapsed collapsed = AddCollapsed(main, 0, OuterGraphId);
        MultiplyByTwo(main, collapsed);
        main.Connect(collapsed.node, OutKey, collapsed.node, InKey);
        EmitEmissive(main, collapsed.node, OutKey);
        MaterialTranslation out(env.allocator);
        REQUIRE(main.ready && TranslateWithSources(main, nullptr, out));
        CHECK(!out.succeeded && cyclesIn(out, OuterGraphId) != 0);
    }

    GraphFixture main(env);
    const Collapsed outer = AddCollapsed(main, 0, OuterGraphId);
    const Collapsed inner = AddCollapsed(main, outer.graphIndex, InnerGraphId);
    ConnectIn(main, inner.graphIndex, inner.input, InKey, inner.output, OutKey);
    ConnectIn(main, outer.graphIndex, outer.input, InKey, inner.node, InKey);
    ConnectIn(main, outer.graphIndex, inner.node, OutKey, outer.output, OutKey);
    main.Connect(outer.node, OutKey, outer.node, InKey);
    EmitEmissive(main, outer.node, OutKey);
    MaterialTranslation out(env.allocator);
    REQUIRE(main.ready && TranslateWithSources(main, nullptr, out));
    CHECK(!out.succeeded);
    CHECK(cyclesIn(out, main.document.mainGraph) == 1 && cyclesIn(out, OuterGraphId) == 1);
    CHECK(HasMessageAt(out, outer.node,
                       "The node is part of a cycle that has only collapsed graphs and reroute "
                       "nodes"));
    // 남은 접힌 노드의 순환과 모르는 종류를 다시 알리지 않는다.
    CHECK(CountErrors(out) == 2);
}

// 함수 안의 고리는 호출 노드에 함수 이름과 함께 나고, 안쪽 위치는 함수 문서의 접힌 노드다.
TEST(MaterialCollapsed_LoopInsideFunctionIsReportedAtTheCall) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionAsset, "F");
    const Guid output = AddFunctionOutput(function.graph, FunctionOutputId);
    const Collapsed collapsed = AddCollapsed(function.graph, 0, OuterGraphId);
    ConnectIn(function.graph, collapsed.graphIndex, collapsed.input, InKey, collapsed.output,
              OutKey);
    function.graph.Connect(collapsed.node, OutKey, collapsed.node, InKey);
    function.graph.Connect(collapsed.node, OutKey, output, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));

    GraphFixture main(env);
    const Guid outputs[] = {FunctionOutputId};
    const Guid call = AddCall(main, FunctionAsset, Span<const Guid>(), outputs);
    EmitEmissive(main, call, PinKey(env, FunctionOutputId));
    MaterialTranslation out(env.allocator);
    REQUIRE(function.graph.ready && main.ready && TranslateWithSources(main, &sources, out));
    CHECK(!out.succeeded);
    REQUIRE(CountErrors(out) == 1 && out.innerSites.Size() == 1);
    CHECK(out.diagnostics.items[0].graph == main.document.mainGraph);
    CHECK(HasMessageAt(out, call,
                       "(Function F) The node is part of a cycle that has only collapsed graphs "
                       "and reroute nodes"));
    CHECK((out.innerSites[0].site == MaterialInnerSite{FunctionAsset, collapsed.node}));

    // 이 함수의 출력을 읽는 레이어 함수는 출력의 종류를 몰라 펼치지 못한다. 그래도 까닭을 알린다.
    FunctionFixture layer(env, LayerAsset, "L");
    layer.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid inner = AddCall(layer.graph, FunctionAsset, Span<const Guid>(), outputs);
    const Guid layerOutput = AddFunctionOutput(layer.graph, LayerOutputId);
    layer.graph.Connect(inner, PinKey(env, FunctionOutputId), layerOutput, "A");
    REQUIRE(sources.AddFunction(layer.snapshot));
    GraphFixture user(env);
    const Guid layerOutputs[] = {LayerOutputId};
    const Guid layerCall = AddCall(user, LayerAsset, Span<const Guid>(), layerOutputs);
    EmitEmissive(user, layerCall, PinKey(env, LayerOutputId));
    MaterialTranslation nested(env.allocator);
    REQUIRE(layer.graph.ready && user.ready && TranslateWithSources(user, &sources, nested));
    CHECK(!nested.succeeded);
    CHECK(HasMessageAt(nested, layerCall,
                       "(Function F) The node is part of a cycle that has only collapsed graphs "
                       "and reroute nodes"));
}

} // namespace material_collapsed_graph_tests_file
