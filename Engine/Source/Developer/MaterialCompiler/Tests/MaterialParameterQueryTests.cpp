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

#include "MaterialFunctionFixture.h"

// 파라미터 모으기 시험이다(Docs/Design/MaterialEditor 15.4절): 함수 호출마다의 줄과 공유 파라미터,
// static 스위치의 두 쪽, 품질 스위치, 레이어와 숨긴 레이어, 꺼진 핀, 도는 호출, 함수 인스턴스가
// 덮은 기본값, 번역이 남긴 출처와의 일치를 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_parameter_query_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;

namespace {

constexpr uint64 QueryAssetHigh = 0x5051415353455431ull;
constexpr Guid TintFunction{QueryAssetHigh, 1};
constexpr Guid OuterFunction{QueryAssetHigh, 2};
constexpr Guid SwitchedFunction{QueryAssetHigh, 3};
constexpr Guid LayerFunction{QueryAssetHigh, 4};
constexpr Guid TintInstance{QueryAssetHigh, 5};
constexpr uint64 QueryParameterHigh = 0x5051504152414d31ull;
constexpr Guid TintId{QueryParameterHigh, 1};
constexpr Guid SharedId{QueryParameterHigh, 2};
constexpr Guid SwitchId{QueryParameterHigh, 3};
constexpr Guid WhenOnId{QueryParameterHigh, 4};
constexpr Guid WhenOffId{QueryParameterHigh, 5};
constexpr Guid ConditionId{QueryParameterHigh, 6};
constexpr Guid QueryOutputId{0x50514f5554505554ull, 1};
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

Guid AddLayers(GraphFixture& fixture, Span<const bool> visible) noexcept {
    AttributeLayersProperties properties(fixture.env.allocator);
    for (usize at = 0; at < visible.Size(); ++at) {
        LayerStackLayer layer(fixture.env.allocator);
        layer.layerId = Guid{QueryLayerHigh, at + 1};
        layer.layer.assetId = AssetId{LayerFunction};
        layer.visible = visible[at];
        fixture.ready =
            properties.defaultLayers.layers.TryPushBack(Move(layer)).IsOk() && fixture.ready;
    }

    return fixture.Add("Material.AttributeLayers", fixture.env.Save(properties));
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
    layer.snapshot.usage = MaterialFunctionUsage::Layer;
    const Guid make = layer.graph.Add("Material.MakeAttributes");
    layer.graph.Connect(AddScalarParameter(layer.graph, TintId, "Tint", false), "Result", make,
                        "BaseColor");
    layer.graph.Connect(make, "Result", AddLayerOutput(layer.graph, QueryOutputId), "A");
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(layer.snapshot));
    GraphFixture main(env);
    const bool visible[] = {true, false};
    const Guid breaker = main.Add("Material.BreakAttributes");
    main.Connect(AddLayers(main, visible), "Result", breaker, "MaterialAttributes");
    EmitEmissive(main, breaker, "BaseColor");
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
    REQUIRE(main.Find(disabled) != nullptr);
    main.Find(disabled)->enableState = nodegraph::NodeEnableState::Disabled;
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
