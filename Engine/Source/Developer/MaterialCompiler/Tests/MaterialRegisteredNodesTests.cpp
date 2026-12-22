#include <Core/Hash/ContentHash.h>
#include <MaterialCompiler/MaterialReachQuery.h>
#include <MaterialSchema/Nodes/Constants/Constant2Properties.generated.h>
#include <MaterialSchema/Nodes/Constants/Constant2Properties.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/BlendAttributesProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/BlendAttributesProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>

#include "MaterialFunctionFixture.h"
#include "MaterialGraphFixture.h"
#include "MaterialMemorySources.h"
#include "MaterialNodeTestSupport.h"

// 모듈이 등록한 노드의 번역 시험이다(Docs/Design/Terrain 14.6.1절): 정의와 lowering의 짝 검사, 공개
// 문맥의 산술·속성 섞기가 엔진 노드와 같은 IR을 냄, 늦은 입력, 속성 집합 입력 판정, 도달 판정, 동적
// 핀 위치의 진단, 등록을 뺀 뒤 옛 스냅숏으로 하는 번역.
using namespace rocks;
using namespace rocks::material;
namespace material_registered_nodes_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;
using namespace material_node_test_support;

namespace {

// 카탈로그에 없는 노드 종류다.
constexpr StringView UnknownNodeType = "Unregistered.Node";
constexpr StringView UnknownNodePin = "Out";
constexpr Guid RegisteredTextureA{0x524547ull, 1};
constexpr Guid RegisteredTextureB{0x524547ull, 2};
constexpr Guid RegisteredFunctionId{0x524547ull, 3};
constexpr Guid RegisteredFunctionOutputId{0x524547ull, 4};

// 시험 노드를 등록한 라이브러리와 그 노드가 든 카탈로그다.
struct RegisteredEnv {
    explicit RegisteredEnv(ModuleLease lease = {}) noexcept : library(env.allocator) {
        auto registered = RegisterMaterialNodes(TestNodeModule(Move(lease)), library);
        if (!registered) {
            return;
        }

        registration = Move(registered.Value());
        auto current = library.Current();
        if (!current) {
            return;
        }

        nodes = Move(current.Value());
        ready = env.ready;
        for (const MaterialNodeGroup& group : nodes->RegisteredGroups()) {
            ready =
                ready &&
                env.catalog.RegisterGroups(env.registry, env.schema, group.definitions, {})
                    .IsOk() &&
                env.catalog.RegisterGroups(env.registry, env.functionSchema, group.definitions, {})
                    .IsOk();
        }
    }

    MaterialTranslationInput InputOf(GraphFixture& fixture,
                                     const MaterialTraitsDesc& traits) noexcept {
        MaterialTranslationInput input{fixture.document, env.catalog, env.names,
                                       traits,           TestAssetId, {}};
        input.nodes = nodes.Get();
        return input;
    }

    bool Translate(GraphFixture& fixture, MaterialTranslation& out,
                   const MaterialTraitsDesc& traits = Traits()) noexcept {
        return fixture.ready &&
               TranslateMaterial(env.allocator, InputOf(fixture, traits), out).IsOk();
    }

    TranslatorEnv env;
    MaterialNodeLibrary library;
    MaterialNodeRegistration registration;
    SharedPtr<const MaterialNodeSnapshot> nodes;
    bool ready = false;
};

Guid AddWeighted(GraphFixture& fixture, LinearColor weights) noexcept {
    Constant4Properties properties;
    properties.constant = weights;
    return fixture.Add(WeightedBlendType, fixture.env.Save(properties));
}

Guid AddChoose(GraphFixture& fixture, bool first) noexcept {
    StaticSwitchProperties properties;
    properties.defaultValue = first;
    return fixture.Add(ChooseType, fixture.env.Save(properties));
}

// 수 값 하나를 AO에 내보내는 그래프의 끝이다.
void ToOcclusion(GraphFixture& fixture, Guid node, StringView pin = "Result") noexcept {
    fixture.Connect(node, pin, OutputNodeId, "AmbientOcclusion");
}

MaterialTraitsDesc AttributeTraits() noexcept {
    MaterialTraitsDesc traits = Traits();
    traits.useMaterialAttributes = true;
    return traits;
}

Guid AddMetallic(GraphFixture& fixture, float value) noexcept {
    const Guid make = fixture.Add("Material.MakeAttributes");
    fixture.Connect(AddVarying(fixture, value), "Result", make, "Metallic");
    return make;
}

void SetShadingModel(GraphFixture& fixture, Guid make, ShadingModelPreset model) noexcept {
    ShadingModelProperties properties;
    properties.shadingModel = model;
    fixture.Connect(fixture.Add("Material.ShadingModel", fixture.env.Save(properties)), "Result",
                    make, "ShadingModel");
}

const nodegraph::GraphDiagnostic* FirstError(const MaterialTranslation& out) noexcept {
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        if (diagnostic.severity == nodegraph::GraphDiagnosticSeverity::Error) {
            return &diagnostic;
        }
    }

    return nullptr;
}

// 등록 실패 하나가 InvalidArgument이고 라이브러리가 그대로인가다.
bool RejectsLowerings(
    MaterialNodeLibrary& library, Span<const MaterialLoweringEntry> entries,
    Span<const Span<const MaterialNodeDefinition>> lists = TestNodeLists) noexcept {
    const uint64 before = library.Revision();
    const MaterialLoweringTable table{entries};
    MaterialNodeModuleDesc desc;
    desc.name = "Rejected";
    desc.definitions = lists;
    desc.lowerings = &table;
    auto registered = RegisterMaterialNodes(Move(desc), library);
    return !registered && registered.Error() == ErrorCode::InvalidArgument &&
           library.Revision() == before;
}

} // namespace

// 정의와 lowering이 짝이 맞지 않으면 등록하지 않는다.
TEST(MaterialRegisteredNodes_RegistrationPairs) {
    SystemAllocator allocator;
    MaterialNodeLibrary library(allocator);
    const MaterialLoweringEntry missing[] = {{WeightedBlendType, &LowerWeightedBlend, true},
                                             {ChooseType, &LowerChoose, true}};
    CHECK(RejectsLowerings(library, missing));
    CHECK(RejectsLowerings(library, {}));
    const MaterialLoweringEntry unknown[] = {{WeightedBlendType, &LowerWeightedBlend, true},
                                             {ChooseType, &LowerChoose, true},
                                             {CheckerType, &LowerChecker},
                                             {"Test.NoDefinition", &LowerChecker}};
    CHECK(RejectsLowerings(library, unknown));
    const MaterialLoweringEntry repeated[] = {{WeightedBlendType, &LowerWeightedBlend, true},
                                              {ChooseType, &LowerChoose, true},
                                              {CheckerType, &LowerChecker},
                                              {"test.checker", &LowerChecker}};
    CHECK(RejectsLowerings(library, repeated));
    const MaterialLoweringEntry empty[] = {{WeightedBlendType, &LowerWeightedBlend, true},
                                           {ChooseType, &LowerChoose, true},
                                           {CheckerType, nullptr}};
    CHECK(RejectsLowerings(library, empty));
    // eagerInputs는 늦은 입력 노드의 정적 입력 핀만 적는다.
    const StringView outputPin[] = {"Result"};
    const StringView inputPin[] = {"First"};
    const MaterialLoweringEntry eagerOutput[] = {{WeightedBlendType, &LowerWeightedBlend, true},
                                                 {ChooseType, &LowerChoose, true, outputPin},
                                                 {CheckerType, &LowerChecker}};
    CHECK(RejectsLowerings(library, eagerOutput));
    const MaterialLoweringEntry eagerNotLazy[] = {{WeightedBlendType, &LowerWeightedBlend, true},
                                                  {ChooseType, &LowerChoose, false, inputPin},
                                                  {CheckerType, &LowerChecker}};
    CHECK(RejectsLowerings(library, eagerNotLazy));

    // 아직 구현하지 않은 노드는 lowering 없이 등록한다. 종류 이름은 대소문자를 구분하지 않는다.
    const MaterialNodeDefinition waiting[] = {
        MaterialNode("Test.Waiting")
            .Pins(TestCheckerPins)
            .Menu("Waiting", "Test", "", "A test node.")
            .Missing(MaterialPrerequisite::TextureCollection)};
    const Span<const MaterialNodeDefinition> waitingLists[] = {waiting};
    MaterialNodeModuleDesc desc;
    desc.name = "Waiting";
    desc.definitions = waitingLists;
    auto withoutTable = RegisterMaterialNodes(Move(desc), library);
    CHECK(withoutTable.IsOk());
    const MaterialLoweringEntry upper[] = {{"TEST.WEIGHTEDBLEND", &LowerWeightedBlend, true},
                                           {ChooseType, &LowerChoose, true, inputPin},
                                           {CheckerType, &LowerChecker}};
    const MaterialLoweringTable table{upper};
    MaterialNodeModuleDesc named = TestNodeModule();
    named.lowerings = &table;
    auto registered = RegisterMaterialNodes(Move(named), library);
    CHECK(registered.IsOk());
    CHECK(RegisterMaterialNodes(TestNodeModule(), library).Error() == ErrorCode::AlreadyExists);
}

// 공개 문맥의 산술은 같은 이름의 엔진 노드와 같은 IR을 낸다.
TEST(MaterialRegisteredNodes_ArithmeticMatchesBuiltinNodes) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    GraphFixture registered(env);
    ConstantProperties channel;
    channel.r = 1.0f;
    ToOcclusion(registered, registered.Add(CheckerType, env.Save(channel)));
    MaterialTranslation out(env.allocator);
    REQUIRE(scene.Translate(registered, out));
    REQUIRE(out.succeeded);
    CHECK(out.manipulatesTexCoords);

    GraphFixture builtin(env);
    const auto binary = [&](StringView type, Guid a, Guid b) noexcept {
        const Guid node = builtin.Add(type);
        builtin.Connect(a, "Result", node, "A");
        builtin.Connect(b, "Result", node, "B");
        return node;
    };
    const auto component = [&](Guid value, bool second) noexcept {
        ComponentMaskProperties mask;
        mask.r = !second;
        mask.g = second;
        const Guid node = builtin.Add("Material.ComponentMask", env.Save(mask));
        builtin.Connect(value, "Result", node, "Input");
        return node;
    };
    TextureCoordinateProperties coordinate;
    coordinate.coordinateIndex = 1;
    const Guid uv = builtin.Add("Material.TextureCoordinate", env.Save(coordinate));
    const Guid scaled = binary("Material.Multiply", uv, AddConstant(builtin, CheckerScale));
    const Guid x = component(scaled, false);
    const Guid y = component(scaled, true);
    const Guid slope = binary("Material.Divide", binary("Material.Subtract", x, y),
                              AddConstant(builtin, CheckerDivisor));
    const Guid clamp = builtin.Add("Material.Clamp");
    builtin.Connect(slope, "Result", clamp, "Input");
    const Guid mixed = binary("Material.LinearInterpolate", binary("Material.Min", x, y),
                              binary("Material.Max", x, y));
    builtin.Connect(clamp, "Result", mixed, "Alpha");
    Constant2Properties axis;
    axis.r = CheckerAxis[0];
    axis.g = CheckerAxis[1];
    const Guid offset = binary("Material.DotProduct", binary("Material.Append", y, x),
                               builtin.Add("Material.Constant2", env.Save(axis)));
    ToOcclusion(builtin, binary("Material.Add", mixed, offset));
    MaterialTranslation expected(env.allocator);
    REQUIRE(scene.Translate(builtin, expected));
    REQUIRE(expected.succeeded);
    CHECK(out.module.Hash() == expected.module.Hash());

    // 스냅숏을 주지 않으면 엔진 노드만 번역한다.
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslationInput withoutNodes{registered.document, env.catalog, env.names, traits,
                                          TestAssetId,         {}};
    MaterialTranslation missing(env.allocator);
    REQUIRE(TranslateMaterial(env.allocator, withoutNodes, missing));
    CHECK(HasError(missing, MaterialDiagnosticCode::NotYetLowered));

    // 채널이 범위 밖이면 이 노드 위치의 오류 하나다.
    GraphFixture outside(env);
    channel.r = 8.0f;
    const Guid broken = outside.Add(CheckerType, env.Save(channel));
    ToOcclusion(outside, broken);
    MaterialTranslation rejected(env.allocator);
    REQUIRE(scene.Translate(outside, rejected));
    CHECK(HasOnlyErrorAt(rejected, MaterialDiagnosticCode::InvalidProperty, broken));
}

// 쓰지 않는 layer는 번역하지 않는다: 그 위쪽 오류가 나지 않고 텍스처도 세지 않는다.
TEST(MaterialRegisteredNodes_UnusedLayersStayLazy) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    const auto build = [&](GraphFixture& fixture, LinearColor weights, Guid& unknown) noexcept {
        const Guid blend = AddWeighted(fixture, weights);
        unknown = fixture.Add(UnknownNodeType);
        fixture.Connect(AddVarying(fixture, 0.2f), "Result", blend, "Layer0");
        fixture.Connect(unknown, UnknownNodePin, blend, "Layer1");
        fixture.Connect(AddVarying(fixture, 0.6f), "Result", blend, "Layer3");
        ToOcclusion(fixture, blend);
    };
    GraphFixture lazy(env);
    Guid unknown;
    build(lazy, LinearColor{1.0f, 0.0f, -1.0f, 3.0f}, unknown);
    MaterialTranslation out(env.allocator);
    REQUIRE(scene.Translate(lazy, out));
    REQUIRE(out.succeeded);
    CHECK(out.diagnostics.items.IsEmpty());

    // 같은 식을 엔진 노드로 짠다: lerp(layer0, layer3, 3 / 4).
    GraphFixture builtin(env);
    const Guid lerp = builtin.Add("Material.LinearInterpolate");
    builtin.Connect(AddVarying(builtin, 0.2f), "Result", lerp, "A");
    builtin.Connect(AddVarying(builtin, 0.6f), "Result", lerp, "B");
    builtin.Connect(AddConstant(builtin, 0.75f), "Result", lerp, "Alpha");
    ToOcclusion(builtin, lerp);
    MaterialTranslation expected(env.allocator);
    REQUIRE(scene.Translate(builtin, expected));
    REQUIRE(expected.succeeded);
    CHECK(out.module.Hash() == expected.module.Hash());

    // layer를 쓰면 같은 노드가 진단된다.
    GraphFixture used(env);
    build(used, LinearColor{1.0f, 1.0f, -1.0f, 3.0f}, unknown);
    MaterialTranslation failed(env.allocator);
    REQUIRE(scene.Translate(used, failed));
    CHECK(HasOnlyErrorAt(failed, MaterialDiagnosticCode::UnknownNode, unknown));

    // 샘플러 하나만 되는 대상에서 텍스처 layer 둘 가운데 하나만 쓰면 된다.
    const auto sampled = [&](LinearColor weights, MaterialTranslation& result) noexcept {
        GraphFixture fixture(env);
        const Guid blend = AddWeighted(fixture, weights);
        const Guid assets[] = {RegisteredTextureA, RegisteredTextureB};
        for (usize index = 0; index < 2; ++index) {
            TextureSampleProperties sample(env.allocator);
            sample.texture.assetId = AssetId{assets[index]};
            fixture.Connect(fixture.Add("Material.TextureSample", env.Save(sample)), "R", blend,
                            LayerPinKeys[index]);
        }

        ToOcclusion(fixture, blend);
        MaterialTextureFacts facts[2];
        for (usize index = 0; index < 2; ++index) {
            facts[index].asset = assets[index];
            facts[index].srgb = true;
        }

        const MaterialTraitsDesc traits = Traits();
        MaterialTranslationInput input = scene.InputOf(fixture, traits);
        input.textures = facts;
        input.target.maxSamplers = 1;
        return fixture.ready && TranslateMaterial(env.allocator, input, result).IsOk();
    };
    MaterialTranslation one(env.allocator);
    REQUIRE(sampled(LinearColor{0.0f, 1.0f, -1.0f, -1.0f}, one));
    CHECK(one.succeeded);
    CHECK(one.module.Textures().Size() == 1);
    MaterialTranslation both(env.allocator);
    REQUIRE(sampled(LinearColor{1.0f, 1.0f, -1.0f, -1.0f}, both));
    CHECK(HasError(both, MaterialDiagnosticCode::BudgetExceeded));
}

// 속성 섞기는 BlendAttributes 노드와 같은 IR이다: 한쪽에만 있는 칸은 기본값과 섞고 ShadingModel은
// 0.5 문턱으로 고른다.
TEST(MaterialRegisteredNodes_AttributesMatchBlendAttributes) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    const float weights[] = {1.0f, 3.0f};
    for (const float second : weights) {
        const auto layers = [&](GraphFixture& fixture, Guid node, StringView first,
                                StringView over) noexcept {
            const Guid a = AddMetallic(fixture, 0.2f);
            const Guid b = AddMetallic(fixture, 0.6f);
            fixture.Connect(AddVarying(fixture, 0.4f), "Result", b, "Roughness");
            SetShadingModel(fixture, a, ShadingModelPreset::Unlit);
            SetShadingModel(fixture, b, ShadingModelPreset::Cloth);
            fixture.Connect(a, "Result", node, first);
            fixture.Connect(b, "Result", node, over);
            fixture.Connect(node, "Result", OutputNodeId, "Attributes");
        };
        GraphFixture registered(env);
        layers(registered, AddWeighted(registered, LinearColor{2.0f, second, -1.0f, -1.0f}),
               "Layer0", "Layer1");
        MaterialTranslation out(env.allocator);
        REQUIRE(scene.Translate(registered, out, AttributeTraits()));
        REQUIRE(out.succeeded);

        GraphFixture builtin(env);
        const Guid blend =
            builtin.Add("Material.BlendAttributes", env.Save(BlendAttributesProperties()));
        layers(builtin, blend, "A", "B");
        const float alpha = second / (2.0f + second);
        builtin.Connect(AddConstant(builtin, alpha), "Result", blend, "Alpha");
        MaterialTranslation expected(env.allocator);
        REQUIRE(scene.Translate(builtin, expected, AttributeTraits()));
        REQUIRE(expected.succeeded);
        CHECK(out.module.Hash() == expected.module.Hash());
        CHECK(out.shadingModels == 1u << static_cast<uint32>(alpha >= 0.5f
                                                                 ? rocks::ShadingModel::Cloth
                                                                 : rocks::ShadingModel::Unlit));
    }
}

// 속성 집합 입력 판정은 번역하지 않고 스위치·재경유·함수 호출·비활성 노드를 지나 본다. layer를
// 하나도 쓰지 않아도 속성 집합을 낸다.
TEST(MaterialRegisteredNodes_TracesAttributeInputs) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    FunctionFixture function(env, RegisteredFunctionId, "Attributes");
    {
        const Guid made = AddMetallic(function.graph, 0.3f);
        const Guid output = AddFunctionOutput(function.graph, RegisteredFunctionOutputId);
        function.graph.Connect(made, "Result", output, "A");
    }

    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    REQUIRE(function.graph.ready);

    enum class Route : uint8 {
        Direct = 0,
        StaticSwitch = 1,
        Reroute = 2,
        FunctionCall = 3,
        Disabled = 4,
        Nested = 5,
        Number = 6
    };

    const Route routes[] = {Route::Direct,       Route::StaticSwitch, Route::Reroute,
                            Route::FunctionCall, Route::Disabled,     Route::Nested,
                            Route::Number};
    for (const Route route : routes) {
        GraphFixture fixture(env);
        const Guid blend = AddWeighted(fixture, LinearColor{0.0f, -1.0f, -1.0f, -1.0f});
        Guid source;
        StringView pin = "Result";
        switch (route) {
        case Route::Direct:
            source = AddMetallic(fixture, 0.3f);
            break;
        case Route::StaticSwitch:
            // 고르지 않는 쪽(A)이 속성 집합이어도 속성 집합으로 본다(UE).
            source = fixture.Add("Material.StaticSwitch", env.Save(StaticSwitchProperties()));
            fixture.Connect(AddMetallic(fixture, 0.3f), "Result", source, "A");
            break;
        case Route::Reroute:
            source = fixture.Add(nodegraph::RerouteNodeTypeName);
            fixture.Connect(AddMetallic(fixture, 0.3f), "Result", source, nodegraph::ReroutePinIn);
            pin = nodegraph::ReroutePinOut;
            break;
        case Route::FunctionCall: {
            const Guid outputs[] = {RegisteredFunctionOutputId};
            source = AddCall(fixture, RegisteredFunctionId, {}, outputs);
            pin = PinKey(env, RegisteredFunctionOutputId);
            break;
        }
        case Route::Disabled:
            // 통과 쌍이 없는 비활성 노드는 연결이 없는 것과 같다.
            source = AddMetallic(fixture, 0.3f);
            fixture.Find(source)->enableState = nodegraph::NodeEnableState::Disabled;
            break;
        case Route::Nested:
            source = AddWeighted(fixture, LinearColor{0.0f, 0.0f, -1.0f, -1.0f});
            fixture.Connect(AddMetallic(fixture, 0.3f), "Result", source, "Layer1");
            break;
        case Route::Number:
            source = AddVarying(fixture, 0.3f);
            break;
        }

        fixture.Connect(source, pin, blend, "Layer0");
        fixture.Connect(blend, "Result", OutputNodeId, "Attributes");
        const MaterialTraitsDesc traits = AttributeTraits();
        MaterialTranslationInput input = scene.InputOf(fixture, traits);
        input.sources = &sources;
        MaterialTranslation out(env.allocator);
        REQUIRE(fixture.ready);
        REQUIRE(TranslateMaterial(env.allocator, input, out));
        const bool attributes = route != Route::Disabled && route != Route::Number;
        CHECK(out.succeeded == attributes);
        CHECK(HasError(out, MaterialDiagnosticCode::TypeMismatch) == !attributes);
    }
}

// 고르지 않은 입력은 번역하지 않고, 도달 판정에는 닿는 것으로 나온다.
TEST(MaterialRegisteredNodes_ChooseInput) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    const bool values[] = {true, false};
    for (const bool first : values) {
        GraphFixture fixture(env);
        const Guid choose = AddChoose(fixture, first);
        const Guid unknown = fixture.Add(UnknownNodeType);
        fixture.Connect(unknown, UnknownNodePin, choose, "Second");
        const float expected = 0.25f;
        fixture.Connect(AddConstant(fixture, expected), "Result", choose, "First");
        ToOcclusion(fixture, choose);
        MaterialTranslation out(env.allocator);
        REQUIRE(scene.Translate(fixture, out));
        if (first) {
            CHECK(out.succeeded);
            CHECK(out.diagnostics.items.IsEmpty());
            CHECK(IsFloatResult(out, "AmbientOcclusion", Span<const float>(&expected, 1)));
        } else {
            CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::UnknownNode, unknown));
        }

        const MaterialTraitsDesc traits = Traits();
        const MaterialTranslationTarget target;
        Array<MaterialReachedNode> reached(env.allocator);
        REQUIRE(FindReachingUnknownNodes(env.allocator, scene.InputOf(fixture, traits),
                                         Span<const MaterialTranslationTarget>(&target, 1),
                                         reached));
        REQUIRE(reached.Size() == 1);
        CHECK(reached[0].node == unknown);
    }
}

// 동적 핀의 진단은 그 핀 이름에 난다.
TEST(MaterialRegisteredNodes_DiagnosesDynamicPins) {
    RegisteredEnv scene;
    REQUIRE(scene.ready);
    TranslatorEnv& env = scene.env;
    GraphFixture mixed(env);
    const Guid blend = AddWeighted(mixed, LinearColor{1.0f, 1.0f, -1.0f, -1.0f});
    mixed.Connect(AddMetallic(mixed, 0.3f), "Result", blend, "Layer0");
    mixed.Connect(AddVarying(mixed, 0.3f), "Result", blend, "Layer1");
    mixed.Connect(blend, "Result", OutputNodeId, "Attributes");
    MaterialTranslation out(env.allocator);
    REQUIRE(scene.Translate(mixed, out, AttributeTraits()));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::TypeMismatch, blend));
    const nodegraph::GraphDiagnostic* error = FirstError(out);
    REQUIRE(error != nullptr);
    CHECK(error->pin == env.Intern("Layer1"));

    GraphFixture open(env);
    const Guid lonely = AddWeighted(open, LinearColor{1.0f, -1.0f, -1.0f, -1.0f});
    ToOcclusion(open, lonely);
    MaterialTranslation missing(env.allocator);
    REQUIRE(scene.Translate(open, missing));
    CHECK(HasOnlyErrorAt(missing, MaterialDiagnosticCode::MissingInput, lonely));
    error = FirstError(missing);
    REQUIRE(error != nullptr);
    CHECK(error->pin == env.Intern("Layer0"));
}

// 등록을 뺀 뒤에도 쥐고 있던 스냅숏으로 번역한다. 마지막 스냅숏을 놓으면 모듈을 내릴 수 있다.
TEST(MaterialRegisteredNodes_SnapshotOutlivesRegistration) {
    CountedModuleLease lease;
    {
        RegisteredEnv scene(lease.Acquire());
        REQUIRE(scene.ready);
        TranslatorEnv& env = scene.env;
        CHECK(lease.count > 0);
        GraphFixture fixture(env);
        ToOcclusion(fixture, fixture.Add(CheckerType, env.Save(ConstantProperties())));
        MaterialTranslation before(env.allocator);
        REQUIRE(scene.Translate(fixture, before));
        REQUIRE(before.succeeded);

        scene.registration.Reset();
        CHECK(lease.count > 0);
        auto current = scene.library.Current();
        REQUIRE(current);
        CHECK(current.Value()->RegisteredGroups().IsEmpty());
        MaterialTranslation after(env.allocator);
        REQUIRE(scene.Translate(fixture, after));
        REQUIRE(after.succeeded);
        CHECK(after.module.Hash() == before.module.Hash());

        scene.nodes.Reset();
        CHECK(lease.count == 0);
    }

    CHECK(lease.count == 0);
}

} // namespace material_registered_nodes_tests_file
