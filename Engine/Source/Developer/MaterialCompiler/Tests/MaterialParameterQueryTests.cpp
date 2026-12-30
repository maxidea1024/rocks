#include <Base/InitializerList.h>
#include <MaterialCompiler/MaterialListedParameter.h>
#include <MaterialCompiler/MaterialParameterQuery.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/AttributeLayersProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackLayer.h>
#include <MaterialSchema/Nodes/Parameters/StaticBoolParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/StaticBoolParameterProperties.h>
#include <MaterialSchema/Nodes/Parameters/StaticSwitchParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/StaticSwitchParameterProperties.h>

#include "MaterialCollapsedGraphFixture.h"
#include "MaterialFunctionFixture.h"

// 파라미터 모으기 시험이다(Docs/Design/MaterialEditor 15.4절): 함수 호출마다의 줄과 공유 파라미터,
// static 스위치의 두 쪽, 품질 스위치, 레이어와 숨긴 레이어, 구성이 틀린 레이어, 꺼진 핀, 끈 호출,
// 접힌 그래프, 도는 호출, 함수 입력, 이름 있는 재경유, custom 출력, MaterialSample, 함수 인스턴스가
// 덮은 기본값과 static 값, 함수를 보이는 임시 머티리얼, 번역이 남긴 출처와의 일치를 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_parameter_query_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;
using namespace material_collapsed_fixture;

namespace {

constexpr uint64 QueryAssetHigh = 0x5051415353455431ull;
constexpr Guid TintFunction{QueryAssetHigh, 1};
constexpr Guid OuterFunction{QueryAssetHigh, 2};
constexpr Guid SwitchedFunction{QueryAssetHigh, 3};
constexpr Guid LayerFunction{QueryAssetHigh, 4};
constexpr Guid TintInstance{QueryAssetHigh, 5};
constexpr Guid SampledMaterial{QueryAssetHigh, 6};
constexpr Guid BlendFunction{QueryAssetHigh, 7};
constexpr uint64 QueryParameterHigh = 0x5051504152414d31ull;
constexpr Guid TintId{QueryParameterHigh, 1};
constexpr Guid SharedId{QueryParameterHigh, 2};
constexpr Guid SwitchId{QueryParameterHigh, 3};
constexpr Guid WhenOnId{QueryParameterHigh, 4};
constexpr Guid WhenOffId{QueryParameterHigh, 5};
constexpr Guid ConditionId{QueryParameterHigh, 6};
constexpr Guid QueryOutputId{0x50514f5554505554ull, 1};
constexpr Guid QueryInputId{0x5051494e50555431ull, 1};
constexpr Guid QuerySecondInputId{0x5051494e50555431ull, 2};
constexpr Guid QueryGraphId{0x5051475241504831ull, 1};
constexpr uint64 QueryLayerHigh = 0x50514c4159455231ull;

struct ParameterListing {
    explicit ParameterListing(TranslatorEnv& env) noexcept : items(env.allocator) {
    }

    const MaterialListedParameter* Find(Guid parameterId, usize skip = 0) const noexcept {
        for (const MaterialListedParameter& item : items) {
            if (item.origin.parameterId == parameterId && skip-- == 0) {
                return &item;
            }
        }

        return nullptr;
    }

    usize Count(Guid parameterId) const noexcept {
        usize count = 0;
        while (Find(parameterId, count) != nullptr) {
            ++count;
        }

        return count;
    }

    bool Reaches(Guid parameterId, usize skip = 0) const noexcept {
        const MaterialListedParameter* item = Find(parameterId, skip);
        return item != nullptr && item->reachesResult;
    }

    Array<MaterialListedParameter> items;
};

bool ListOf(GraphFixture& main, const MaterialSourceProvider* sources, ParameterListing& out,
            Span<const MaterialStaticParameterValue> statics = {},
            const MaterialTraitsDesc& traits = Traits()) noexcept {
    MaterialTranslationInput input{main.document, main.env.catalog, main.env.names,
                                   traits,        TestAssetId,      {}};
    input.sources = sources;
    input.staticParameters = statics;
    return main.ready && ListMaterialParameters(main.env.allocator, input, out.items).IsOk();
}

// 번역이 남긴 출처마다 같은 키의 닿는 줄이 있는가다.
bool CoversTranslation(GraphFixture& main, const MaterialSourceProvider* sources,
                       const ParameterListing& listing) noexcept {
    MaterialTranslation out(main.env.allocator);
    if (!TranslateWithSources(main, sources, out) || !out.succeeded) {
        return false;
    }

    for (const IrParameterOrigin& origin : out.module.ParameterOrigins()) {
        bool isListed = false;
        for (const MaterialListedParameter& item : listing.items) {
            isListed = isListed ||
                       (item.reachesResult && item.origin.identity == origin.identity &&
                        item.origin.owner == origin.owner &&
                        item.origin.parameterId == origin.parameterId &&
                        item.origin.scope == origin.scope && item.origin.layer == origin.layer &&
                        item.origin.name.View() == origin.name.View() &&
                        SameMaterialCallPath(item.origin.callPath.View(), origin.callPath.View()));
        }

        if (!isListed) {
            return false;
        }
    }

    return !out.module.ParameterOrigins().IsEmpty();
}

// Tint 파라미터와 공유 파라미터를 곱해 내보내는 함수다.
void BuildTint(FunctionFixture& function) noexcept {
    const Guid multiply = function.graph.Add("Material.Multiply");
    function.graph.Connect(AddScalarParameter(function.graph, TintId, "Tint", false), "Result",
                           multiply, "A");
    function.graph.Connect(AddScalarParameter(function.graph, SharedId, "Common", true), "Result",
                           multiply, "B");
    function.graph.Connect(multiply, "Result", AddFunctionOutput(function.graph, QueryOutputId),
                           "A");
}

// 두 호출의 합을 emissive로 낸다. first와 second는 부를 함수다.
void EmitTwoCalls(GraphFixture& main, Guid first, Guid second, Guid (&calls)[2]) noexcept {
    const Guid outputs[] = {QueryOutputId};
    calls[0] = AddCall(main, first, {}, outputs);
    calls[1] = AddCall(main, second, {}, outputs);
    const Guid add = main.Add("Material.Add");
    const StringView pin = PinKey(main.env, QueryOutputId);
    main.Connect(calls[0], pin, add, "A");
    main.Connect(calls[1], pin, add, "B");
    EmitEmissive(main, add, "Result");
}

// SwitchId 스위치가 WhenOn과 WhenOff 가운데 하나를 내는 노드다.
Guid AddSwitch(GraphFixture& fixture, bool isOn) noexcept {
    StaticSwitchParameterProperties flag;
    flag.parameterName = fixture.env.Intern("Use On");
    flag.parameterId = SwitchId;
    flag.defaultValue = isOn;
    const Guid node = fixture.Add("Material.StaticSwitchParameter", fixture.env.Save(flag));
    fixture.Connect(AddScalarParameter(fixture, WhenOnId, "When On", false), "Result", node, "A");
    fixture.Connect(AddScalarParameter(fixture, WhenOffId, "When Off", false), "Result", node, "B");
    return node;
}

struct LayerSpec {
    uint64 id = 0;
    bool isVisible = true;
    // 혼합 함수다(없으면 불투명 레이어).
    Guid blend{};
};

Guid AddLayers(GraphFixture& fixture, Span<const LayerSpec> layers) noexcept {
    AttributeLayersProperties properties(fixture.env.allocator);
    for (const LayerSpec& spec : layers) {
        LayerStackLayer layer(fixture.env.allocator);
        layer.layerId = Guid{QueryLayerHigh, spec.id};
        layer.layer.assetId = AssetId{LayerFunction};
        layer.blend.assetId = AssetId{spec.blend};
        layer.visible = spec.isVisible;
        fixture.ready =
            properties.defaultLayers.layers.TryPushBack(Move(layer)).IsOk() && fixture.ready;
    }

    return fixture.Add("Material.AttributeLayers", fixture.env.Save(properties));
}

// 레이어 노드를 emissive에 잇는다(속성을 풀어 BaseColor를 쓴다).
Guid EmitLayers(GraphFixture& main, Span<const LayerSpec> layers) noexcept {
    const Guid node = AddLayers(main, layers);
    const Guid breaker = main.Add("Material.BreakAttributes");
    main.Connect(node, "Result", breaker, "MaterialAttributes");
    EmitEmissive(main, breaker, "BaseColor");
    return node;
}

// Tint 파라미터를 BaseColor로 내는 레이어 함수다.
void BuildLayer(FunctionFixture& layer) noexcept {
    layer.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid make = layer.graph.Add("Material.MakeAttributes");
    layer.graph.Connect(AddScalarParameter(layer.graph, TintId, "Tint", false), "Result", make,
                        "BaseColor");
    layer.graph.Connect(make, "Result", AddLayerOutput(layer.graph, QueryOutputId), "A");
}

void Disable(GraphFixture& fixture, Guid node) noexcept {
    nodegraph::GraphNode* found = fixture.Find(node);
    fixture.ready = found != nullptr && fixture.ready;
    if (found != nullptr) {
        found->enableState = nodegraph::NodeEnableState::Disabled;
    }
}

} // namespace

// 함수 안의 파라미터는 호출마다 하나이고, 공유 파라미터는 하나다. 출처는 번역과 같다.
TEST(MaterialParameterQuery_OnePerCall) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture tint(env, TintFunction, "Tinted");
    BuildTint(tint);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(tint.snapshot));
    GraphFixture main(env);
    Guid calls[2];
    EmitTwoCalls(main, TintFunction, TintFunction, calls);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    REQUIRE(listing.Count(TintId) == 2);
    CHECK(listing.Count(SharedId) == 1);
    CHECK(listing.items.Size() == 3);
    for (usize index = 0; index < 2; ++index) {
        const MaterialListedParameter& item = *listing.Find(TintId, index);
        CHECK(item.origin.owner == TintFunction);
        CHECK(item.origin.scope == ParameterScopeKind::FunctionCall);
        REQUIRE(item.origin.callPath.Size() == 1);
        CHECK(item.origin.callPath[0] == calls[index]);
        REQUIRE(item.calls.Size() == 1);
        CHECK(item.calls[0].View() == StringView("Tinted"));
        CHECK(item.reachesResult);
        REQUIRE(item.node != nullptr);
        CHECK(item.node == tint.graph.Find(item.node->id));
    }

    const MaterialListedParameter& shared = *listing.Find(SharedId);
    CHECK(shared.origin.scope == ParameterScopeKind::Global);
    CHECK(shared.origin.callPath.IsEmpty());
    CHECK(shared.reachesResult);
    CHECK(CoversTranslation(main, &sources, listing));
}

// 함수가 부른 함수의 경로와 이름은 바깥부터다. 부르기만 하고 잇지 않은 호출은 닿지 않는다.
TEST(MaterialParameterQuery_NestedCalls) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture tint(env, TintFunction, "Tinted");
    BuildTint(tint);
    FunctionFixture outer(env, OuterFunction, "Outer");
    const Guid outputs[] = {QueryOutputId};
    const StringView pin = PinKey(env, QueryOutputId);
    const Guid inner = AddCall(outer.graph, TintFunction, {}, outputs);
    outer.graph.Connect(inner, pin, AddFunctionOutput(outer.graph, QueryOutputId), "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(tint.snapshot));
    REQUIRE(sources.AddFunction(outer.snapshot));
    GraphFixture main(env);
    const Guid call = AddCall(main, OuterFunction, {}, outputs);
    EmitEmissive(main, call, pin);
    (void)AddCall(main, TintFunction, {}, outputs);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    REQUIRE(listing.Count(TintId) == 2);
    const bool isNestedFirst = listing.Find(TintId)->origin.callPath.Size() == 2;
    const MaterialListedParameter& nested = *listing.Find(TintId, isNestedFirst ? 0 : 1);
    const MaterialListedParameter& loose = *listing.Find(TintId, isNestedFirst ? 1 : 0);
    REQUIRE(nested.origin.callPath.Size() == 2);
    CHECK(nested.origin.callPath[0] == call);
    CHECK(nested.origin.callPath[1] == inner);
    REQUIRE(nested.calls.Size() == 2);
    CHECK(nested.calls[0].View() == StringView("Outer"));
    CHECK(nested.calls[1].View() == StringView("Tinted"));
    CHECK(nested.reachesResult);
    CHECK(loose.origin.callPath.Size() == 1);
    CHECK(!loose.reachesResult);
    CHECK(CoversTranslation(main, &sources, listing));
}

// static 스위치는 지금 값의 쪽만 닿는다. 인스턴스가 준 값이 노드의 기본값보다 먼저다. 스위치
// 자신은 늘 닿는다.
TEST(MaterialParameterQuery_StaticSwitchParameter) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    EmitEmissive(main, AddSwitch(main, true), "Result");
    ParameterListing defaults(env);
    REQUIRE(ListOf(main, nullptr, defaults));
    CHECK(defaults.items.Size() == 3);
    CHECK(defaults.Reaches(SwitchId));
    CHECK(defaults.Reaches(WhenOnId));
    CHECK(!defaults.Reaches(WhenOffId));

    MaterialStaticParameterValue value;
    value.parameterId = SwitchId;
    value.value = false;
    ParameterListing overridden(env);
    REQUIRE(ListOf(main, nullptr, overridden, Span<const MaterialStaticParameterValue>(&value, 1)));
    CHECK(overridden.items.Size() == 3);
    CHECK(overridden.Reaches(SwitchId));
    CHECK(!overridden.Reaches(WhenOnId));
    CHECK(overridden.Reaches(WhenOffId));
}

// StaticSwitch는 Value로 들어온 static 값을 따른다. Value가 오류면 두 쪽 다 닿는다. 그 파라미터도
// 닿는다.
TEST(MaterialParameterQuery_StaticSwitchValue) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto list = [&](bool isStatic, ParameterListing& out) noexcept {
        GraphFixture main(env);
        const Guid node = main.Add("Material.StaticSwitch");
        main.Connect(AddScalarParameter(main, WhenOnId, "When On", false), "Result", node, "A");
        main.Connect(AddScalarParameter(main, WhenOffId, "When Off", false), "Result", node, "B");
        if (isStatic) {
            StaticBoolParameterProperties flag;
            flag.parameterName = env.Intern("Condition");
            flag.parameterId = ConditionId;
            flag.defaultValue = true;
            main.Connect(main.Add("Material.StaticBoolParameter", env.Save(flag)), "Result", node,
                         "Value");
        } else {
            main.Connect(AddScalarParameter(main, ConditionId, "Condition", false), "Result", node,
                         "Value");
        }

        EmitEmissive(main, node, "Result");
        return ListOf(main, nullptr, out);
    };

    ParameterListing known(env);
    REQUIRE(list(true, known));
    CHECK(known.Reaches(ConditionId));
    CHECK(known.Reaches(WhenOnId));
    CHECK(!known.Reaches(WhenOffId));
    ParameterListing unknown(env);
    REQUIRE(list(false, unknown));
    CHECK(unknown.Reaches(ConditionId));
    CHECK(unknown.Reaches(WhenOnId));
    CHECK(unknown.Reaches(WhenOffId));
}

// 함수 안의 static 파라미터는 두 번 불러도 한 줄이다(값이 호출 위치를 가리지 않는다).
TEST(MaterialParameterQuery_StaticIgnoresCalls) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture switched(env, SwitchedFunction, "Switched");
    switched.graph.Connect(AddSwitch(switched.graph, true), "Result",
                           AddFunctionOutput(switched.graph, QueryOutputId), "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(switched.snapshot));
    GraphFixture main(env);
    Guid calls[2];
    EmitTwoCalls(main, SwitchedFunction, SwitchedFunction, calls);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    REQUIRE(listing.Count(SwitchId) == 1);
    const MaterialListedParameter& item = *listing.Find(SwitchId);
    CHECK(item.origin.scope == ParameterScopeKind::Global);
    CHECK(item.origin.callPath.IsEmpty());
    CHECK(item.origin.owner == SwitchedFunction);
    CHECK(item.reachesResult);
    CHECK(listing.Count(WhenOnId) == 2);
    CHECK(listing.Reaches(WhenOnId, 0));
    CHECK(listing.Reaches(WhenOnId, 1));
    CHECK(!listing.Reaches(WhenOffId, 0));
}

// 품질 스위치는 고르는 쪽이 대상마다 다르므로 모든 쪽이 닿는다.
TEST(MaterialParameterQuery_QualitySwitchReachesAll) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    const Guid node = main.Add("Material.QualitySwitch");
    main.Connect(AddScalarParameter(main, WhenOnId, "Default", false), "Result", node, "Default");
    main.Connect(AddScalarParameter(main, WhenOffId, "Low", false), "Result", node, "Low");
    EmitEmissive(main, node, "Result");
    ParameterListing listing(env);
    REQUIRE(ListOf(main, nullptr, listing));
    CHECK(listing.Reaches(WhenOnId));
    CHECK(listing.Reaches(WhenOffId));
}

// 레이어마다 하나이고, 숨긴 레이어의 것은 닿지 않는다.
TEST(MaterialParameterQuery_Layers) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture layer(env, LayerFunction, "Paint");
    BuildLayer(layer);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(layer.snapshot));
    GraphFixture main(env);
    const LayerSpec layers[] = {{.id = 1}, {.id = 2, .isVisible = false}};
    (void)EmitLayers(main, layers);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    REQUIRE(listing.Count(TintId) == 2);
    for (usize index = 0; index < 2; ++index) {
        const MaterialListedParameter& item = *listing.Find(TintId, index);
        CHECK(item.origin.scope == ParameterScopeKind::Layer);
        CHECK(item.origin.layer.high == QueryLayerHigh);
        CHECK(item.reachesResult == (item.origin.layer.low == 1));
        REQUIRE(item.calls.Size() == 1);
        CHECK(item.calls[0].View() == StringView("Paint"));
    }

    CHECK(CoversTranslation(main, &sources, listing));
}

// 구성이 틀린 레이어 노드에서도 파라미터가 빠지지 않고, 무엇이 닿을지 모르므로 모두 닿는다. 그
// 입력에 이은 것도 닿는다.
TEST(MaterialParameterQuery_InvalidLayers) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture layer(env, LayerFunction, "Paint");
    BuildLayer(layer);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(layer.snapshot));
    // 앞은 layerId가 겹친다(한 줄이다). 뒤는 맨 아래 레이어만 숨겨 혼합의 수가 맞지 않는다.
    const LayerSpec repeated[] = {{.id = 1}, {.id = 1}};
    const LayerSpec hidden[] = {{.id = 1, .isVisible = false}, {.id = 2}};
    const struct {
        Span<const LayerSpec> layers;
        usize expected;
    } cases[] = {{Span<const LayerSpec>(repeated), 1}, {Span<const LayerSpec>(hidden), 2}};
    for (const auto& item : cases) {
        GraphFixture main(env);
        const Guid node = EmitLayers(main, item.layers);
        const Guid make = main.Add("Material.MakeAttributes");
        main.Connect(AddScalarParameter(main, SharedId, "Below", false), "Result", make,
                     "Roughness");
        main.Connect(make, "Result", node, "Input");
        ParameterListing listing(env);
        REQUIRE(ListOf(main, &sources, listing));
        REQUIRE(listing.Count(TintId) == item.expected);
        for (usize index = 0; index < item.expected; ++index) {
            CHECK(listing.Reaches(TintId, index));
        }

        CHECK(listing.Reaches(SharedId));
    }
}

// 혼합 함수의 파라미터는 레이어의 것과 다른 scope다. 숨긴 레이어의 혼합도 목록에 있다.
TEST(MaterialParameterQuery_LayerBlend) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture layer(env, LayerFunction, "Paint");
    BuildLayer(layer);
    FunctionFixture blend(env, BlendFunction, "Mix");
    BuildLayer(blend);
    blend.snapshot.usage = MaterialFunctionUsage::LayerBlend;
    // 혼합 함수의 입력은 둘이다. 수가 틀리면 레이어 스택이 잘못된 것이라 모두 닿는 것으로 본다.
    (void)AddFunctionInput(blend.graph, QueryInputId, FunctionInputType::MaterialAttributes);
    (void)AddFunctionInput(blend.graph, QuerySecondInputId, FunctionInputType::MaterialAttributes);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(layer.snapshot));
    REQUIRE(sources.AddFunction(blend.snapshot));
    GraphFixture main(env);
    const LayerSpec layers[] = {{.id = 1, .blend = BlendFunction},
                                {.id = 2, .isVisible = false, .blend = BlendFunction}};
    (void)EmitLayers(main, layers);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    // 맨 아래 레이어의 혼합은 쓰이지 않는다.
    REQUIRE(listing.Count(TintId) == 3);
    usize blends = 0;
    for (const MaterialListedParameter& item : listing.items) {
        if (item.origin.scope == ParameterScopeKind::LayerBlend) {
            ++blends;
            CHECK(item.origin.owner == BlendFunction);
            CHECK(item.origin.layer.low == 2);
            CHECK(!item.reachesResult);
        }
    }

    CHECK(blends == 1);
}

// 끈 호출 안의 파라미터도 목록에 있고 닿지 않는다.
TEST(MaterialParameterQuery_DisabledCall) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture tint(env, TintFunction, "Tinted");
    BuildTint(tint);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(tint.snapshot));
    GraphFixture main(env);
    Guid calls[2];
    EmitTwoCalls(main, TintFunction, TintFunction, calls);
    Disable(main, calls[0]);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    REQUIRE(listing.Count(TintId) == 2);
    for (usize index = 0; index < 2; ++index) {
        const MaterialListedParameter& item = *listing.Find(TintId, index);
        REQUIRE(item.origin.callPath.Size() == 1);
        CHECK(item.reachesResult == (item.origin.callPath[0] == calls[1]));
    }

    CHECK(listing.Reaches(SharedId));
}

// 호출 노드의 핀 사본이 함수와 어긋나도(번역은 없어진 입력의 연결을 경고한다) 함수 안의 파라미터가
// 나오고 닿는다.
TEST(MaterialParameterQuery_StaleCallPins) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture tint(env, TintFunction, "Tinted");
    BuildTint(tint);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(tint.snapshot));
    GraphFixture main(env);
    const Guid inputs[] = {QueryInputId};
    const Guid outputs[] = {QueryOutputId};
    const Guid call = AddCall(main, TintFunction, inputs, outputs);
    main.Connect(AddConstant(main, 0.5f), "Result", call, PinKey(env, QueryInputId));
    EmitEmissive(main, call, PinKey(env, QueryOutputId));
    MaterialTranslation out(env.allocator);
    REQUIRE(TranslateWithSources(main, &sources, out));
    CHECK(out.succeeded);
    CHECK(HasMessageAt(out, call, "Function (Tinted) no longer has the input 'In'."));
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    CHECK(listing.Reaches(TintId));
    CHECK(listing.Reaches(SharedId));
}

// 접힌 그래프 안의 파라미터다. 이은 것은 닿는다. 접힌 노드는 끌 수 없으므로, 꺼져 있으면 풀지
// 못하는 그래프다(모두 닿는 것으로 본다).
TEST(MaterialParameterQuery_CollapsedGraph) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (const bool isDisabled : {false, true}) {
        GraphFixture main(env);
        const Collapsed collapsed = AddCollapsed(main, 0, QueryGraphId);
        ScalarParameterProperties properties;
        properties.parameterName = env.Intern("Tint");
        properties.parameterId = TintId;
        const Guid inside =
            AddNodeTo(main, collapsed.graphIndex, "Material.ScalarParameter", env.Save(properties));
        ConnectIn(main, collapsed.graphIndex, inside, "Result", collapsed.output, OutKey);
        EmitEmissive(main, collapsed.node, OutKey);
        if (isDisabled) {
            Disable(main, collapsed.node);
        }

        ParameterListing listing(env);
        REQUIRE(ListOf(main, nullptr, listing));
        REQUIRE(listing.Count(TintId) == 1);
        CHECK(listing.Reaches(TintId));
        CHECK(listing.Find(TintId)->node->id == inside);
    }
}

// 접힌 그래프를 풀지 못하면(입력 하나에 간선이 둘) 안의 파라미터도 나오고 모두 닿는 것으로 본다.
TEST(MaterialParameterQuery_BrokenCollapsedGraph) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    const Collapsed collapsed = AddCollapsed(main, 0, QueryGraphId);
    ScalarParameterProperties properties;
    properties.parameterName = env.Intern("Tint");
    properties.parameterId = TintId;
    ConnectIn(
        main, collapsed.graphIndex,
        AddNodeTo(main, collapsed.graphIndex, "Material.ScalarParameter", env.Save(properties)),
        "Result", collapsed.output, OutKey);
    const Guid below = AddScalarParameter(main, SharedId, "Below", false);
    main.Connect(below, "Result", collapsed.node, InKey);
    main.Connect(below, "Result", collapsed.node, InKey);
    EmitEmissive(main, collapsed.node, OutKey);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, nullptr, listing));
    CHECK(listing.Reaches(TintId));
    CHECK(listing.Reaches(SharedId));
}

// 함수 입력은 이었으면 그 값만 쓴다. Preview에 이은 파라미터는 입력을 잇지 않았을 때만 닿는다. 끈
// 입력은 아무것도 읽지 않는다.
TEST(MaterialParameterQuery_FunctionInput) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        bool isConnected;
        bool isDisabled;
        bool reachesArgument;
        bool reachesPreview;
    } cases[] = {
        {true, false, true, false}, {false, false, false, true}, {true, true, false, false}};
    for (const auto& item : cases) {
        FunctionFixture function(env, OuterFunction, "Outer");
        const Guid input =
            AddFunctionInput(function.graph, QueryInputId, FunctionInputType::Scalar, true);
        function.graph.Connect(AddScalarParameter(function.graph, TintId, "Fallback", false),
                               "Result", input, "Preview");
        function.graph.Connect(input, "Result", AddFunctionOutput(function.graph, QueryOutputId),
                               "A");
        if (item.isDisabled) {
            Disable(function.graph, input);
        }

        MemorySources sources(env.allocator);
        REQUIRE(sources.AddFunction(function.snapshot));
        GraphFixture main(env);
        const Guid inputs[] = {QueryInputId};
        const Guid outputs[] = {QueryOutputId};
        const Guid call = AddCall(main, OuterFunction, inputs, outputs);
        const Guid argument = AddScalarParameter(main, SharedId, "Argument", false);
        if (item.isConnected) {
            main.Connect(argument, "Result", call, PinKey(env, QueryInputId));
        }

        EmitEmissive(main, call, PinKey(env, QueryOutputId));
        ParameterListing listing(env);
        REQUIRE(ListOf(main, &sources, listing));
        CHECK(listing.items.Size() == 2);
        CHECK(listing.Reaches(SharedId) == item.reachesArgument);
        CHECK(listing.Reaches(TintId) == item.reachesPreview);
    }
}

// 이름 있는 재경유의 사용 노드는 선언의 입력에 닿는다. 끈 사용 노드는 닿지 않는다.
TEST(MaterialParameterQuery_NamedReroute) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (const bool isDisabled : {false, true}) {
        GraphFixture main(env);
        const Guid declaration = main.Add("Material.NamedRerouteDeclaration");
        main.Connect(AddScalarParameter(main, TintId, "Tint", false), "Result", declaration,
                     "Input");
        NamedRerouteUsageProperties properties;
        properties.declaration = declaration;
        const Guid usage = main.Add("Material.NamedRerouteUsage", env.Save(properties));
        EmitEmissive(main, usage, "Result");
        if (isDisabled) {
            Disable(main, usage);
        }

        ParameterListing listing(env);
        REQUIRE(ListOf(main, nullptr, listing));
        CHECK(listing.Count(TintId) == 1);
        CHECK(listing.Reaches(TintId) == !isDisabled);
    }
}

// custom 출력 노드에 이은 것도 닿는다.
TEST(MaterialParameterQuery_CustomOutput) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    main.Connect(AddScalarParameter(main, TintId, "Tint", false), "Result",
                 main.Add("Material.TangentOutput"), "Input");
    ParameterListing listing(env);
    REQUIRE(ListOf(main, nullptr, listing));
    CHECK(listing.Reaches(TintId));
}

// MaterialSample은 그 머티리얼의 파라미터를 호출마다 낸다. static 값은 그 머티리얼의 것이라 없다.
TEST(MaterialParameterQuery_MaterialSample) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture sampled(env);
    EmitEmissive(sampled, AddSwitch(sampled, true), "Result");
    MaterialGraphSnapshot snapshot;
    snapshot.asset = SampledMaterial;
    snapshot.name = "Sampled";
    snapshot.document = &sampled.document;
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddMaterial(snapshot));
    GraphFixture main(env);
    MaterialSampleProperties properties;
    properties.materialReference.assetId = AssetId{SampledMaterial};
    const Guid sample = main.Add("Material.MaterialSample", env.Save(properties));
    main.Connect(sample, "Front Material", OutputNodeId, "Surface");
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    CHECK(listing.Count(SwitchId) == 0);
    REQUIRE(listing.Count(WhenOnId) == 1);
    const MaterialListedParameter& item = *listing.Find(WhenOnId);
    CHECK(item.origin.owner == SampledMaterial);
    REQUIRE(item.origin.callPath.Size() == 1);
    CHECK(item.origin.callPath[0] == sample);
    CHECK(item.reachesResult);
    CHECK(listing.Count(WhenOffId) == 1);
    CHECK(!listing.Reaches(WhenOffId));
    CHECK(CoversTranslation(main, &sources, listing));
}

// 키가 같은 노드가 둘이면 닿는 노드의 것을 낸다. 함수와 그 인스턴스의 static 파라미터는 키가 같다.
TEST(MaterialParameterQuery_PrefersTheReachedNode) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture switched(env, SwitchedFunction, "Switched");
    switched.graph.Connect(AddSwitch(switched.graph, true), "Result",
                           AddFunctionOutput(switched.graph, QueryOutputId), "A");
    FunctionFixture instance(env, TintInstance, "Switched Off");
    instance.graph.Connect(AddSwitch(instance.graph, true), "Result",
                           AddFunctionOutput(instance.graph, QueryOutputId), "A");
    MaterialFunctionParameterOverride off;
    off.parameterId = SwitchId;
    off.type = MaterialParameterType::StaticSwitch;
    instance.snapshot.overrides = Span<const MaterialFunctionParameterOverride>(&off, 1);
    instance.snapshot.baseAsset = SwitchedFunction;
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(switched.snapshot));
    REQUIRE(sources.AddFunction(instance.snapshot));
    GraphFixture main(env);
    const Guid outputs[] = {QueryOutputId};
    (void)AddCall(main, SwitchedFunction, {}, outputs);
    EmitEmissive(main, AddCall(main, TintInstance, {}, outputs), PinKey(env, QueryOutputId));
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    REQUIRE(listing.Count(SwitchId) == 1);
    const MaterialListedParameter& item = *listing.Find(SwitchId);
    CHECK(item.reachesResult);
    CHECK(item.functionOverride == &off);
    REQUIRE(item.calls.Size() == 1);
    CHECK(item.calls[0].View() == StringView("Switched Off"));
}

// 지금 블렌드 모드에서 꺼진 핀에 이은 것은 닿지 않는다.
TEST(MaterialParameterQuery_InactivePin) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    main.Connect(AddScalarParameter(main, TintId, "Cutout", false), "Result", OutputNodeId,
                 "OpacityMask");
    ParameterListing opaque(env);
    REQUIRE(ListOf(main, nullptr, opaque));
    REQUIRE(opaque.items.Size() == 1);
    CHECK(!opaque.Reaches(TintId));
    ParameterListing masked(env);
    REQUIRE(ListOf(main, nullptr, masked, {}, Traits(BlendMode::Masked)));
    CHECK(masked.Reaches(TintId));
}

// 끈 노드의 값은 결과에 닿지 않는다. 이름이 없는 파라미터는 목록에 없다.
TEST(MaterialParameterQuery_DisabledAndUnnamed) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    const Guid disabled = AddScalarParameter(main, TintId, "Tint", false);
    Disable(main, disabled);
    EmitEmissive(main, disabled, "Result");
    main.Connect(AddScalarParameter(main, SharedId, "", false), "Result", OutputNodeId,
                 "PixelDepthOffset");
    ParameterListing listing(env);
    REQUIRE(ListOf(main, nullptr, listing));
    REQUIRE(listing.items.Size() == 1);
    CHECK(!listing.Reaches(TintId));
}

// 도는 호출이 있어도 끝나고, 그 밖의 파라미터가 나온다.
TEST(MaterialParameterQuery_RecursiveCall) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture outer(env, OuterFunction, "Outer");
    const Guid outputs[] = {QueryOutputId};
    const StringView pin = PinKey(env, QueryOutputId);
    const Guid add = outer.graph.Add("Material.Add");
    outer.graph.Connect(AddCall(outer.graph, OuterFunction, {}, outputs), pin, add, "A");
    outer.graph.Connect(AddScalarParameter(outer.graph, TintId, "Tint", false), "Result", add, "B");
    outer.graph.Connect(add, "Result", AddFunctionOutput(outer.graph, QueryOutputId), "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(outer.snapshot));
    GraphFixture main(env);
    EmitEmissive(main, AddCall(main, OuterFunction, {}, outputs), pin);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    CHECK(listing.Count(TintId) == 1);
    CHECK(listing.Reaches(TintId));
}

// 함수 인스턴스로 부르면 소유가 그 인스턴스이고, 덮은 기본값을 가리킨다.
TEST(MaterialParameterQuery_FunctionInstance) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    constexpr double OverriddenTint = 0.875;
    FunctionFixture instance(env, TintInstance, "Tinted Dark");
    BuildTint(instance);
    MaterialFunctionParameterOverride scalar;
    scalar.parameterId = TintId;
    scalar.values[0] = OverriddenTint;
    instance.snapshot.overrides = Span<const MaterialFunctionParameterOverride>(&scalar, 1);
    instance.snapshot.baseAsset = TintFunction;
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(instance.snapshot));
    GraphFixture main(env);
    const Guid outputs[] = {QueryOutputId};
    EmitEmissive(main, AddCall(main, TintInstance, {}, outputs), PinKey(env, QueryOutputId));
    ParameterListing listing(env);
    REQUIRE(ListOf(main, &sources, listing));
    const MaterialListedParameter* tint = listing.Find(TintId);
    REQUIRE(tint != nullptr);
    CHECK(tint->origin.owner == TintInstance);
    CHECK(tint->origin.overrideFunction == TintInstance);
    REQUIRE(tint->functionOverride != nullptr);
    CHECK(tint->functionOverride->values[0] == OverriddenTint);
    const MaterialListedParameter* shared = listing.Find(SharedId);
    REQUIRE(shared != nullptr);
    CHECK(shared->functionOverride == nullptr);
    CHECK(CoversTranslation(main, &sources, listing));
}

// 함수 인스턴스가 덮은 static 값은 호출 경로가 비어 있으면 안쪽 함수의 모든 호출에 걸린다. 경로가
// 맞는 항목이 있으면 그것이 먼저다.
TEST(MaterialParameterQuery_FunctionInstanceStatic) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture switched(env, SwitchedFunction, "Switched");
    switched.graph.Connect(AddSwitch(switched.graph, true), "Result",
                           AddFunctionOutput(switched.graph, QueryOutputId), "A");
    FunctionFixture instance(env, TintInstance, "Outer Off");
    const Guid outputs[] = {QueryOutputId};
    const Guid first = AddCall(instance.graph, SwitchedFunction, {}, outputs);
    const Guid second = AddCall(instance.graph, SwitchedFunction, {}, outputs);
    const Guid add = instance.graph.Add("Material.Add");
    instance.graph.Connect(first, PinKey(env, QueryOutputId), add, "A");
    instance.graph.Connect(second, PinKey(env, QueryOutputId), add, "B");
    instance.graph.Connect(add, "Result", AddFunctionOutput(instance.graph, QueryOutputId), "A");
    MaterialFunctionParameterOverride everywhere;
    everywhere.parameterId = SwitchId;
    everywhere.type = MaterialParameterType::StaticSwitch;
    MaterialFunctionParameterOverride atFirst = everywhere;
    const Guid firstPath[] = {first};
    atFirst.callPath = Span<const Guid>(firstPath);
    atFirst.values[0] = 1.0;
    const MaterialFunctionParameterOverride table[] = {everywhere, atFirst};
    const auto list = [&](usize count, ParameterListing& out) noexcept {
        instance.snapshot.overrides = Span<const MaterialFunctionParameterOverride>(table, count);
        MemorySources sources(env.allocator);
        if (!sources.AddFunction(switched.snapshot) || !sources.AddFunction(instance.snapshot)) {
            return false;
        }

        GraphFixture main(env);
        EmitEmissive(main, AddCall(main, TintInstance, {}, outputs), PinKey(env, QueryOutputId));
        return ListOf(main, &sources, out);
    };

    const auto countReached = [](const ParameterListing& listing, Guid parameterId) noexcept {
        usize count = 0;
        for (usize index = 0; index < listing.Count(parameterId); ++index) {
            count += listing.Reaches(parameterId, index) ? 1 : 0;
        }

        return count;
    };

    ParameterListing off(env);
    REQUIRE(list(1, off));
    CHECK(countReached(off, WhenOnId) == 0);
    CHECK(countReached(off, WhenOffId) == 2);
    ParameterListing mixed(env);
    REQUIRE(list(2, mixed));
    CHECK(countReached(mixed, WhenOnId) == 1);
    CHECK(countReached(mixed, WhenOffId) == 1);
}

// 주 그래프에 함수의 출력 노드가 있으면(함수를 보이는 임시 머티리얼) 그 노드에 이은 것이 모두
// 닿는다. 결과 노드에는 아무것도 잇지 않았다.
TEST(MaterialParameterQuery_FunctionOutputInMainGraph) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    constexpr Guid SecondOutputId{QueryOutputId.high, 2};
    main.Connect(AddScalarParameter(main, TintId, "Tint", false), "Result",
                 AddFunctionOutput(main, QueryOutputId), "A");
    main.Connect(AddScalarParameter(main, SharedId, "Common", false), "Result",
                 AddFunctionOutput(main, SecondOutputId, "Second"), "A");
    (void)AddScalarParameter(main, WhenOnId, "Unused", false);
    ParameterListing listing(env);
    REQUIRE(ListOf(main, nullptr, listing));
    CHECK(listing.Reaches(TintId));
    CHECK(listing.Reaches(SharedId));
    CHECK(listing.Count(WhenOnId) == 1);
    CHECK(!listing.Reaches(WhenOnId));
}

// 출력 노드가 없는 문서는 InvalidArgument이고 목록은 빈다.
TEST(MaterialParameterQuery_NoOutputNode) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture main(env);
    (void)AddScalarParameter(main, TintId, "Tint", false);
    REQUIRE(main.Main().nodes.TryRemoveAt(0));
    ParameterListing listing(env);
    const MaterialTraitsDesc traits = Traits();
    const MaterialTranslationInput input{main.document, env.catalog, env.names,
                                         traits,        TestAssetId, {}};
    auto listed = ListMaterialParameters(env.allocator, input, listing.items);
    REQUIRE(!listed);
    CHECK(listed.Error() == ErrorCode::InvalidArgument);
    CHECK(listing.items.IsEmpty());
}

} // namespace material_parameter_query_tests_file
