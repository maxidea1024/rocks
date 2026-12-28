#include <Base/InitializerList.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/SystemAllocator.h>
#include <MaterialCompiler/MaterialReachQuery.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialSchema/StaticLayerWeightOverride.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

#include "MaterialFunctionFixture.h"
#include "MaterialGraphFixture.h"
#include "MaterialLayerWeightTestNodes.h"
#include "MaterialLayerWeightTestSupport.h"
#include "MaterialMemorySources.h"
#include "MaterialRegisteredEnv.h"

// 칠 layer weight의 정규형과 번역 시험이다(Docs/Design/Terrain 14.6.2절): 엔진 노드로 짠 같은 식과
// IR hash가 같음(픽셀·정점, 항목 하나·둘), 없는 layer, 미리보기, 빈 이름, 빈 weightmap이 없을 때,
// 함수 둘의 같은 layer, 도달 판정.
using namespace rocks;
using namespace rocks::material;
namespace material_layer_weight_tests_file {

using namespace material_function_fixture;
using namespace material_graph_fixture;
using namespace material_node_test_support;

namespace {

constexpr float LayerPreviewWeight = 0.25f;
constexpr uint32 FirstWeightmap = 0;
constexpr uint32 SecondWeightmap = 2;
constexpr Guid LayerFunctionAssets[] = {Guid{0x4c5746ull, 1}, Guid{0x4c5746ull, 2}};
constexpr Guid LayerFunctionOutputId{0x4c5746ull, 3};
constexpr StringView LayerPlaceholderType = "Unreal.MaterialExpressionUnknownForTest";

// 텍스처 샘플이 있고 모두 mode와 공유 Clamp sampler를 쓰는가다.
bool SamplesWith(const MaterialTranslation& out, IrTextureMipMode mode) noexcept {
    bool found = false;
    for (const IrValue& value : out.module.Values()) {
        if (value.op != IrOp::TextureSample) {
            continue;
        }

        found = true;
        if (value.immediate[1] != static_cast<uint64>(mode) ||
            value.immediate[2] != static_cast<uint64>(IrSamplerSource::SharedClamp)) {
            return false;
        }
    }

    return found;
}

Guid AddLayerWeight(GraphFixture& fixture, float layer, float preview = NoPreviewWeight) noexcept {
    return fixture.Add(LayerWeightType, fixture.env.Save(LayerWeightProperties(layer, preview)));
}

// 픽셀(Emissive)이나 정점(WorldPositionOffset) 결과로 낸다.
void EmitWeight(GraphFixture& fixture, Guid node, bool vertex) noexcept {
    if (vertex) {
        fixture.Connect(node, "Result", OutputNodeId, "WorldPositionOffset");
    } else {
        EmitEmissive(fixture, node, "Result");
    }
}

} // namespace

// 순서와 대소문자만 다른 목록 넷은 같은 정규형이다. 같은 항목은 하나로 줄고 번호가 다르면 남는다.
TEST(MaterialLayerWeight_NormalForm) {
    SystemAllocator allocator;
    const TestWeight lists[][5] = {
        {{"Rock", 1}, {"Grass", 0}, {"Grass", 2}, {"Rock", 1}, {"Dirt", 0}},
        {{"grass", 2}, {"DIRT", 0}, {"rock", 1}, {"GRASS", 0}, {"dirt", 0}},
        {{"Dirt", 0}, {"gRass", 0}, {"grAss", 2}, {"rOck", 1}, {"Grass", 2}},
        {{"ROCK", 1}, {"GRASS", 2}, {"GRASS", 0}, {"GRASS", 0}, {"DIRT", 0}},
    };
    const TestWeight expected[] = {{"dirt", 0}, {"grass", 0}, {"grass", 2}, {"rock", 1}};
    for (const auto& list : lists) {
        Array<MaterialStaticLayerWeight> weights(allocator);
        REQUIRE(FillWeights(Span<const TestWeight>(list), weights));
        REQUIRE(weights.Size() == Span<const TestWeight>(expected).Size());
        for (usize index = 0; index < weights.Size(); ++index) {
            CHECK(weights[index].layerName.View() == expected[index].layer);
            CHECK(weights[index].weightmapIndex == expected[index].weightmap);
        }

        // 정규형을 다시 만들어도 그대로다.
        REQUIRE(NormalizeStaticLayerWeights(weights));
        CHECK(weights.Size() == Span<const TestWeight>(expected).Size());
    }

    Array<MaterialStaticLayerWeight> unnamed(allocator);
    REQUIRE(AddStaticLayerWeight("Grass", 0, unnamed));
    REQUIRE(AddStaticLayerWeight(StringView(), 0, unnamed));
    CHECK(NormalizeStaticLayerWeights(unnamed).Error() == ErrorCode::InvalidArgument);
    Array<MaterialStaticLayerWeight> none(allocator);
    CHECK(NormalizeStaticLayerWeights(none));
    CHECK(none.IsEmpty());
}

// 번역한 weight는 엔진 노드로 짠 같은 식과 IR이 같다. 정점 결과도 같다(mip 0, bias 없음).
TEST(MaterialLayerWeight_MatchesBuiltinGraph) {
    RegisteredEnv scene(TestLayerWeightModule());
    REQUIRE(scene.ready);
    const TestWeight one[] = {{"Grass", FirstWeightmap}, {"Rock", SecondWeightmap}};
    const TestWeight two[] = {
        {"Grass", SecondWeightmap}, {"Grass", FirstWeightmap}, {"Rock", FirstWeightmap}};
    struct Case {
        Span<const TestWeight> weights;
        usize terms;
        bool vertex;
    };
    const Case cases[] = {{one, 1, false}, {one, 1, true}, {two, 2, false}, {two, 2, true}};
    for (const Case& item : cases) {
        GraphFixture fixture(scene.env);
        // 노드의 이름은 목록과 대소문자가 다르다.
        EmitWeight(fixture, AddLayerWeight(fixture, GrassOtherCaseLayer), item.vertex);
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, fixture, WeightInput{item.weights}, out));
        REQUIRE(out.succeeded);
        CHECK(SamplesWith(out, item.vertex ? IrTextureMipMode::Level : IrTextureMipMode::Bias));
        CHECK(out.module.Textures().Size() == item.terms);
        for (const IrTexture& texture : out.module.Textures()) {
            CHECK(texture.source == IrTextureSource::Parameter);
            CHECK(texture.sampler == IrTextureSampler::SharedClamp);
            CHECK(texture.defaultAsset == EmptyWeightmapTextureId.value);
        }

        GraphFixture builtin(scene.env);
        Guid weight = AddWeightTerm(builtin, FirstWeightmap, "Grass");
        if (item.terms > 1) {
            const Guid sum = builtin.Add("Material.Add");
            builtin.Connect(weight, "Result", sum, "A");
            builtin.Connect(AddWeightTerm(builtin, SecondWeightmap, "Grass"), "Result", sum, "B");
            weight = builtin.Add("Material.Clamp");
            builtin.Connect(sum, "Result", weight, "Input");
        }

        EmitWeight(builtin, weight, item.vertex);
        MaterialTranslation expected(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, builtin, WeightInput{}, expected));
        REQUIRE(expected.succeeded);
        CHECK(out.module.Hash() == expected.module.Hash());
    }
}

// 정적 스위치를 켠 instance만 weightmap 좌표에 배치 파라미터를 곱하고 더한다(지형 16.5절). 끈
// 값은 없는 것과 IR이 같다.
TEST(MaterialLayerWeight_ScalesTheWeightmapUv) {
    RegisteredEnv scene(TestLayerWeightModule());
    REQUIRE(scene.ready);
    const TestWeight weights[] = {{"Grass", FirstWeightmap}};
    const Optional<bool> switches[] = {{}, false, true};
    for (const bool vertex : {false, true}) {
        for (const Optional<bool>& scales : switches) {
            GraphFixture fixture(scene.env);
            EmitWeight(fixture, AddLayerWeight(fixture, GrassLayer), vertex);
            WeightInput input{weights};
            input.scalesWeightmapUv = scales;
            MaterialTranslation out(scene.env.allocator);
            REQUIRE(TranslateWeights(scene, fixture, input, out));
            REQUIRE(out.succeeded);

            const bool isScaled = scales.HasValue() && scales.Value();
            GraphFixture builtin(scene.env);
            EmitWeight(builtin, AddWeightTerm(builtin, FirstWeightmap, "Grass", isScaled), vertex);
            MaterialTranslation expected(scene.env.allocator);
            REQUIRE(TranslateWeights(scene, builtin, WeightInput{}, expected));
            REQUIRE(expected.succeeded);
            CHECK(out.module.Hash() == expected.module.Hash());
            CHECK(out.module.Parameters().Size() == (isScaled ? 2u : 1u));
            const IrParameterOrigin* const layout = out.module.FindParameterOrigin(
                GeneratedParameterId(WeightmapUvScaleBiasParameterName));
            REQUIRE((layout != nullptr) == isScaled);
            CHECK(!isScaled ||
                  (layout->generated && layout->type == MaterialParameterType::Vector &&
                   layout->defaults[0] == 1.0 && layout->defaults[1] == 1.0 &&
                   layout->defaults[2] == 0.0 && layout->defaults[3] == 0.0));
        }
    }
}

// 만들어진 파라미터의 출처다: 종류, 기본값, 이름, 전역 범위.
TEST(MaterialLayerWeight_GeneratedOrigins) {
    RegisteredEnv scene(TestLayerWeightModule());
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    EmitWeight(fixture, AddLayerWeight(fixture, GrassLayer), false);
    const TestWeight weights[] = {{"Grass", FirstWeightmap}};
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, fixture, WeightInput{weights}, out));
    REQUIRE(out.succeeded);
    REQUIRE(out.module.Parameters().Size() == 1);
    REQUIRE(out.module.Textures().Size() == 1);
    REQUIRE(out.module.ParameterOrigins().Size() == 2);
    const IrParameterOrigin* texture =
        out.module.FindParameterOrigin(GeneratedParameterId("Weightmap0"));
    const IrParameterOrigin* mask =
        out.module.FindParameterOrigin(GeneratedParameterId("LayerMask_grass"));
    REQUIRE(texture != nullptr && mask != nullptr);
    CHECK(out.module.Textures()[0].id == texture->identity);
    CHECK(out.module.Parameters()[0].id == mask->identity);
    for (const IrParameterOrigin* origin : {texture, mask}) {
        CHECK(origin->generated);
        CHECK(origin->owner == GeneratedMaterialParameterOwner.value);
        CHECK(origin->parameterId == origin->identity);
        CHECK(origin->scope == ParameterScopeKind::Global);
        CHECK(origin->callPath.IsEmpty());
    }

    CHECK(texture->name.View() == StringView("Weightmap0"));
    CHECK(texture->type == MaterialParameterType::Texture);
    CHECK(texture->texture == EmptyWeightmapTextureId.value);
    CHECK(mask->name.View() == StringView("LayerMask_grass"));
    CHECK(mask->type == MaterialParameterType::Vector);
    CHECK(mask->texture == Guid{});
    CHECK(mask->defaults[0] == 1.0 && mask->defaults[1] == 0.0 && mask->defaults[2] == 0.0 &&
          mask->defaults[3] == 0.0);
}

// 목록에 없는 layer는 "없음"이고 텍스처를 남기지 않는다. 미리보기는 목록에 없을 때만 상수를 준다.
TEST(MaterialLayerWeight_AbsentAndPreview) {
    RegisteredEnv scene(TestLayerWeightModule());
    REQUIRE(scene.ready);
    const TestWeight grass[] = {{"Grass", FirstWeightmap}};
    // weight가 1로 정해진 layer는 텍스처를 읽지 않는다(지형의 layer 썸네일).
    const TestWeight full[] = {{"Grass", FullLayerWeight}};
    struct Case {
        Span<const TestWeight> weights;
        float layer;
        float previewWeight;
        bool preview;
        // 음수면 상수가 아니라 weightmap을 읽는다.
        float expected;
    };
    const Case cases[] = {
        {{}, GrassLayer, NoPreviewWeight, false, AbsentLayerWeight},
        {grass, RockLayer, NoPreviewWeight, false, AbsentLayerWeight},
        {grass, RockLayer, LayerPreviewWeight, false, AbsentLayerWeight},
        {grass, RockLayer, LayerPreviewWeight, true, LayerPreviewWeight},
        {grass, RockLayer, NoPreviewWeight, true, AbsentLayerWeight},
        {grass, GrassLayer, LayerPreviewWeight, true, -1.0f},
        {full, GrassLayer, NoPreviewWeight, false, 1.0f},
        {full, GrassLayer, LayerPreviewWeight, true, 1.0f},
        {full, RockLayer, NoPreviewWeight, false, AbsentLayerWeight},
    };
    for (const Case& item : cases) {
        GraphFixture fixture(scene.env);
        EmitWeight(fixture, AddLayerWeight(fixture, item.layer, item.previewWeight), false);
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, fixture, WeightInput{item.weights, item.preview}, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveConstant(out) == item.expected);
        CHECK(out.module.Textures().Size() == (item.expected < 0.0f ? 1u : 0u));
        CHECK(out.module.Parameters().Size() == (item.expected < 0.0f ? 1u : 0u));
    }
}

// 진단한 오류는 "없음"으로 넘어가지 않는다: 빈 layer 이름, 빈 weightmap이 없는 번역.
TEST(MaterialLayerWeight_Errors) {
    RegisteredEnv scene(TestLayerWeightModule());
    REQUIRE(scene.ready);
    const TestWeight grass[] = {{"Grass", FirstWeightmap}};
    GraphFixture unnamed(scene.env);
    const Guid unnamedNode = AddLayerWeight(unnamed, UnnamedLayer, LayerPreviewWeight);
    EmitWeight(unnamed, unnamedNode, false);
    for (const bool preview : {false, true}) {
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, unnamed, WeightInput{grass, preview}, out));
        CHECK(!out.succeeded);
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, unnamedNode));
    }

    GraphFixture missing(scene.env);
    const Guid missingNode = AddLayerWeight(missing, GrassLayer);
    EmitWeight(missing, missingNode, false);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, missing, WeightInput{grass, false, false}, out));
    CHECK(!out.succeeded);
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::InvalidProperty, missingNode));
}

// 함수 둘이 대소문자만 다른 같은 layer를 읽으면 파라미터와 텍스처는 하나씩이다.
TEST(MaterialLayerWeight_FunctionsShareParameters) {
    RegisteredEnv scene(TestLayerWeightModule());
    REQUIRE(scene.ready);
    FunctionFixture first(scene.env, LayerFunctionAssets[0], "First");
    FunctionFixture second(scene.env, LayerFunctionAssets[1], "Second");
    MemorySources sources(scene.env.allocator);
    const float layers[] = {GrassLayer, GrassOtherCaseLayer};
    FunctionFixture* const functions[] = {&first, &second};
    GraphFixture main(scene.env);
    const Guid outputs[] = {LayerFunctionOutputId};
    const Guid product = main.Add("Material.Multiply");
    for (usize index = 0; index < Span<FunctionFixture* const>(functions).Size(); ++index) {
        GraphFixture& graph = functions[index]->graph;
        graph.Connect(AddLayerWeight(graph, layers[index]), "Result",
                      AddFunctionOutput(graph, LayerFunctionOutputId), "A");
        REQUIRE(graph.ready);
        REQUIRE(sources.AddFunction(functions[index]->snapshot));
        main.Connect(AddCall(main, LayerFunctionAssets[index], {}, outputs),
                     PinKey(scene.env, LayerFunctionOutputId), product, index == 0 ? "A" : "B");
    }

    EmitWeight(main, product, false);
    const TestWeight weights[] = {{"Grass", FirstWeightmap}};
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, main, WeightInput{weights, false, true, &sources}, out));
    REQUIRE(out.succeeded);
    CHECK(out.module.Textures().Size() == 1);
    CHECK(out.module.Parameters().Size() == 1);
    REQUIRE(out.module.ParameterOrigins().Size() == 2);
    for (const IrParameterOrigin& origin : out.module.ParameterOrigins()) {
        CHECK(origin.scope == ParameterScopeKind::Global);
        CHECK(origin.callPath.IsEmpty());
    }
}

// 이 변형에 없는 layer의 입력은 번역하지 않지만, 도달 판정은 다른 조합을 위해 닿는 것으로 본다.
TEST(MaterialLayerWeight_ReachSeesAbsentLayer) {
    RegisteredEnv scene(TestLayerWeightModule());
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    const Guid blend = fixture.Add(LayerBlendType);
    const Guid placeholder = fixture.Add(LayerPlaceholderType);
    fixture.Connect(AddConstant(fixture, AbsentLayerWeight), "Result", blend, "Base");
    fixture.Connect(placeholder, "Out", blend, "Layer");
    EmitWeight(fixture, blend, false);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, fixture, WeightInput{}, out));
    CHECK(out.succeeded);
    CHECK(EmissiveConstant(out) == AbsentLayerWeight);

    const MaterialTraitsDesc traits = Traits();
    const MaterialTranslationTarget targets[] = {MaterialTranslationTarget{}};
    Array<MaterialReachedNode> reached(scene.env.allocator);
    REQUIRE(FindReachingUnknownNodes(scene.env.allocator, scene.InputOf(fixture, traits), targets,
                                     reached));
    REQUIRE(reached.Size() == 1);
    CHECK(reached[0].node == placeholder);

    // Base 쪽도 닿는다(weight가 1로 접히면 사라진다).
    GraphFixture under(scene.env);
    const Guid upper = under.Add(LayerBlendType);
    const Guid below = under.Add(LayerPlaceholderType);
    under.Connect(below, "Out", upper, "Base");
    under.Connect(AddConstant(under, AbsentLayerWeight), "Result", upper, "Layer");
    EmitWeight(under, upper, false);
    reached.Clear();
    REQUIRE(FindReachingUnknownNodes(scene.env.allocator, scene.InputOf(under, traits), targets,
                                     reached));
    REQUIRE(reached.Size() == 1);
    CHECK(reached[0].node == below);

    // weight가 1로 정해진 변형에서 물어도 같다.
    const TestWeight full[] = {{"Grass", FullLayerWeight}};
    Array<MaterialStaticLayerWeight> list(scene.env.allocator);
    REQUIRE(FillWeights(full, list));
    MaterialTranslationInput whole = scene.InputOf(under, traits);
    whole.layerWeights = list.View();
    reached.Clear();
    REQUIRE(FindReachingUnknownNodes(scene.env.allocator, whole, targets, reached));
    REQUIRE(reached.Size() == 1);
    CHECK(reached[0].node == below);
}

} // namespace material_layer_weight_tests_file
