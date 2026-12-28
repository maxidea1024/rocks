#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackDefaults.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackProperties.h>
#include <MaterialSchema/Nodes/Parameters/StaticSwitchParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/StaticSwitchParameterProperties.h>

#include "MaterialFunctionFixture.h"

// MS2e3 시험이다(Docs/Design/MaterialSystem 6.12절 MS2e3): AttributeLayers(단일 레이어·혼합 사슬·
// relevance·불투명 레이어·통과), 검사 문구(용도·개수·노드 둘·함수 안), 레이어마다 파라미터 scope,
// 함수 용도 검사, LayerStack(혼합 없는 사슬·목록 검사·layerInputs), 의존 목록을 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_layers_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;

namespace {

constexpr uint64 LayerAssetHigh = 0x4d414c4159455231ull;
constexpr Guid LayerLow{LayerAssetHigh, 1};
constexpr Guid LayerHigh{LayerAssetHigh, 2};
constexpr Guid BlendTop{LayerAssetHigh, 3};
constexpr Guid BlendBottom{LayerAssetHigh, 4};
constexpr Guid LayerPass{LayerAssetHigh, 5};
constexpr Guid LayerParameter{LayerAssetHigh, 6};
constexpr Guid FunctionWithLayers{LayerAssetHigh, 7};
constexpr Guid LayerOutputId{0x4d414c4f55545055ull, 1};
constexpr Guid LayerInputId{0x4d414c494e505554ull, 1};
constexpr Guid LayerInputSecondId{0x4d414c494e505554ull, 2};
constexpr Guid LayerParameterId{0x4d414c5041524d31ull, 1};
constexpr uint64 LayerIdHigh = 0x4c41594552494431ull;
// 번역기 레이어 수 상한(MaxMaterialLayers — Private 상수)과 같은 시험 값이다.
constexpr usize MaxMaterialLayersForTest = 32;

// 레이어 항목 하나다(시험 입력).
struct LayerSpec {
    Guid layer;
    Guid blend;
    bool visible = true;
};

// 상수 BaseColor 레이어 함수다: MakeAttributes(BaseColor = value) → LayerOutput.
void BuildConstantLayer(FunctionFixture& function, float value) noexcept {
    function.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid make = function.graph.Add("Material.MakeAttributes");
    function.graph.Connect(AddConstant(function.graph, value), "Result", make, "BaseColor");
    const Guid output = AddLayerOutput(function.graph, LayerOutputId);
    function.graph.Connect(make, "Result", output, "A");
}

// 통과 레이어 함수다: FunctionInput(MaterialAttributes) → LayerOutput.
void BuildPassLayer(FunctionFixture& function) noexcept {
    function.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid input =
        AddFunctionInput(function.graph, LayerInputId, FunctionInputType::MaterialAttributes);
    const Guid output = AddLayerOutput(function.graph, LayerOutputId);
    function.graph.Connect(input, "Result", output, "A");
}

// relevance·정렬 순을 준 MaterialAttributes 입력이다.
Guid AddBlendInput(GraphFixture& fixture, Guid id, BlendInputRelevance relevance,
                   int32 sortPriority, StringView name) noexcept {
    FunctionInputProperties properties(fixture.env.allocator);
    properties.inputName = fixture.env.Intern(name);
    properties.inputType = FunctionInputType::MaterialAttributes;
    properties.blendInputRelevance = relevance;
    properties.sortPriority = sortPriority;
    properties.id = id;
    return fixture.Add("Material.FunctionInput", fixture.env.Save(properties));
}

// 혼합 함수다: 정렬 순 0이 Top, 1이 Bottom인 두 입력 중 keepTop이면 Top, 아니면 Bottom을 낸다
// (relevance가 정렬 순보다 앞선다).
void BuildBlend(FunctionFixture& function, bool keepTop) noexcept {
    function.snapshot.usage = MaterialFunctionUsage::LayerBlend;
    const Guid top =
        AddBlendInput(function.graph, LayerInputId, BlendInputRelevance::Top, 0, "Top");
    const Guid bottom =
        AddBlendInput(function.graph, LayerInputSecondId, BlendInputRelevance::Bottom, 1, "Bottom");
    const Guid output = AddLayerOutput(function.graph, LayerOutputId);
    function.graph.Connect(keepTop ? top : bottom, "Result", output, "A");
}

void FillLayers(TranslatorEnv& env, LayerStackDefaults& defaults, Span<const LayerSpec> specs,
                bool& ready) noexcept {
    for (usize at = 0; at < specs.Size(); ++at) {
        LayerStackLayer layer(env.allocator);
        layer.layerId = Guid{LayerIdHigh, at + 1};
        layer.layer.assetId = AssetId{specs[at].layer};
        layer.blend.assetId = AssetId{specs[at].blend};
        layer.visible = specs[at].visible;
        ready = defaults.layers.TryPushBack(Move(layer)).IsOk() && ready;
    }
}

Guid AddAttributeLayers(GraphFixture& fixture, Span<const LayerSpec> specs) noexcept {
    AttributeLayersProperties properties(fixture.env.allocator);
    bool ready = true;
    FillLayers(fixture.env, properties.defaultLayers, specs, ready);
    fixture.ready = ready && fixture.ready;
    return fixture.Add("Material.AttributeLayers", fixture.env.Save(properties));
}

Guid AddLayerStack(GraphFixture& fixture, Span<const LayerSpec> specs, Span<const Guid> layers,
                   Span<const Guid> blends, Span<const StringView> inputs = {}) noexcept {
    LayerStackProperties properties(fixture.env.allocator);
    bool ready = true;
    FillLayers(fixture.env, properties.defaultLayers, specs, ready);
    for (Guid asset : layers) {
        MaterialAssetReference reference;
        reference.assetId = AssetId{asset};
        ready = properties.availableLayers.TryPushBack(reference).IsOk() && ready;
    }

    for (Guid asset : blends) {
        MaterialAssetReference reference;
        reference.assetId = AssetId{asset};
        ready = properties.availableBlends.TryPushBack(reference).IsOk() && ready;
    }

    for (StringView name : inputs) {
        LayerStackInput input;
        input.inputName = fixture.env.Intern(name);
        input.inputType = FunctionInputType::Vector3;
        ready = properties.layerInputs.TryPushBack(input).IsOk() && ready;
    }

    fixture.ready = ready && fixture.ready;
    return fixture.Add("Material.LayerStack", fixture.env.Save(properties));
}

// 레이어 노드 결과의 BaseColor를 Unlit emissive로 내보낸다.
void EmitBaseColor(GraphFixture& fixture, Guid layers) noexcept {
    const Guid breaker = fixture.Add("Material.BreakAttributes");
    fixture.Connect(layers, "Result", breaker, "MaterialAttributes");
    EmitEmissive(fixture, breaker, "BaseColor");
}

bool LayersNear(float value, float expected) noexcept {
    const float difference = value - expected;
    return difference < 1e-5f && difference > -1e-5f;
}

} // namespace

// 단일 레이어: 결과는 레이어 함수의 첫 출력이고, 레이어 함수가 의존 목록에 남는다.
TEST(MaterialLayers_SingleLayer) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture low(env, LayerLow, "Low");
    BuildConstantLayer(low, 0.3f);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(low.snapshot));
    GraphFixture main(env);
    const LayerSpec specs[] = {{LayerLow, Guid{}}};
    EmitBaseColor(main, AddAttributeLayers(main, specs));
    REQUIRE(main.ready);
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    CHECK(LayersNear(EmissiveConstant(out), 0.3f));
    REQUIRE(out.dependencies.Size() == 1);
    CHECK(out.dependencies[0].asset == LayerLow);
}

// 혼합 사슬: 혼합 함수는 (아래, 위)를 받고 relevance가 정렬 순보다 앞선다. 혼합 함수가 없는 위
// 레이어는 불투명이라 결과가 그 레이어다(UE).
TEST(MaterialLayers_BlendChain) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture low(env, LayerLow, "Low");
    BuildConstantLayer(low, 0.2f);
    FunctionFixture high(env, LayerHigh, "High");
    BuildConstantLayer(high, 0.8f);
    FunctionFixture top(env, BlendTop, "KeepTop");
    BuildBlend(top, true);
    FunctionFixture bottom(env, BlendBottom, "KeepBottom");
    BuildBlend(bottom, false);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(low.snapshot));
    REQUIRE(sources.AddFunction(high.snapshot));
    REQUIRE(sources.AddFunction(top.snapshot));
    REQUIRE(sources.AddFunction(bottom.snapshot));
    const struct {
        Guid blend;
        float expected;
    } cases[] = {{BlendTop, 0.8f}, {BlendBottom, 0.2f}, {Guid{}, 0.8f}};
    for (const auto& item : cases) {
        GraphFixture main(env);
        const LayerSpec specs[] = {{LayerLow, Guid{}}, {LayerHigh, item.blend}};
        EmitBaseColor(main, AddAttributeLayers(main, specs));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(LayersNear(EmissiveConstant(out), item.expected));
    }
}

// 활성 레이어가 없으면 Input을 그대로 낸다(보이지 않는 레이어는 활성이 아니다).
TEST(MaterialLayers_PassThrough) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture low(env, LayerLow, "Low");
    BuildConstantLayer(low, 0.3f);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(low.snapshot));
    GraphFixture main(env);
    const LayerSpec specs[] = {{LayerLow, Guid{}, false}};
    const Guid layers = AddAttributeLayers(main, specs);
    const Guid make = main.Add("Material.MakeAttributes");
    main.Connect(AddConstant(main, 0.5f), "Result", make, "BaseColor");
    main.Connect(make, "Result", layers, "Input");
    EmitBaseColor(main, layers);
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    CHECK(LayersNear(EmissiveConstant(out), 0.5f));

    GraphFixture empty(env);
    EmitBaseColor(empty, AddAttributeLayers(empty, {}));
    MaterialTranslation emptyOut(env.allocator);
    REQUIRE(TranslateWithSources(empty, &sources, emptyOut));
    CHECK(emptyOut.succeeded);
}

// AttributeLayers 검사 문구는 UE와 같고("LayerValidation:" 접두), 뒤에 "Failed to validate layer
// configuration."이 온다.
TEST(MaterialLayers_Validation) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture general(env, LayerLow, "Plain");
    BuildConstantLayer(general, 0.3f);
    general.snapshot.usage = MaterialFunctionUsage::General;
    FunctionFixture high(env, LayerHigh, "High");
    BuildConstantLayer(high, 0.8f);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(general.snapshot));
    REQUIRE(sources.AddFunction(high.snapshot));
    {
        GraphFixture main(env);
        const LayerSpec specs[] = {{LayerLow, Guid{}}};
        const Guid layers = AddAttributeLayers(main, specs);
        EmitBaseColor(main, layers);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(!out.succeeded);
        CHECK(HasErrorAt(out, MaterialDiagnosticCode::LayerStackRule, layers));
        CHECK(
            HasMessageAt(out, layers, "LayerValidation:Layer 0, Plain, not set for layer usage."));
        CHECK(HasMessageAt(out, layers, "Failed to validate layer configuration."));
    }

    {
        // 첫 레이어가 보이지 않으면 혼합 자리 수가 활성 레이어 수와 같아 개수 오류다(UE와 같다).
        GraphFixture main(env);
        const LayerSpec specs[] = {
            {LayerHigh, Guid{}, false}, {LayerHigh, Guid{}}, {LayerHigh, Guid{}}};
        const Guid layers = AddAttributeLayers(main, specs);
        EmitBaseColor(main, layers);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasMessageAt(out, layers,
                           "LayerValidation:Invalid number of layers (2) or blends (2) assigned."));
    }

    {
        // 머티리얼의 레이어 노드는 하나다(쓰임과 무관 — 두 번째 노드 위치).
        GraphFixture main(env);
        const LayerSpec specs[] = {{LayerHigh, Guid{}}};
        const Guid first = AddAttributeLayers(main, specs);
        const Guid second = AddAttributeLayers(main, specs);
        EmitBaseColor(main, first);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::LayerStackRule, second));
        CHECK(HasMessageAt(out, second,
                           "Materials can contain only one Material Attribute Layers node."));
    }
}

// 함수 안의 레이어 노드는 쓸 수 없다(진단은 바깥 호출 노드 — 함수 경로·노드 접두).
TEST(MaterialLayers_InsideFunction) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, FunctionWithLayers, "F");
    const Guid inner = AddAttributeLayers(function.graph, {});
    const Guid output = AddFunctionOutput(function.graph, LayerOutputId);
    function.graph.Connect(inner, "Result", output, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    GraphFixture main(env);
    const Guid outputs[] = {LayerOutputId};
    const Guid call = AddCall(main, FunctionWithLayers, {}, outputs);
    const Guid breaker = main.Add("Material.BreakAttributes");
    main.Connect(call, PinKey(env, LayerOutputId), breaker, "MaterialAttributes");
    EmitEmissive(main, breaker, "BaseColor");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    CHECK(!out.succeeded);
    CHECK(HasMessageAt(out, call,
                       "(Function F) (Node AttributeLayers) LayerValidation:Layer expressions "
                       "cannot be used within a material function."));
    CHECK(HasMessageAt(
        out, call, "(Function F) (Node AttributeLayers) Failed to validate layer configuration."));
    // 진단마다 안쪽 위치가 있고 모두 레이어 노드다.
    REQUIRE(out.innerSites.Size() == 2);
    CHECK((out.innerSites[0].site == MaterialInnerSite{FunctionWithLayers, inner}));
    CHECK((out.innerSites[1].site == MaterialInnerSite{FunctionWithLayers, inner}));
}

// 같은 레이어 함수를 두 레이어에 쓰면 공유가 아닌 파라미터는 레이어마다 따로다(scope Layer,
// layerId).
TEST(MaterialLayers_ParameterPerLayer) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture layer(env, LayerParameter, "Parameterized");
    layer.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid make = layer.graph.Add("Material.MakeAttributes");
    layer.graph.Connect(AddScalarParameter(layer.graph, LayerParameterId, "P", false), "Result",
                        make, "BaseColor");
    const Guid output = AddLayerOutput(layer.graph, LayerOutputId);
    layer.graph.Connect(make, "Result", output, "A");
    FunctionFixture blend(env, BlendTop, "KeepTop");
    BuildBlend(blend, true);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(layer.snapshot));
    REQUIRE(sources.AddFunction(blend.snapshot));
    GraphFixture main(env);
    const LayerSpec specs[] = {{LayerParameter, Guid{}}, {LayerParameter, BlendTop}};
    const Guid layers = AddAttributeLayers(main, specs);
    // 두 레이어 결과를 모두 쓰도록 아래 레이어 값도 혼합 입력으로 남는다(DCE는 위만 남긴다 — 정체만
    // 본다).
    EmitBaseColor(main, layers);
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Parameters().Size() == 1);
    CHECK(!(out.module.Parameters()[0].id == LayerParameterId));
    // 출처(12.8절 MS3d1): 레이어 scope(그 레이어 Guid), 경로는 레이어 노드 하나, 소유는 레이어
    // 함수.
    const IrParameterOrigin* origin = out.module.FindParameterOrigin(out.module.Parameters()[0].id);
    REQUIRE(origin != nullptr);
    CHECK(origin->scope == ParameterScopeKind::Layer);
    CHECK(!(origin->layer == Guid{}));
    CHECK(origin->owner == LayerParameter);
    REQUIRE(origin->callPath.Size() == 1);
    CHECK(origin->callPath[0] == layers);

    // 위 레이어를 Bottom 혼합으로 바꾸면 아래 레이어의 파라미터가 남고 정체가 다르다.
    FunctionFixture keepBottom(env, BlendBottom, "KeepBottom");
    BuildBlend(keepBottom, false);
    REQUIRE(sources.AddFunction(keepBottom.snapshot));
    GraphFixture other(env);
    const LayerSpec bottomSpecs[] = {{LayerParameter, Guid{}}, {LayerParameter, BlendBottom}};
    EmitBaseColor(other, AddAttributeLayers(other, bottomSpecs));
    MaterialTranslation otherOut(env.allocator);
    REQUIRE(TranslateWithSources(other, &sources, otherOut));
    REQUIRE(otherOut.succeeded);
    REQUIRE(otherOut.module.Parameters().Size() == 1);
    CHECK(!(otherOut.module.Parameters()[0].id == out.module.Parameters()[0].id));
    const IrParameterOrigin* otherOrigin =
        otherOut.module.FindParameterOrigin(otherOut.module.Parameters()[0].id);
    REQUIRE(otherOrigin != nullptr);
    CHECK(otherOrigin->scope == ParameterScopeKind::Layer);
    CHECK(!(otherOrigin->layer == origin->layer));
}

// 레이어별 static 값(12.10절 MS7a0 — UE ParameterInfo association): 같은 레이어 함수(static 스위치
// — 참이면 0.25, 거짓이면 0.75)를 두 자리에 쓰고 위를 남기는 혼합이다. 위 레이어 scope 값만 위에
// 걸리고, 아래 레이어 값·Global 값은 레이어 안 노드에 걸리지 않는다.
TEST(MaterialLayers_StaticValuePerLayer) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr Guid SwitchId{0x4d414c5354415431ull, 1};
    FunctionFixture layer(env, LayerParameter, "Switched");
    layer.snapshot.usage = MaterialFunctionUsage::Layer;
    StaticSwitchParameterProperties flag;
    flag.parameterName = env.Intern("UseLow");
    flag.parameterId = SwitchId;
    flag.defaultValue = true;
    const Guid switched = layer.graph.Add("Material.StaticSwitchParameter", env.Save(flag));
    layer.graph.Connect(AddConstant(layer.graph, 0.25f), "Result", switched, "A");
    layer.graph.Connect(AddConstant(layer.graph, 0.75f), "Result", switched, "B");
    const Guid make = layer.graph.Add("Material.MakeAttributes");
    layer.graph.Connect(switched, "Result", make, "BaseColor");
    const Guid output = AddLayerOutput(layer.graph, LayerOutputId);
    layer.graph.Connect(make, "Result", output, "A");
    FunctionFixture blend(env, BlendTop, "KeepTop");
    BuildBlend(blend, true);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(layer.snapshot));
    REQUIRE(sources.AddFunction(blend.snapshot));

    const auto translate = [&](ParameterScopeKind scope, Guid layerId) noexcept {
        GraphFixture main(env);
        const LayerSpec specs[] = {{LayerParameter, Guid{}}, {LayerParameter, BlendTop}};
        EmitBaseColor(main, AddAttributeLayers(main, specs));
        MaterialStaticParameterValue value;
        value.parameterId = SwitchId;
        value.kind = MaterialStaticParameterKind::Bool;
        value.value = false;
        value.scope = scope;
        value.layer = layerId;
        MaterialTranslationInput input{main.document, env.catalog, env.names,
                                       Traits(),      TestAssetId, {}};
        input.sources = &sources;
        input.staticParameters = Span<const MaterialStaticParameterValue>(&value, 1);
        MaterialTranslation out(env.allocator);
        if (!TranslateMaterial(env.allocator, input, out) || !out.succeeded) {
            return -1.0f;
        }

        return EmissiveConstant(out);
    };

    // FillLayers는 layerId를 (LayerIdHigh, 1부터)로 준다 — 위 레이어는 2다.
    CHECK(LayersNear(translate(ParameterScopeKind::Layer, Guid{LayerIdHigh, 2}), 0.75f));
    CHECK(LayersNear(translate(ParameterScopeKind::Layer, Guid{LayerIdHigh, 1}), 0.25f));
    CHECK(LayersNear(translate(ParameterScopeKind::LayerBlend, Guid{LayerIdHigh, 2}), 0.25f));
    CHECK(LayersNear(translate(ParameterScopeKind::Global, Guid{}), 0.25f));
}

// 레이어 인스턴스(12.10절 MS7b·MS7a 6항): 레이어 자리의 함수 인스턴스 override가 레이어 안 파라미터
// 기본값을 덮고(MS6c 호출 스택 조회), 레이어 scope 파라미터의 소유는 기반 함수다(F를 FI(F)로 바꿔도
// 머티리얼 인스턴스 override 키가 남는다).
TEST(MaterialLayers_LayerInstanceOverride) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr Guid LayerInstanceId{LayerAssetHigh, 8};
    constexpr float OverrideValue = 0.875f;
    FunctionFixture instance(env, LayerInstanceId, "ParameterizedInstance");
    instance.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid make = instance.graph.Add("Material.MakeAttributes");
    instance.graph.Connect(AddScalarParameter(instance.graph, LayerParameterId, "P", false),
                           "Result", make, "BaseColor");
    const Guid output = AddLayerOutput(instance.graph, LayerOutputId);
    instance.graph.Connect(make, "Result", output, "A");
    MaterialFunctionParameterOverride scalar;
    scalar.parameterId = LayerParameterId;
    scalar.type = MaterialParameterType::Scalar;
    scalar.values[0] = OverrideValue;
    instance.snapshot.overrides = Span<const MaterialFunctionParameterOverride>(&scalar, 1);
    instance.snapshot.baseAsset = LayerParameter;
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(instance.snapshot));
    GraphFixture main(env);
    const LayerSpec specs[] = {{LayerInstanceId, Guid{}}};
    EmitBaseColor(main, AddAttributeLayers(main, specs));
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Parameters().Size() == 1);
    CHECK(out.module.Parameters()[0].defaults[0] == static_cast<double>(OverrideValue));
    const IrParameterOrigin* origin = out.module.FindParameterOrigin(out.module.Parameters()[0].id);
    REQUIRE(origin != nullptr);
    CHECK(origin->scope == ParameterScopeKind::Layer);
    CHECK(origin->owner == LayerParameter);
    CHECK(origin->overrideFunction == LayerInstanceId);
}

// 보통 호출로 써도 용도 Layer 함수의 입출력 규칙을 본다(UE ValidateFunctionUsage).
TEST(MaterialLayers_FunctionUsage) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, LayerLow, "TwoInputs");
    function.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid first =
        AddFunctionInput(function.graph, LayerInputId, FunctionInputType::MaterialAttributes);
    AddFunctionInput(function.graph, LayerInputSecondId, FunctionInputType::MaterialAttributes);
    const Guid output = AddLayerOutput(function.graph, LayerOutputId);
    function.graph.Connect(first, "Result", output, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    GraphFixture main(env);
    const Guid outputs[] = {LayerOutputId};
    const Guid call = AddCall(main, LayerLow, {}, outputs);
    const Guid breaker = main.Add("Material.BreakAttributes");
    main.Connect(call, PinKey(env, LayerOutputId), breaker, "MaterialAttributes");
    EmitEmissive(main, breaker, "BaseColor");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::LayerStackRule, call));
    // UE는 함수 스택 안에서 낸다(경로에 그 함수 이름 — ME:14258).
    CHECK(
        HasMessageAt(out, call,
                     "(Function TwoInputs) LayerValidation:Layer TwoInputs: can only have up to 1 "
                     "Material Attributes type output node. It has 2"));
    // 함수 전체의 잘못이라 노드가 없다.
    REQUIRE(out.innerSites.Size() == 1);
    CHECK((out.innerSites[0].site == MaterialInnerSite{LayerLow, Guid{}}));
}

// LayerStack: 혼합이 없으면 위 레이어의 MaterialAttributes 입력에 아래 레이어 결과를 잇는다.
TEST(MaterialLayers_LayerStack) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture low(env, LayerLow, "Low");
    BuildConstantLayer(low, 0.2f);
    FunctionFixture pass(env, LayerPass, "Pass");
    BuildPassLayer(pass);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(low.snapshot));
    REQUIRE(sources.AddFunction(pass.snapshot));
    const Guid available[] = {LayerLow, LayerPass};
    GraphFixture main(env);
    const LayerSpec specs[] = {{LayerLow, Guid{}}, {LayerPass, Guid{}}};
    EmitBaseColor(main, AddLayerStack(main, specs, available, {}));
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    REQUIRE(out.succeeded);
    CHECK(LayersNear(EmissiveConstant(out), 0.2f));
}

// LayerStack 검사: 목록 밖 레이어, 연결되지 않은 layerInputs, 용도가 다른 쓸 수 있는 혼합.
TEST(MaterialLayers_LayerStackValidation) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture low(env, LayerLow, "Low");
    BuildConstantLayer(low, 0.2f);
    FunctionFixture plain(env, BlendTop, "Plain");
    BuildBlend(plain, true);
    plain.snapshot.usage = MaterialFunctionUsage::General;
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(low.snapshot));
    REQUIRE(sources.AddFunction(plain.snapshot));
    const LayerSpec specs[] = {{LayerLow, Guid{}}};
    {
        GraphFixture main(env);
        const Guid stack = AddLayerStack(main, specs, {}, {});
        EmitBaseColor(main, stack);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasMessageAt(out, stack,
                           "LayerValidation:Layer 0, Low, is not set as an allowed layer in the "
                           "base layer stack node."));
        CHECK(HasMessageAt(out, stack, "Failed to validate layer configuration."));
    }

    {
        GraphFixture main(env);
        const Guid available[] = {LayerLow};
        const StringView inputs[] = {"Tint"};
        const Guid stack = AddLayerStack(main, specs, available, {}, inputs);
        EmitBaseColor(main, stack);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasMessageAt(out, stack,
                           "LayerValidation:LayerStack \"Tint (Vector3)\" input pin must be "
                           "connected."));
    }

    {
        GraphFixture main(env);
        const Guid available[] = {LayerLow};
        const Guid blends[] = {BlendTop};
        const Guid stack = AddLayerStack(main, specs, available, blends);
        EmitBaseColor(main, stack);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasMessageAt(out, stack,
                           "LayerValidation:Function Plain: function usage is not set for use as "
                           "a blend."));
        CHECK(HasMessageAt(out, stack,
                           "LayerValidation:LayerStack Available Layers/Blends contain invalid "
                           "functions."));
    }
}

// MaterialSample로 펼친 머티리얼 안 레이어 노드의 진단은 주 그래프의 MaterialSample 위치다.
TEST(MaterialLayers_SampleOwnedLayers) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture referenced(env);
    const LayerSpec specs[] = {{Guid{LayerAssetHigh, 99}, Guid{}}};
    EmitBaseColor(referenced, AddAttributeLayers(referenced, specs));
    MaterialGraphSnapshot snapshot;
    snapshot.asset = Guid{LayerAssetHigh, 50};
    snapshot.name = "M";
    snapshot.document = &referenced.document;
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddMaterial(snapshot));
    GraphFixture main(env);
    MaterialSampleProperties properties;
    properties.materialReference.assetId = AssetId{snapshot.asset};
    const Guid sample = main.Add("Material.MaterialSample", env.Save(properties));
    main.Connect(sample, "Front Material", OutputNodeId, "Surface");
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    CHECK(!out.succeeded);
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, sample));
    CHECK(HasMessageAt(out, sample, "(Function M) Material function asset is not available"));
}

// 가운데 불투명 레이어(혼합 없음)는 다음 혼합의 아래 입력이 된다. relevance가 없는 혼합 입력은 정렬
// 순 첫째가 아래다(같은 입력을 두 번 고르지 않는다).
TEST(MaterialLayers_ChainRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture low(env, LayerLow, "Low");
    BuildConstantLayer(low, 0.2f);
    FunctionFixture middle(env, LayerPass, "Middle");
    BuildConstantLayer(middle, 0.5f);
    FunctionFixture high(env, LayerHigh, "High");
    BuildConstantLayer(high, 0.8f);
    FunctionFixture keepBottom(env, BlendBottom, "KeepBottom");
    BuildBlend(keepBottom, false);
    FunctionFixture general(env, BlendTop, "General");
    general.snapshot.usage = MaterialFunctionUsage::LayerBlend;
    const Guid first =
        AddBlendInput(general.graph, LayerInputId, BlendInputRelevance::General, 0, "First");
    AddBlendInput(general.graph, LayerInputSecondId, BlendInputRelevance::General, 1, "Second");
    const Guid generalOutput = AddLayerOutput(general.graph, LayerOutputId);
    general.graph.Connect(first, "Result", generalOutput, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(low.snapshot));
    REQUIRE(sources.AddFunction(middle.snapshot));
    REQUIRE(sources.AddFunction(high.snapshot));
    REQUIRE(sources.AddFunction(keepBottom.snapshot));
    REQUIRE(sources.AddFunction(general.snapshot));
    {
        GraphFixture main(env);
        const LayerSpec specs[] = {
            {LayerLow, Guid{}}, {LayerPass, Guid{}}, {LayerHigh, BlendBottom}};
        EmitBaseColor(main, AddAttributeLayers(main, specs));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(LayersNear(EmissiveConstant(out), 0.5f));
    }

    {
        GraphFixture main(env);
        const LayerSpec specs[] = {{LayerLow, Guid{}}, {LayerHigh, BlendTop}};
        EmitBaseColor(main, AddAttributeLayers(main, specs));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(LayersNear(EmissiveConstant(out), 0.2f));
    }
}

// AttributeLayers 검사 문구 나머지(UE 그대로)와 레이어 수 상한이다.
TEST(MaterialLayers_MoreValidation) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture two(env, LayerLow, "Two");
    BuildConstantLayer(two, 0.2f);
    AddFunctionInput(two.graph, LayerInputId, FunctionInputType::MaterialAttributes);
    AddFunctionInput(two.graph, LayerInputSecondId, FunctionInputType::Scalar);
    FunctionFixture high(env, LayerHigh, "High");
    BuildConstantLayer(high, 0.8f);
    FunctionFixture wrongUsage(env, BlendTop, "Wrong");
    BuildBlend(wrongUsage, true);
    wrongUsage.snapshot.usage = MaterialFunctionUsage::Layer;
    FunctionFixture single(env, BlendBottom, "Single");
    single.snapshot.usage = MaterialFunctionUsage::LayerBlend;
    const Guid only = AddBlendInput(single.graph, LayerInputId, BlendInputRelevance::Top, 0, "Top");
    const Guid singleOutput = AddLayerOutput(single.graph, LayerOutputId);
    single.graph.Connect(only, "Result", singleOutput, "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(two.snapshot));
    REQUIRE(sources.AddFunction(high.snapshot));
    REQUIRE(sources.AddFunction(wrongUsage.snapshot));
    REQUIRE(sources.AddFunction(single.snapshot));
    const struct {
        LayerSpec specs[2];
        usize count;
        StringView message;
    } cases[] = {
        {{{LayerLow, Guid{}}, {}},
         1,
         "LayerValidation:Layer 0, Two, must have one MaterialAttributes input only."},
        {{{LayerHigh, Guid{}}, {LayerHigh, BlendTop}},
         2,
         "LayerValidation:Blend 0, Wrong, not set for layer blend usage."},
        {{{LayerHigh, Guid{}}, {LayerHigh, BlendBottom}},
         2,
         "LayerValidation:Blend 0, Single, must have two MaterialAttributes inputs."},
    };
    for (const auto& item : cases) {
        GraphFixture main(env);
        const Guid layers = AddAttributeLayers(main, Span<const LayerSpec>(item.specs, item.count));
        EmitBaseColor(main, layers);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(!out.succeeded);
        CHECK(HasMessageAt(out, layers, item.message));
    }

    GraphFixture many(env);
    LayerSpec specs[MaxMaterialLayersForTest + 1];
    for (LayerSpec& spec : specs) {
        spec = LayerSpec{LayerHigh, Guid{}};
    }

    const Guid layers = AddAttributeLayers(many, specs);
    EmitBaseColor(many, layers);
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(many, &sources, out));
    CHECK(HasMessageAt(out, layers, "LayerValidation:Material layer count exceeds the limit"));
}

// LayerStack: 혼합 사슬, 개수 문구, layerInputs 배선(레이어 입력), static 노드 검사다.
TEST(MaterialLayers_LayerStackRules) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture low(env, LayerLow, "Low");
    BuildConstantLayer(low, 0.2f);
    FunctionFixture high(env, LayerHigh, "High");
    BuildConstantLayer(high, 0.8f);
    FunctionFixture top(env, BlendTop, "KeepTop");
    BuildBlend(top, true);
    FunctionFixture tinted(env, LayerPass, "Tinted");
    tinted.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid tint = AddFunctionInput(tinted.graph, LayerInputId, FunctionInputType::Vector3,
                                       false, 0.0f, "Tint");
    const Guid make = tinted.graph.Add("Material.MakeAttributes");
    tinted.graph.Connect(tint, "Result", make, "BaseColor");
    const Guid tintedOutput = AddLayerOutput(tinted.graph, LayerOutputId);
    tinted.graph.Connect(make, "Result", tintedOutput, "A");
    FunctionFixture staticLayer(env, LayerParameter, "S");
    BuildConstantLayer(staticLayer, 0.1f);
    staticLayer.graph.Add("Material.StaticBool");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(low.snapshot));
    REQUIRE(sources.AddFunction(high.snapshot));
    REQUIRE(sources.AddFunction(top.snapshot));
    REQUIRE(sources.AddFunction(tinted.snapshot));
    REQUIRE(sources.AddFunction(staticLayer.snapshot));
    const Guid available[] = {LayerLow, LayerHigh};
    const Guid blends[] = {BlendTop};
    {
        GraphFixture main(env);
        const LayerSpec specs[] = {{LayerLow, Guid{}}, {LayerHigh, BlendTop}};
        EmitBaseColor(main, AddLayerStack(main, specs, available, blends));
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        CHECK(LayersNear(EmissiveConstant(out), 0.8f));
    }

    {
        GraphFixture main(env);
        const LayerSpec specs[] = {{LayerLow, Guid{}}, {LayerHigh, BlendTop}, {LayerHigh, Guid{}}};
        const Guid stack = AddLayerStack(main, specs, available, blends);
        EmitBaseColor(main, stack);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasMessageAt(out, stack,
                           "LayerValidation:Invalid number of layers (3) or blends (1) assigned. "
                           "Number of blends must be equal to 0, or 1 less than the number of "
                           "active layers."));
    }

    {
        GraphFixture main(env);
        const Guid tintedAvailable[] = {LayerPass};
        const LayerSpec specs[] = {{LayerPass, Guid{}}};
        const StringView inputs[] = {"tint"};
        const Guid stack = AddLayerStack(main, specs, tintedAvailable, {}, inputs);
        main.Connect(AddConstant(main, 0.6f), "Result", stack, "tint (Vector3)");
        EmitBaseColor(main, stack);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        REQUIRE(out.succeeded);
        // 이름 비교는 대소문자를 무시한다(UE FName).
        CHECK(LayersNear(EmissiveConstant(out), 0.6f));
    }

    {
        GraphFixture main(env);
        const Guid staticAvailable[] = {LayerParameter};
        const LayerSpec specs[] = {{LayerParameter, Guid{}}};
        const Guid stack = AddLayerStack(main, specs, staticAvailable, {});
        EmitBaseColor(main, stack);
        MaterialTranslation out(env.allocator);
        REQUIRE(TranslateWithSources(main, &sources, out));
        CHECK(HasMessageAt(out, stack,
                           "LayerValidation:Function S: cannot contain any static nodes as these "
                           "are incompatible with the layering."));
    }
}

} // namespace material_layers_tests_file
