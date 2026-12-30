#include <MaterialCompiler/MaterialReachQuery.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialSchema/Nodes/Parameters/StaticSwitchParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/StaticSwitchParameterProperties.h>
#include <MaterialSchema/Nodes/Switches/StaticSwitchProperties.generated.h>
#include <MaterialSchema/Nodes/Switches/StaticSwitchProperties.h>

#include "MaterialFunctionFixture.h"
#include "MaterialGraphFixture.h"
#include "MaterialMemorySources.h"

// 자리 노드 도달 판정 시험이다(Docs/Design/MaterialSystem 5.4절 V12 개정 65 — Unreal 교환
// UXR14): 무조건 닿음, 연결 없음, static 스위치 두 종류의 고르지 않은 가지(판정은 닿음, 보통 번역은
// 진단 없음), 타입이 다른 가지·Value 입력 위쪽, 함수 안 자리 노드의 원본 위치, 대상이 가르는 품질
// 스위치(대상을 합칠 때만 닿음)와 정렬·중복 없음, 빈 대상 거부.
using namespace rocks;
using namespace rocks::material;
namespace material_reach_query_tests_file {

using namespace material_graph_fixture;
using namespace material_function_fixture;

namespace {

// 카탈로그에 없는 노드 종류다(교환 자리 노드 모양 — 핀 키는 자유).
constexpr StringView PlaceholderType = "Unreal.MaterialExpressionUnknownForTest";
constexpr StringView PlaceholderPin = "Out";
constexpr Guid SwitchParameterId{0x52454143484eull, 1};
constexpr Guid ReachFunctionAsset{0x52454143484eull, 2};
constexpr Guid ReachFunctionOutputId{0x52454143484eull, 3};
constexpr float Quarter = 0.25f;

MaterialTranslationInput InputOf(GraphFixture& fixture, const MaterialTraitsDesc& traits) noexcept {
    return MaterialTranslationInput{fixture.document, fixture.env.catalog, fixture.env.names,
                                    traits,           TestAssetId,         {}};
}

Result<void> Reach(GraphFixture& fixture, Span<const MaterialTranslationTarget> targets,
                   Array<MaterialReachedNode>& out,
                   const MaterialSourceProvider* sources = nullptr) noexcept {
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslationInput input = InputOf(fixture, traits);
    input.sources = sources;
    return FindReachingUnknownNodes(fixture.env.allocator, input, targets, out);
}

bool Has(const Array<MaterialReachedNode>& reached, Guid node, Guid asset = TestAssetId) noexcept {
    for (const MaterialReachedNode& item : reached) {
        if (item.node == node && item.graph == MainGraphId && item.asset == asset) {
            return true;
        }
    }

    return false;
}

// 보통 번역(static 값으로 한 가지)의 UnknownNode 진단 수다.
usize PlainUnknown(GraphFixture& fixture) noexcept {
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslation out(fixture.env.allocator);
    if (!TranslateMaterial(fixture.env.allocator, InputOf(fixture, traits), out)) {
        return ~usize{0};
    }

    usize count = 0;
    for (const nodegraph::GraphDiagnostic& diagnostic : out.diagnostics.items) {
        count +=
            diagnostic.code == static_cast<uint32>(MaterialDiagnosticCode::UnknownNode) ? 1 : 0;
    }

    return count;
}

} // namespace

TEST(MaterialReach_PlainAndUnconnected) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid reached = fixture.Add(PlaceholderType);
    const Guid lonely = fixture.Add(PlaceholderType);
    fixture.Connect(reached, PlaceholderPin, OutputNodeId, "AmbientOcclusion");
    REQUIRE(fixture.ready);
    const MaterialTranslationTarget targets[] = {MaterialTranslationTarget{}};
    Array<MaterialReachedNode> out(env.allocator);
    REQUIRE(Reach(fixture, targets, out));
    REQUIRE(out.Size() == 1);
    CHECK(Has(out, reached) && !Has(out, lonely));

    // 대상이 없으면 거부한다.
    CHECK(Reach(fixture, Span<const MaterialTranslationTarget>(), out).Error() ==
          ErrorCode::InvalidArgument);
}

// static 스위치의 고르지 않은 가지는 보통 번역이 보지 않지만(진단 없음) 판정은 닿음이다 —
// StaticSwitchParameter(기본 false → B)와 StaticSwitch(기본 true → A) 둘.
TEST(MaterialReach_StaticBranches) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    StaticSwitchParameterProperties parameter;
    parameter.parameterName = env.Intern("Detail");
    parameter.parameterId = SwitchParameterId;
    parameter.defaultValue = false;
    StaticSwitchProperties plain;
    plain.defaultValue = true;

    GraphFixture fixture(env);
    const Guid byParameter = fixture.Add("Material.StaticSwitchParameter", env.Save(parameter));
    const Guid hiddenA = fixture.Add(PlaceholderType);
    fixture.Connect(hiddenA, PlaceholderPin, byParameter, "A");
    fixture.Connect(AddConstant(fixture, Quarter), "Result", byParameter, "B");
    fixture.Connect(byParameter, "Result", OutputNodeId, "AmbientOcclusion");
    const Guid byValue = fixture.Add("Material.StaticSwitch", env.Save(plain));
    const Guid hiddenB = fixture.Add(PlaceholderType);
    fixture.Connect(AddConstant(fixture, Quarter), "Result", byValue, "A");
    fixture.Connect(hiddenB, PlaceholderPin, byValue, "B");
    fixture.Connect(byValue, "Result", OutputNodeId, "PixelDepthOffset");
    REQUIRE(fixture.ready);

    CHECK(PlainUnknown(fixture) == 0);
    const MaterialTranslationTarget targets[] = {MaterialTranslationTarget{}};
    Array<MaterialReachedNode> out(env.allocator);
    REQUIRE(Reach(fixture, targets, out));
    REQUIRE(out.Size() == 2);
    CHECK(Has(out, hiddenA) && Has(out, hiddenB));
}

// 타입이 다른 가지(TextureCoordinate float2 대 자리 노드)와 static이 아닌 Value 입력(자리 노드)의
// 위쪽도 닿는다 — 판정은 값 타입을 맞추지 않는다.
TEST(MaterialReach_WidthAndValue) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    StaticSwitchProperties plain;
    plain.defaultValue = true;
    GraphFixture fixture(env);
    const Guid uv = fixture.Add("Material.TextureCoordinate");
    const Guid wide = fixture.Add("Material.StaticSwitch", env.Save(plain));
    const Guid hiddenWide = fixture.Add(PlaceholderType);
    fixture.Connect(uv, "Result", wide, "A");
    fixture.Connect(hiddenWide, PlaceholderPin, wide, "B");
    const Guid dot = fixture.Add("Material.DotProduct");
    fixture.Connect(wide, "Result", dot, "A");
    fixture.Connect(uv, "Result", dot, "B");
    fixture.Connect(dot, "Result", OutputNodeId, "AmbientOcclusion");
    const Guid byValue = fixture.Add("Material.StaticSwitch", env.Save(plain));
    const Guid hiddenValue = fixture.Add(PlaceholderType);
    fixture.Connect(hiddenValue, PlaceholderPin, byValue, "Value");
    fixture.Connect(AddConstant(fixture, Quarter), "Result", byValue, "A");
    fixture.Connect(AddConstant(fixture, Quarter), "Result", byValue, "B");
    fixture.Connect(byValue, "Result", OutputNodeId, "PixelDepthOffset");
    REQUIRE(fixture.ready);
    const MaterialTranslationTarget targets[] = {MaterialTranslationTarget{}};
    Array<MaterialReachedNode> out(env.allocator);
    REQUIRE(Reach(fixture, targets, out));
    REQUIRE(out.Size() == 2);
    CHECK(Has(out, hiddenWide) && Has(out, hiddenValue));
}

// 함수 안 자리 노드는 (함수 에셋, 함수 그래프, 원본 노드)로 보고한다.
TEST(MaterialReach_InsideFunction) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, ReachFunctionAsset, "F");
    const Guid output = AddFunctionOutput(function.graph, ReachFunctionOutputId);
    const Guid hidden = function.graph.Add(PlaceholderType);
    function.graph.Connect(hidden, PlaceholderPin, output, "A");
    REQUIRE(function.graph.ready);
    MemorySources sources(env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    GraphFixture main(env);
    const Guid outputs[] = {ReachFunctionOutputId};
    const Guid call = AddCall(main, ReachFunctionAsset, Span<const Guid>(), outputs);
    main.Connect(call, PinKey(env, ReachFunctionOutputId), OutputNodeId, "AmbientOcclusion");
    REQUIRE(main.ready);
    const MaterialTranslationTarget targets[] = {MaterialTranslationTarget{}};
    Array<MaterialReachedNode> out(env.allocator);
    REQUIRE(Reach(main, targets, out, &sources));
    REQUIRE(out.Size() == 1);
    CHECK(Has(out, hidden, ReachFunctionAsset));
}

// 품질 스위치는 대상이 가른다: High 대상만이면 Low 입력의 자리 노드는 닿지 않고, Low 대상을 더하면
// 닿는다. 두 대상에서 모두 닿는 노드는 한 번이고 결과는 (graph, node) 순이다.
TEST(MaterialReach_TargetsUnion) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid quality = fixture.Add("Material.QualitySwitch");
    const Guid lowOnly = fixture.Add(PlaceholderType);
    const Guid always = fixture.Add(PlaceholderType);
    fixture.Connect(AddConstant(fixture, Quarter), "Result", quality, "Default");
    fixture.Connect(lowOnly, PlaceholderPin, quality, "Low");
    fixture.Connect(quality, "Result", OutputNodeId, "AmbientOcclusion");
    fixture.Connect(always, PlaceholderPin, OutputNodeId, "PixelDepthOffset");
    REQUIRE(fixture.ready);

    MaterialTranslationTarget high;
    high.quality = MaterialQualityLevel::High;
    MaterialTranslationTarget low;
    low.quality = MaterialQualityLevel::Low;
    Array<MaterialReachedNode> out(env.allocator);
    const MaterialTranslationTarget highOnly[] = {high};
    REQUIRE(Reach(fixture, highOnly, out));
    REQUIRE(out.Size() == 1);
    CHECK(Has(out, always) && !Has(out, lowOnly));

    const MaterialTranslationTarget both[] = {high, low};
    REQUIRE(Reach(fixture, both, out));
    REQUIRE(out.Size() == 2);
    CHECK(Has(out, always) && Has(out, lowOnly));
    CHECK(GuidLess(out[0].node, out[1].node));
}

} // namespace material_reach_query_tests_file
