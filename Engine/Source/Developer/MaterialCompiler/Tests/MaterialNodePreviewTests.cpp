#include <Base/InitializerList.h>
#include <MaterialSchema/Nodes/Constants/StaticBoolProperties.generated.h>
#include <MaterialSchema/Nodes/Constants/StaticBoolProperties.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceFromShadingModelProperties.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSelectProperties.generated.h>
#include <MaterialSchema/Nodes/Surface/SurfaceSelectProperties.h>

#include "MaterialFunctionFixture.h"
#include "MaterialIrEvaluator.h"

// 노드 미리보기 번역 시험이다(Docs/Design/MaterialEditor 12.5b절 MED42): 출력 타입마다 색으로
// 바꾸는 규칙, 상류만 번역하기, 이름 있는 재경유와 함수 호출, 표면 색, 없는 노드.
using namespace rocks;
using namespace rocks::material;
namespace material_node_preview_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;

namespace {

constexpr uint64 PreviewIdHigh = 0x505245564945574eull;
constexpr Guid PreviewFunction{PreviewIdHigh, 1};
constexpr Guid PreviewFunctionInput{PreviewIdHigh, 2};
constexpr Guid PreviewFunctionOutput{PreviewIdHigh, 3};
constexpr float ColorTolerance = 1e-5f;

struct PreviewRun {
    // 노드 그림의 traits로 번역한다(MED43).
    explicit PreviewRun(GraphFixture& fixture, Guid node,
                        const MaterialSourceProvider* sources = nullptr) noexcept
        : PreviewRun(fixture, node, sources,
                     Traits(BlendMode::Opaque, MaterialDomain::UserInterface),
                     MaterialPreviewRoot::Color) {
    }

    PreviewRun(GraphFixture& fixture, Guid node, const MaterialSourceProvider* sources,
               const MaterialTraitsDesc& traits, MaterialPreviewRoot root, StringView pin = {},
               StringView attribute = {}) noexcept
        : out(fixture.env.allocator) {
        MaterialTranslationInput input{fixture.document, fixture.env.catalog, fixture.env.names,
                                       traits,           TestAssetId,         {}};
        input.sources = sources;
        input.previewNode = node;
        input.previewRoot = root;
        input.previewPin = pin;
        input.previewAttribute = attribute;
        done = fixture.ready ? TranslateMaterial(fixture.env.allocator, input, out)
                             : Result<void>::Failure(ErrorCode::NotReady);
    }

    // 번역한 색이 (r, g, b)이고 바꾸기 전 채널 수가 components인가.
    bool Is(float r, float g, float b, uint8 components) const noexcept {
        if (!done || !out.succeeded || out.previewComponents != components) {
            return false;
        }

        const IrResult* emissive = nullptr;
        for (const IrResult& result : out.module.Results()) {
            if (result.entry == IrEntry::Surface && result.slot == StringView("Emissive")) {
                emissive = &result;
            }
        }

        material_ir_evaluator::EvaluatedIr color;
        if (emissive == nullptr ||
            !material_ir_evaluator::EvaluateIr(out, emissive->value, color) || color.count != 3) {
            return false;
        }

        const float expected[] = {r, g, b};
        for (usize at = 0; at < 3; ++at) {
            const float difference = color.values[at] - expected[at];
            if (difference > ColorTolerance || difference < -ColorTolerance) {
                return false;
            }
        }

        return true;
    }

    MaterialTranslation out;
    Result<void> done = Result<void>::Success();
};

Guid PreviewConstant3(GraphFixture& fixture, float r, float g, float b) noexcept {
    Constant3Properties properties;
    properties.constant = LinearColor{r, g, b, 1.0f};
    return fixture.Add("Material.Constant3", fixture.env.Save(properties));
}

// DiffuseAlbedo가 상수인 slab이다(F0는 유전체라 색에 섞이지 않는다).
Guid PreviewSlab(GraphFixture& fixture, float r, float g, float b) noexcept {
    const Guid slab = fixture.Add("Material.SurfaceSlab");
    fixture.Connect(PreviewConstant3(fixture, r, g, b), "Result", slab, "DiffuseAlbedo");
    fixture.Connect(PreviewConstant3(fixture, 0.04f, 0.04f, 0.04f), "Result", slab, "F0");
    return slab;
}

} // namespace

// 수 값: 스칼라는 되풀이, 두 칸은 (x, y, 0), 네 칸은 앞 세 칸, bool은 0과 1이다.
TEST(MaterialNodePreview_NumbersBecomeColors) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid scalar = AddConstant(fixture, 0.25f);
    Constant2Properties two;
    two.r = 0.1f;
    two.g = 0.2f;
    const Guid pair = fixture.Add("Material.Constant2", env.Save(two));
    const Guid triple = PreviewConstant3(fixture, 0.1f, 0.2f, 0.3f);
    Constant4Properties four;
    four.constant = LinearColor{0.1f, 0.2f, 0.3f, 0.4f};
    const Guid quad = fixture.Add("Material.Constant4", env.Save(four));
    StaticBoolProperties yes;
    yes.value = true;
    const Guid on = fixture.Add("Material.StaticBool", env.Save(yes));
    const Guid off = fixture.Add("Material.StaticBool", env.Save(StaticBoolProperties{}));
    CHECK(PreviewRun(fixture, scalar).Is(0.25f, 0.25f, 0.25f, 1));
    CHECK(PreviewRun(fixture, pair).Is(0.1f, 0.2f, 0.0f, 2));
    CHECK(PreviewRun(fixture, triple).Is(0.1f, 0.2f, 0.3f, 3));
    CHECK(PreviewRun(fixture, quad).Is(0.1f, 0.2f, 0.3f, 4));
    CHECK(PreviewRun(fixture, on).Is(1.0f, 1.0f, 1.0f, 1));
    CHECK(PreviewRun(fixture, off).Is(0.0f, 0.0f, 0.0f, 1));
}

// 고른 노드의 상류만 번역한다. 다른 곳의 오류와 출력 노드에 적은 값은 결과에 닿지 않고, 문서는
// 바뀌지 않는다.
TEST(MaterialNodePreview_TranslatesUpstreamOnly) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid sum = fixture.Add("Material.Add");
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", sum, "A");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", sum, "B");
    // 그래프의 다른 곳이 틀렸다: 없는 선언을 읽는 재경유다.
    NamedRerouteUsageProperties dangling;
    dangling.declaration = Guid{5, 5};
    const Guid broken = fixture.Add("Material.NamedRerouteUsage", env.Save(dangling));
    fixture.Connect(broken, "Result", OutputNodeId, "Opacity");
    fixture.Connect(broken, "Result", OutputNodeId, "EmissiveColor");
    fixture.SetValue(OutputNodeId, "EmissiveColor", PinValue(0.9f, 3));
    const usize nodes = fixture.Main().nodes.Size();
    const usize edges = fixture.Main().edges.Size();
    const PreviewRun run(fixture, sum);
    CHECK(run.Is(0.75f, 0.75f, 0.75f, 1));
    CHECK(run.out.diagnostics.items.IsEmpty());
    CHECK(fixture.Main().nodes.Size() == nodes && fixture.Main().edges.Size() == edges);

    const PreviewRun lost(fixture, broken);
    CHECK(lost.done && !lost.out.succeeded);
    CHECK(HasOnlyErrorAt(lost.out, MaterialDiagnosticCode::InvalidProperty, broken));
}

// 이름 있는 재경유의 쓰임을 보면 선언 쪽도 번역한다. 선언을 보아도 같은 값이다.
TEST(MaterialNodePreview_FollowsNamedReroutes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid declaration = fixture.Add("Material.NamedRerouteDeclaration");
    fixture.Connect(AddConstant(fixture, 0.5f), "Result", declaration, "Input");
    NamedRerouteUsageProperties usage;
    usage.declaration = declaration;
    const Guid use = fixture.Add("Material.NamedRerouteUsage", env.Save(usage));
    CHECK(PreviewRun(fixture, use).Is(0.5f, 0.5f, 0.5f, 1));
    CHECK(PreviewRun(fixture, declaration).Is(0.5f, 0.5f, 0.5f, 1));
}

// 공통 재경유(Graph.Reroute)도 본다. 입력이 없으면 그 노드에 진단한다. 재경유를 거쳐 온 shading
// model도 0이다.
TEST(MaterialNodePreview_ShowsCommonReroute) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid dot = fixture.Add(nodegraph::RerouteNodeTypeName);
    fixture.Connect(PreviewConstant3(fixture, 0.1f, 0.2f, 0.3f), "Result", dot,
                    nodegraph::ReroutePinIn);
    CHECK(PreviewRun(fixture, dot).Is(0.1f, 0.2f, 0.3f, 3));

    const Guid loose = fixture.Add(nodegraph::RerouteNodeTypeName);
    const PreviewRun empty(fixture, loose);
    CHECK(empty.done && !empty.out.succeeded);
    CHECK(HasOnlyErrorAt(empty.out, MaterialDiagnosticCode::MissingInput, loose));

    const Guid model = fixture.Add("Material.ShadingModel", env.Save(ShadingModelProperties{}));
    const Guid declaration = fixture.Add("Material.NamedRerouteDeclaration");
    fixture.Connect(model, "Result", declaration, "Input");
    NamedRerouteUsageProperties usage;
    usage.declaration = declaration;
    const Guid use = fixture.Add("Material.NamedRerouteUsage", env.Save(usage));
    const Guid through = fixture.Add(nodegraph::RerouteNodeTypeName);
    fixture.Connect(use, "Result", through, nodegraph::ReroutePinIn);
    CHECK(PreviewRun(fixture, through).Is(0.0f, 0.0f, 0.0f, 1));
}

// 비활성 노드에는 보일 값이 없다. 까닭을 그 노드에 진단하고, 검은 그림을 성공으로 내지 않는다.
TEST(MaterialNodePreview_DisabledNodeSaysWhy) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid value = AddConstant(fixture, 0.5f);
    nodegraph::GraphNode* node = fixture.Find(value);
    REQUIRE(node != nullptr);
    node->enableState = nodegraph::NodeEnableState::Disabled;
    const PreviewRun run(fixture, value);
    CHECK(run.done && !run.out.succeeded);
    CHECK(HasOnlyErrorAt(run.out, MaterialDiagnosticCode::MissingInput, value));
    CHECK(HasMessage(run.out, "The node is disabled"));
}

// 함수 호출은 펼친 함수의 첫 출력이다.
TEST(MaterialNodePreview_ShowsFunctionCallResult) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, PreviewFunction, "MF_Double");
    const Guid in =
        AddFunctionInput(function.graph, PreviewFunctionInput, FunctionInputType::Scalar);
    const Guid twice = function.graph.Add("Material.Add");
    function.graph.Connect(in, "Result", twice, "A");
    function.graph.Connect(in, "Result", twice, "B");
    function.graph.Connect(twice, "Result",
                           AddFunctionOutput(function.graph, PreviewFunctionOutput), "A");
    REQUIRE(function.graph.ready);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));

    GraphFixture main(env);
    const Guid inputs[] = {PreviewFunctionInput};
    const Guid outputs[] = {PreviewFunctionOutput};
    const Guid call = AddCall(main, PreviewFunction, inputs, outputs);
    main.Connect(AddConstant(main, 0.25f), "Result", call, PinKey(env, PreviewFunctionInput));
    CHECK(PreviewRun(main, call, &sources).Is(0.5f, 0.5f, 0.5f, 1));
}

// 함수 미리보기의 문서다: 함수의 입출력 노드가 머티리얼 출력과 한 그래프에 있다. 출력 노드를 보면
// 그 입력에 이은 값이고, 이은 핀이 첫 출력이 아니어도 그 핀이다. 부른 쪽이 없는 입력은 미리보기
// 값이다. 다른 출력의 상류는 번역하지 않는다.
TEST(MaterialNodePreview_ShowsFunctionOutputs) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid in =
        AddFunctionInput(fixture, PreviewFunctionInput, FunctionInputType::Scalar, false, 0.25f);
    const Guid twice = fixture.Add("Material.Add");
    fixture.Connect(in, "Result", twice, "A");
    fixture.Connect(in, "Result", twice, "B");
    const Guid doubled = AddFunctionOutput(fixture, PreviewFunctionOutput, "Doubled");
    fixture.Connect(twice, "Result", doubled, "A");
    Constant3Properties color;
    color.constant = LinearColor{0.1f, 0.2f, 0.3f, 1.0f};
    const Guid triple = fixture.Add("Material.Constant3", env.Save(color));
    const Guid green = AddFunctionOutput(fixture, Guid{PreviewIdHigh, 4}, "Green");
    fixture.Connect(triple, "G", green, "A");
    const Guid empty = AddFunctionOutput(fixture, Guid{PreviewIdHigh, 5}, "Nothing");
    REQUIRE(fixture.ready);

    CHECK(PreviewRun(fixture, doubled).Is(0.5f, 0.5f, 0.5f, 1));
    CHECK(PreviewRun(fixture, green).Is(0.2f, 0.2f, 0.2f, 1));
    const PreviewRun missing(fixture, empty);
    CHECK(missing.done && !missing.out.succeeded);
    CHECK(HasOnlyErrorAt(missing.out, MaterialDiagnosticCode::MissingInput, empty));
    CHECK(HasMessage(missing.out, "Missing function output 'Nothing'"));
}

// 속성 집합을 내는 함수 출력은 조명을 받는 모습으로 다시 번역할 수 있게 종류를 알린다. 레이어의
// 출력 노드도 같다.
TEST(MaterialNodePreview_FunctionOutputsKeepTheirKind) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid make = fixture.Add("Material.MakeAttributes");
    fixture.Connect(PreviewConstant3(fixture, 0.1f, 0.2f, 0.3f), "Result", make, "BaseColor");
    const Guid output = AddFunctionOutput(fixture, PreviewFunctionOutput);
    fixture.Connect(make, "Result", output, "A");
    const Guid layer = fixture.Add("Material.LayerOutput");
    fixture.Connect(make, "Result", layer, "A");
    REQUIRE(fixture.ready);
    MaterialTraitsDesc attributes = Traits(BlendMode::Opaque, MaterialDomain::Surface);
    attributes.useMaterialAttributes = true;
    for (const Guid node : {output, layer}) {
        const PreviewRun run(fixture, node);
        CHECK(run.Is(0.1f, 0.2f, 0.3f, 3));
        CHECK(run.out.previewRoot == MaterialPreviewRoot::Attributes);
        const PreviewRun lit(fixture, node, nullptr, attributes, MaterialPreviewRoot::Attributes);
        CHECK(lit.done && lit.out.succeeded);
    }
}

// 속성 집합은 Base Color(없으면 그 기본값 0), shading model은 0이다.
TEST(MaterialNodePreview_AttributesShowBaseColor) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid make = fixture.Add("Material.MakeAttributes");
    fixture.Connect(PreviewConstant3(fixture, 0.1f, 0.2f, 0.3f), "Result", make, "BaseColor");
    fixture.Connect(AddConstant(fixture, 0.9f), "Result", make, "Metallic");
    const Guid empty = fixture.Add("Material.MakeAttributes");
    const Guid model = fixture.Add("Material.ShadingModel", env.Save(ShadingModelProperties{}));
    CHECK(PreviewRun(fixture, make).Is(0.1f, 0.2f, 0.3f, 3));
    CHECK(PreviewRun(fixture, empty).Is(0.0f, 0.0f, 0.0f, 3));
    CHECK(PreviewRun(fixture, model).Is(0.0f, 0.0f, 0.0f, 1));
}

// 잎 표면: slab은 metallic만큼 F0로 가고, Unlit은 방출 색, 고전 preset은 Base Color다(Unlit이면
// 방출 색).
TEST(MaterialNodePreview_SurfaceLeaves) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid dielectric = PreviewSlab(fixture, 0.2f, 0.4f, 0.6f);
    const Guid metal = fixture.Add("Material.SurfaceSlab");
    fixture.Connect(PreviewConstant3(fixture, 0.9f, 0.8f, 0.7f), "Result", metal, "F0");
    const Guid unlit = fixture.Add("Material.SurfaceUnlit");
    fixture.Connect(PreviewConstant3(fixture, 0.3f, 0.2f, 0.1f), "Result", unlit, "EmissiveColor");
    CHECK(PreviewRun(fixture, dielectric).Is(0.2f, 0.4f, 0.6f, 3));
    CHECK(PreviewRun(fixture, metal).Is(0.9f, 0.8f, 0.7f, 3));
    CHECK(PreviewRun(fixture, unlit).Is(0.3f, 0.2f, 0.1f, 3));

    for (const ShadingModelPreset preset :
         {ShadingModelPreset::DefaultLit, ShadingModelPreset::Unlit}) {
        SurfaceFromShadingModelProperties properties;
        properties.shadingModelOverride = preset;
        const Guid classic = fixture.Add("Material.SurfaceFromShadingModel", env.Save(properties));
        fixture.Connect(PreviewConstant3(fixture, 0.1f, 0.2f, 0.3f), "Result", classic,
                        "BaseColor");
        fixture.Connect(PreviewConstant3(fixture, 0.6f, 0.5f, 0.4f), "Result", classic,
                        "EmissiveColor");
        const PreviewRun run(fixture, classic);
        CHECK(preset == ShadingModelPreset::Unlit ? run.Is(0.6f, 0.5f, 0.4f, 3)
                                                  : run.Is(0.1f, 0.2f, 0.3f, 3));
    }
}

// 표면 연산은 색도 같은 방식으로 섞는다: 섞기는 비율대로, 쌓기는 반씩, 더하기·무게·고르기.
TEST(MaterialNodePreview_SurfaceOperators) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid first = PreviewSlab(fixture, 0.2f, 0.0f, 0.4f);
    const Guid second = PreviewSlab(fixture, 0.6f, 0.4f, 0.0f);
    const Guid quarter = AddConstant(fixture, 0.25f);
    const Guid mix = fixture.Add("Material.SurfaceHorizontalMix");
    fixture.Connect(first, "Result", mix, "Background");
    fixture.Connect(second, "Result", mix, "Foreground");
    fixture.Connect(quarter, "Result", mix, "Mix");
    CHECK(PreviewRun(fixture, mix).Is(0.3f, 0.1f, 0.3f, 3));

    const Guid layer = fixture.Add("Material.SurfaceVerticalLayer");
    fixture.Connect(first, "Result", layer, "Top");
    fixture.Connect(second, "Result", layer, "Base");
    CHECK(PreviewRun(fixture, layer).Is(0.4f, 0.2f, 0.2f, 3));

    const Guid sum = fixture.Add("Material.SurfaceAdd");
    fixture.Connect(first, "Result", sum, "A");
    fixture.Connect(second, "Result", sum, "B");
    CHECK(PreviewRun(fixture, sum).Is(0.8f, 0.4f, 0.4f, 3));

    const Guid weight = fixture.Add("Material.SurfaceWeight");
    fixture.Connect(first, "Result", weight, "A");
    fixture.Connect(quarter, "Result", weight, "Weight");
    CHECK(PreviewRun(fixture, weight).Is(0.05f, 0.0f, 0.1f, 3));

    // 무게는 0과 1 사이로 자른다.
    for (const float value : {2.0f, -1.0f}) {
        const Guid outside = fixture.Add("Material.SurfaceWeight");
        fixture.Connect(first, "Result", outside, "A");
        fixture.Connect(AddConstant(fixture, value), "Result", outside, "Weight");
        const PreviewRun run(fixture, outside);
        CHECK(value > 1.0f ? run.Is(0.2f, 0.0f, 0.4f, 3) : run.Is(0.0f, 0.0f, 0.0f, 3));
    }

    // 데칼로 바꾸면 Coverage가 무게다. 이어지지 않은 Coverage는 1이다.
    const Guid covered = fixture.Add("Material.SurfaceToDecal");
    fixture.Connect(first, "Result", covered, "DecalMaterial");
    fixture.Connect(quarter, "Result", covered, "Coverage");
    CHECK(PreviewRun(fixture, covered).Is(0.05f, 0.0f, 0.1f, 3));
    const Guid whole = fixture.Add("Material.SurfaceToDecal");
    fixture.Connect(first, "Result", whole, "DecalMaterial");
    CHECK(PreviewRun(fixture, whole).Is(0.2f, 0.0f, 0.4f, 3));

    SurfaceSelectProperties properties;
    properties.threshold = 0.5f;
    for (const float value : {0.25f, 0.75f}) {
        const Guid select = fixture.Add("Material.SurfaceSelect", env.Save(properties));
        fixture.Connect(first, "Result", select, "A");
        fixture.Connect(second, "Result", select, "B");
        fixture.Connect(AddConstant(fixture, value), "Result", select, "SelectValue");
        const PreviewRun run(fixture, select);
        CHECK(value > properties.threshold ? run.Is(0.6f, 0.4f, 0.0f, 3)
                                           : run.Is(0.2f, 0.0f, 0.4f, 3));
    }
}

// 함께 쓰는 표면은 한 번만 계산한다: 두 입력이 같은 섞기를 겹치면 경로는 두 배씩 늘지만 값의 수는
// 깊이에 비례한다.
TEST(MaterialNodePreview_SharedSurfacesStayLinear) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    constexpr uint32 Depth = 40;
    constexpr usize MaxValues = 4000;
    Guid surface = PreviewSlab(fixture, 0.2f, 0.4f, 0.6f);
    for (uint32 at = 0; at < Depth; ++at) {
        const Guid mix = fixture.Add("Material.SurfaceHorizontalMix");
        fixture.Connect(surface, "Result", mix, "Background");
        fixture.Connect(surface, "Result", mix, "Foreground");
        surface = mix;
    }

    const PreviewRun run(fixture, surface);
    CHECK(run.Is(0.2f, 0.4f, 0.6f, 3));
    CHECK(run.out.module.Values().Size() < MaxValues);
}

// 새 노드의 미리보기 첫 상태는 UE 생성자를 따른다(bCollapsed·bHidePreviewWindow).
TEST(MaterialNodePreview_DefinitionModes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const struct {
        StringView type;
        MaterialNodePreviewMode mode;
    } expected[] = {{"Material.Constant3", MaterialNodePreviewMode::Expanded},
                    {"Material.TextureSample", MaterialNodePreviewMode::Expanded},
                    {"Material.TextureSampleParameter2D", MaterialNodePreviewMode::Expanded},
                    {"Material.VectorParameter", MaterialNodePreviewMode::Expanded},
                    {"Material.Constant", MaterialNodePreviewMode::Collapsed},
                    {"Material.Add", MaterialNodePreviewMode::Collapsed},
                    {"Material.StaticBool", MaterialNodePreviewMode::Hidden},
                    {"Material.FunctionCall", MaterialNodePreviewMode::Hidden}};
    for (const auto& item : expected) {
        const MaterialNodeDefinition* definition = env.catalog.Find(env.Intern(item.type));
        REQUIRE(definition != nullptr);
        CHECK(definition->preview == item.mode);
    }
}

// 값을 바꾸지 않고 이을 수 있는 자리를 알리고(MED49), 그 자리로 번역하면 색으로 바꾸지 않아 조명을
// 받는 표면이 나온다. 색 번역은 Unlit이다.
TEST(MaterialNodePreview_LitRoots) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid color = PreviewConstant3(fixture, 0.1f, 0.2f, 0.3f);
    const Guid make = fixture.Add("Material.MakeAttributes");
    fixture.Connect(color, "Result", make, "BaseColor");
    const Guid slab = PreviewSlab(fixture, 0.2f, 0.4f, 0.6f);
    const Guid model = fixture.Add("Material.ShadingModel", env.Save(ShadingModelProperties{}));
    CHECK(PreviewRun(fixture, color).out.previewRoot == MaterialPreviewRoot::Color);
    CHECK(PreviewRun(fixture, make).out.previewRoot == MaterialPreviewRoot::Attributes);
    CHECK(PreviewRun(fixture, slab).out.previewRoot == MaterialPreviewRoot::Surface);
    CHECK(PreviewRun(fixture, model).out.previewRoot == MaterialPreviewRoot::Color);

    constexpr uint32 UnlitBit = 1u << static_cast<uint32>(ShadingModel::Unlit);
    constexpr uint32 LitBit = 1u << static_cast<uint32>(ShadingModel::DefaultLit);
    MaterialTraitsDesc unlit = Traits(BlendMode::Opaque, MaterialDomain::Surface);
    unlit.shadingModel = ShadingModelPreset::Unlit;
    const PreviewRun flat(fixture, color, nullptr, unlit, MaterialPreviewRoot::Color);
    CHECK(flat.Is(0.1f, 0.2f, 0.3f, 3));
    CHECK(flat.out.shadingModels == UnlitBit);

    MaterialTraitsDesc lit = Traits(BlendMode::Opaque, MaterialDomain::Surface);
    const PreviewRun surface(fixture, slab, nullptr, lit, MaterialPreviewRoot::Surface);
    CHECK(surface.done && surface.out.succeeded);
    CHECK((surface.out.shadingModels & LitBit) != 0);
    CHECK(surface.out.previewRoot == MaterialPreviewRoot::Surface);
    CHECK(surface.out.previewComponents == 0);

    lit.useMaterialAttributes = true;
    const PreviewRun attributes(fixture, make, nullptr, lit, MaterialPreviewRoot::Attributes);
    CHECK(attributes.done && attributes.out.succeeded);
    CHECK(attributes.out.shadingModels == LitBit);
    CHECK(attributes.out.previewRoot == MaterialPreviewRoot::Attributes);
}

// 문서에 없는 노드와 머티리얼 출력 노드는 InvalidArgument다. 종류를 모르는 노드는 그 노드에
// 진단하고, UI 도메인에 없는 값에 닿아도 진단이다.
TEST(MaterialNodePreview_Rejects) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid depth = fixture.Add("Material.SceneDepth");
    const PreviewRun missing(fixture, Guid{9, 9});
    CHECK(!missing.done && missing.done.Error() == ErrorCode::InvalidArgument);
    const PreviewRun output(fixture, OutputNodeId);
    CHECK(!output.done && output.done.Error() == ErrorCode::InvalidArgument);
    const PreviewRun scene(fixture, depth);
    CHECK(scene.done && !scene.out.succeeded && CountErrors(scene.out) > 0);
    const Guid unknown = fixture.Add("Material.NoSuchNode");
    const PreviewRun lost(fixture, unknown);
    CHECK(lost.done && !lost.out.succeeded);
    CHECK(HasOnlyErrorAt(lost.out, MaterialDiagnosticCode::MissingInput, unknown));
}

// 출력 노드의 핀을 고르면 그 핀에 이은 값이 보인다. 속성 집합이면 고른 속성 하나다. 잇지 않은 핀은
// InvalidArgument다.
TEST(MaterialNodePreview_ShowsOutputPins) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const MaterialTraitsDesc traits = Traits(BlendMode::Opaque, MaterialDomain::UserInterface);
    const auto run = [&](StringView pin, StringView attribute) noexcept {
        return PreviewRun(fixture, OutputNodeId, nullptr, traits, MaterialPreviewRoot::Color, pin,
                          attribute);
    };
    fixture.Connect(AddConstant(fixture, 0.25f), "Result", OutputNodeId, "Roughness");
    const Guid make = fixture.Add("Material.MakeAttributes");
    fixture.Connect(PreviewConstant3(fixture, 0.1f, 0.2f, 0.3f), "Result", make, "BaseColor");
    fixture.Connect(AddConstant(fixture, 0.75f), "Result", make, "Metallic");
    fixture.Connect(make, "Result", OutputNodeId, "Attributes");
    CHECK(run("Roughness", {}).Is(0.25f, 0.25f, 0.25f, 1));
    CHECK(run("Attributes", {}).Is(0.1f, 0.2f, 0.3f, 3));
    CHECK(run("Attributes", "Metallic").Is(0.75f, 0.75f, 0.75f, 1));
    CHECK(run("Metallic", {}).done.Error() == ErrorCode::InvalidArgument);
}

} // namespace material_node_preview_tests_file
