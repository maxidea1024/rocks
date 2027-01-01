#include "MaterialCollapsedGraphFixture.h"
#include "MaterialFunctionFixture.h"

#include <MaterialCompiler/MaterialFunctionCallPins.h>
#include <MaterialCompiler/MaterialTextureSamplerType.h>
#include <MaterialSchema/Nodes/MaterialAttributes/LayerStackInput.h>
#include <NodeGraph/NodePropertyWriter.h>

// 편집기가 쓰는 번역 조각의 시험이다(Docs/Design/MaterialEditor 9.2절 MEN7·MEN7a): 함수 문서의
// 입출력을 호출 노드 속성으로 쓰기(정렬·레이어 출력·미리보기 기본값), 텍스처에 맞는 샘플러 종류.
namespace material_function_call_pins_tests_file {

using namespace rocks;
using namespace rocks::material;
using namespace material_function_fixture;

constexpr Guid CallPinsFunction{0x4350, 1};
constexpr Guid CallPinsFirst{0x4350, 10};
constexpr Guid CallPinsSecond{0x4350, 11};
constexpr Guid CallPinsThird{0x4350, 12};
constexpr Guid CallPinsResult{0x4350, 20};
constexpr Guid CallPinsLayer{0x4350, 21};

// function을 호출 노드 속성으로 쓰고 읽는다.
Result<void> ReadCallPinsOf(TranslatorEnv& env, const nodegraph::GraphDocument& function,
                            FunctionCallProperties& out) noexcept {
    nodegraph::NodePropertyWriter writer(env.allocator,
                                         GeneratedType<FunctionCallProperties>::Schema());
    if (auto written =
            WriteMaterialFunctionCallPins(env.allocator, env.names, env.catalog, function, writer);
        !written) {
        return written;
    }

    auto bytes = writer.Finish();
    auto lease =
        env.types.AcquireValueType(GeneratedType<FunctionCallProperties>::Id(), TypeKind::Struct);
    if (!bytes || !lease) {
        return Result<void>::Failure(!bytes ? bytes.Error() : lease.Error());
    }

    return LoadStructRecord(env.allocator, env.objects, env.objects.OwnerAccess(),
                            bytes.Value().View(), lease.Value(), &out);
}

// sortPriority 순서(같으면 노드 순)로 쓰고, 이름·타입·미리보기 기본값·id가 함수 노드와 같다. 레이어
// 출력도 출력이다.
TEST(MaterialCompiler_FunctionCallPins) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, CallPinsFunction, "Pins");
    const auto input = [&](Guid id, StringView name, int32 priority, FunctionInputType type,
                           bool preview) noexcept {
        FunctionInputProperties properties(env.allocator);
        properties.inputName = env.Intern(name);
        properties.inputType = type;
        properties.usePreviewValueAsDefault = preview;
        properties.sortPriority = priority;
        properties.id = id;
        (void)function.graph.Add("Material.FunctionInput", env.Save(properties));
    };
    input(CallPinsFirst, "Late", 5, FunctionInputType::Scalar, false);
    input(CallPinsSecond, "Early", 1, FunctionInputType::Vector3, true);
    input(CallPinsThird, "Later", 5, FunctionInputType::Texture2D, false);
    (void)AddFunctionOutput(function.graph, CallPinsResult, "Result");
    (void)AddLayerOutput(function.graph, CallPinsLayer, "Layer");
    REQUIRE(function.graph.ready);

    FunctionCallProperties call(env.allocator);
    REQUIRE(ReadCallPinsOf(env, function.graph.document, call));
    REQUIRE(call.inputs.Size() == 3 && call.outputs.Size() == 2);
    CHECK(call.inputs[0].id == CallPinsSecond && call.inputs[0].inputName == env.Intern("Early"));
    CHECK(call.inputs[0].inputType == FunctionInputType::Vector3);
    CHECK(call.inputs[0].usePreviewValueAsDefault);
    CHECK(call.inputs[1].id == CallPinsFirst && !call.inputs[1].usePreviewValueAsDefault);
    CHECK(call.inputs[2].id == CallPinsThird);
    CHECK(call.inputs[2].inputType == FunctionInputType::Texture2D);
    CHECK(call.outputs[0].id == CallPinsResult &&
          call.outputs[0].outputName == env.Intern("Result"));
    CHECK(call.outputs[1].id == CallPinsLayer && call.outputs[1].outputName == env.Intern("Layer"));

    // 주 그래프가 없는 문서는 읽지 못한다.
    const nodegraph::GraphDocument empty(env.allocator);
    FunctionCallProperties none(env.allocator);
    CHECK(ReadCallPinsOf(env, empty, none).Error() == ErrorCode::NotFound);
}

// 접힌 그래프를 펼치지 못해도(여기서는 고리) 그 안의 입력이 핀에서 빠지지 않는다.
TEST(MaterialCompiler_FunctionCallPinsOfABrokenCollapsedGraph) {
    using namespace material_collapsed_fixture;
    TranslatorEnv env;
    REQUIRE(env.ready);
    FunctionFixture function(env, CallPinsFunction, "Pins");
    const Collapsed collapsed = AddCollapsed(function.graph, 0, Guid{0x4350, 30});
    ConnectIn(function.graph, collapsed.graphIndex, collapsed.input, InKey, collapsed.output,
              OutKey);
    function.graph.Connect(collapsed.node, OutKey, collapsed.node, InKey);
    FunctionInputProperties properties(env.allocator);
    properties.inputName = env.Intern("Inside");
    properties.inputType = FunctionInputType::Scalar;
    properties.id = CallPinsFirst;
    (void)AddNodeTo(function.graph, collapsed.graphIndex, "Material.FunctionInput",
                    env.Save(properties));
    (void)AddFunctionOutput(function.graph, CallPinsResult, "Result");
    REQUIRE(function.graph.ready);

    FunctionCallProperties call(env.allocator);
    REQUIRE(ReadCallPinsOf(env, function.graph.document, call));
    REQUIRE(call.inputs.Size() == 1 && call.outputs.Size() == 1);
    CHECK(call.inputs[0].id == CallPinsFirst && call.outputs[0].id == CallPinsResult);
}

// Layer Stack이 받는 입력이다. 혼합의 위·아래와 StaticBool은 빼고, 이름(대소문자 무시)과 종류가
// 모두 같은 것은 하나다. 함수를 차례로 모으고, 읽지 못하면 앞에서 모은 것은 그대로다.
TEST(MaterialCompiler_LayerStackInputs) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    const auto input = [&env](FunctionFixture& function, uint64 id, StringView name,
                              FunctionInputType type,
                              BlendInputRelevance relevance = BlendInputRelevance::General) {
        FunctionInputProperties properties(env.allocator);
        properties.inputName = env.Intern(name);
        properties.inputType = type;
        properties.blendInputRelevance = relevance;
        properties.id = Guid{0x4351, id};
        (void)function.graph.Add("Material.FunctionInput", env.Save(properties));
    };
    FunctionFixture layer(env, CallPinsFunction, "Layer");
    input(layer, 1, "Tint", FunctionInputType::Vector3);
    input(layer, 2, "Use Tint", FunctionInputType::StaticBool);
    input(layer, 3, "Tint", FunctionInputType::Scalar);
    FunctionFixture blend(env, Guid{0x4350, 2}, "Blend");
    input(blend, 4, "Top", FunctionInputType::MaterialAttributes, BlendInputRelevance::Top);
    input(blend, 5, "Bottom", FunctionInputType::MaterialAttributes, BlendInputRelevance::Bottom);
    input(blend, 6, "TINT", FunctionInputType::Vector3);
    input(blend, 7, "Alpha", FunctionInputType::Scalar);
    REQUIRE(layer.graph.ready && blend.graph.ready);

    Array<LayerStackInput> inputs(env.allocator);
    const auto collect = [&](const nodegraph::GraphDocument& function) noexcept {
        return CollectLayerStackInputs(env.allocator, env.names, env.catalog, function, inputs);
    };
    REQUIRE(collect(layer.graph.document));
    REQUIRE(collect(blend.graph.document));
    REQUIRE(inputs.Size() == 3);
    CHECK(inputs[0].inputName == env.Intern("Tint"));
    CHECK(inputs[0].inputType == FunctionInputType::Vector3);
    CHECK(inputs[1].inputName == env.Intern("Tint"));
    CHECK(inputs[1].inputType == FunctionInputType::Scalar);
    CHECK(inputs[2].inputName == env.Intern("Alpha"));
    CHECK(inputs[2].inputType == FunctionInputType::Scalar);

    const nodegraph::GraphDocument empty(env.allocator);
    CHECK(collect(empty).Error() == ErrorCode::NotFound && inputs.Size() == 3);
}

// 텍스처 설정마다 UE GetSamplerTypeForTexture와 같은 종류다.
TEST(MaterialCompiler_TextureSamplerType) {
    const struct {
        TextureCompressionSettings compression;
        bool srgb;
        SamplerType flat;
        SamplerType streamed;
    } cases[] = {
        {TextureCompressionSettings::Default, true, SamplerType::Color, SamplerType::VirtualColor},
        {TextureCompressionSettings::Default, false, SamplerType::LinearColor,
         SamplerType::VirtualLinearColor},
        {TextureCompressionSettings::Normalmap, false, SamplerType::Normal,
         SamplerType::VirtualNormal},
        {TextureCompressionSettings::Grayscale, true, SamplerType::Grayscale,
         SamplerType::VirtualGrayscale},
        {TextureCompressionSettings::Grayscale, false, SamplerType::LinearGrayscale,
         SamplerType::VirtualLinearGrayscale},
        {TextureCompressionSettings::Alpha, false, SamplerType::Alpha, SamplerType::VirtualAlpha},
        {TextureCompressionSettings::Masks, false, SamplerType::Masks, SamplerType::VirtualMasks},
        {TextureCompressionSettings::DistanceFieldFont, false, SamplerType::DistanceFieldFont,
         SamplerType::DistanceFieldFont},
    };
    for (const auto& item : cases) {
        MaterialTextureFacts facts;
        facts.kind = IrTextureKind::Texture2D;
        facts.compression = item.compression;
        facts.srgb = item.srgb;
        CHECK(MaterialTextureSamplerType(facts) == item.flat);
        facts.virtualTexture = true;
        CHECK(MaterialTextureSamplerType(facts) == item.streamed);
        CHECK(MaterialTextureSamplerType(facts, true) == item.flat);
        // 데이터 그룹은 압축 설정보다 먼저다.
        facts.lodGroup = TextureGroup::SixteenBitData;
        CHECK(MaterialTextureSamplerType(facts) == SamplerType::Data);
        facts.kind = IrTextureKind::External;
        CHECK(MaterialTextureSamplerType(facts) == SamplerType::External);
    }
}

} // namespace material_function_call_pins_tests_file
