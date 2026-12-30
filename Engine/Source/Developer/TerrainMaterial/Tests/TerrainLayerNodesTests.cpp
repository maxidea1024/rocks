#include "TerrainMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <Terrain/TerrainEngineAssetIds.h>
#include <TerrainMaterial/Nodes/TerrainLayerSampleProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerSwitchProperties.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerWeightProperties.generated.h>

// Terrain.LayerWeight, LayerSample, LayerSwitch, VisibilityMask의 번역 시험이다(Docs/Design/Terrain
// 14.6.3절): layer가 있을 때, 없을 때, 미리보기를 엔진 노드로 짠 식과 대조한다.
namespace rocks::terrain_material_test {

namespace terrain_layer_nodes_tests_file {

namespace {

constexpr float BaseValue = 0.3f;
constexpr float LayerValue = 0.7f;
constexpr float DefaultSpecular = 0.5f;
constexpr float PreviewWeight = 0.5f;
constexpr Vec3 BaseConstant{0.25f, 0.5f, 0.75f};
constexpr StringView AbsentLayer = "Dirt";

template <typename Properties>
Guid AddTerrainNode(GraphFixture& fixture, StringView type, const Properties& properties) noexcept {
    const Array<uint8> bytes = fixture.env.Save(properties);
    fixture.ready = fixture.ready && !bytes.IsEmpty();
    return fixture.Add(type, bytes);
}

Guid AddWeightNode(GraphFixture& fixture, StringView layer, float preview = 0.0f) noexcept {
    TerrainLayerWeightProperties properties;
    properties.parameterName = fixture.env.Intern(layer);
    properties.previewWeight = preview;
    properties.constBase = BaseConstant;
    return AddTerrainNode(fixture, TerrainLayerWeightNodeType, properties);
}

Guid AddSampleNode(GraphFixture& fixture, StringView layer, float preview = 0.0f) noexcept {
    TerrainLayerSampleProperties properties;
    properties.parameterName = fixture.env.Intern(layer);
    properties.previewWeight = preview;
    return AddTerrainNode(fixture, TerrainLayerSampleNodeType, properties);
}

Guid AddSwitchNode(GraphFixture& fixture, StringView layer, bool previewUsed = true) noexcept {
    TerrainLayerSwitchProperties properties;
    properties.parameterName = fixture.env.Intern(layer);
    properties.previewUsed = previewUsed;
    return AddTerrainNode(fixture, TerrainLayerSwitchNodeType, properties);
}

} // namespace

// Base + Layer × weight다. Base가 연결되지 않으면 constBase, Layer가 연결되지 않으면 Base만이다.
TEST(TerrainLayerWeight_Numbers) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    struct Case {
        bool base;
        bool layer;
    };
    const Case cases[] = {{true, true}, {false, true}, {true, false}, {false, false}};
    for (const Case& item : cases) {
        CHECK(MatchesBuiltin(
            scene, WeightInput{PaintedLayers},
            [&](GraphFixture& fixture, GraphMath& math) noexcept {
                const Guid node = AddWeightNode(fixture, "Grass");
                if (item.base) {
                    math.Connect(math.Varying(BaseValue), node, "Base");
                }

                if (item.layer) {
                    math.Connect(math.Varying(LayerValue), node, "Layer");
                }

                return Term{node};
            },
            [&](GraphMath& math) noexcept {
                const Term base = item.base ? math.Varying(BaseValue) : math.Constant(BaseConstant);
                return item.layer
                           ? math.Add(base, math.Multiply(math.Varying(LayerValue),
                                                          math.Weight("Grass", GrassWeightmap)))
                           : base;
            }));
    }
}

// 없는 layer면 Base이고 Layer 입력은 번역하지 않는다. 미리보기 weight는 0도 "있음"이다.
TEST(TerrainLayerWeight_AbsentAndPreview) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    CHECK(MatchesBuiltin(
        scene, WeightInput{PaintedLayers},
        [](GraphFixture& fixture, GraphMath& math) noexcept {
            const Guid node = AddWeightNode(fixture, AbsentLayer, PreviewWeight);
            math.Connect(math.Varying(BaseValue), node, "Base");
            math.Connect(Term{fixture.Add(UnknownNodeType), "Out"}, node, "Layer");
            return Term{node};
        },
        [](GraphMath& math) noexcept { return math.Varying(BaseValue); }));
    for (const float preview : {PreviewWeight, 0.0f}) {
        CHECK(MatchesBuiltin(
            scene, WeightInput{{}, true},
            [&](GraphFixture& fixture, GraphMath& math) noexcept {
                const Guid node = AddWeightNode(fixture, AbsentLayer, preview);
                math.Connect(math.Varying(BaseValue), node, "Base");
                math.Connect(math.Varying(LayerValue), node, "Layer");
                return Term{node};
            },
            [&](GraphMath& math) noexcept {
                return math.Add(math.Varying(BaseValue),
                                math.Multiply(math.Varying(LayerValue), math.Constant(preview)));
            }));
    }
}

// 속성 집합: 한쪽이라도 설정한 속성을 섞고 설정하지 않은 쪽은 기본값이다. 아무도 설정하지 않은
// 속성은 그대로다. 숫자와 섞으면 오류다.
TEST(TerrainLayerWeight_Attributes) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    for (const bool baseSet : {true, false}) {
        CHECK(MatchesBuiltin(
            scene, WeightInput{PaintedLayers},
            [&](GraphFixture& fixture, GraphMath& math) noexcept {
                const Guid node = AddWeightNode(fixture, "Grass");
                math.Connect(math.Attributes("Specular", math.Varying(LayerValue)), node, "Layer");
                if (baseSet) {
                    math.Connect(math.Attributes("Specular", math.Varying(BaseValue)), node,
                                 "Base");
                }

                return math.ReadAttribute(Term{node}, "Specular");
            },
            [&](GraphMath& math) noexcept {
                const Term base =
                    baseSet ? math.Varying(BaseValue) : math.Constant(DefaultSpecular);
                return math.Add(base, math.Multiply(math.Varying(LayerValue),
                                                    math.Weight("Grass", GrassWeightmap)));
            }));
    }

    GraphFixture unset(scene.env);
    GraphMath unsetMath(unset);
    const Guid node = AddWeightNode(unset, "Grass");
    unsetMath.Connect(unsetMath.Attributes("Metallic", unsetMath.Varying(LayerValue)), node,
                      "Layer");
    unsetMath.Emit(unsetMath.ReadAttribute(Term{node}, "Specular"));
    MaterialTranslation unsetOut(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, unset, WeightInput{PaintedLayers}, unsetOut));
    REQUIRE(unsetOut.succeeded);
    CHECK(EmissiveConstant(unsetOut) == DefaultSpecular);

    GraphFixture mixed(scene.env);
    GraphMath mixedMath(mixed);
    const Guid mixedNode = AddWeightNode(mixed, "Grass");
    mixedMath.Connect(mixedMath.Varying(BaseValue), mixedNode, "Base");
    mixedMath.Connect(mixedMath.Attributes("Specular", mixedMath.Varying(LayerValue)), mixedNode,
                      "Layer");
    mixedMath.Emit(Term{mixedNode});
    MaterialTranslation mixedOut(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, mixed, WeightInput{PaintedLayers}, mixedOut));
    CHECK(HasOnlyErrorAt(mixedOut, MaterialDiagnosticCode::TypeMismatch, mixedNode));
    CHECK(HasMessage(mixedOut, MixedInputsMessage));
}

// weight 그대로이고, 없으면 0, 미리보기면 previewWeight다.
TEST(TerrainLayerSample_Weights) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    struct Case {
        WeightInput input;
        StringView layer;
        // 음수면 칠한 weight다.
        float expected;
    };
    const Case cases[] = {
        {WeightInput{PaintedLayers}, "Grass", -1.0f},
        {WeightInput{PaintedLayers}, AbsentLayer, 0.0f},
        {WeightInput{{}, true}, "Grass", PreviewWeight},
    };
    for (const Case& item : cases) {
        CHECK(MatchesBuiltin(
            scene, item.input,
            [&](GraphFixture& fixture, GraphMath&) noexcept {
                return Term{AddSampleNode(fixture, item.layer, PreviewWeight)};
            },
            [&](GraphMath& math) noexcept {
                return item.expected < 0.0f ? math.Weight("Grass", GrassWeightmap)
                                            : math.Constant(item.expected);
            }));
    }
}

// layer가 있으면 LayerUsed, 없으면 LayerNotUsed다. 고르지 않은 쪽의 오류 노드는 진단하지 않는다.
TEST(TerrainLayerSwitch_ChoosesOneInput) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    struct Case {
        WeightInput input;
        StringView layer;
        bool previewUsed;
        bool used;
    };
    const Case cases[] = {
        {WeightInput{PaintedLayers}, "Grass", false, true},
        {WeightInput{PaintedLayers}, AbsentLayer, true, false},
        {WeightInput{{}, true}, "Grass", true, true},
        {WeightInput{{}, true}, "Grass", false, false},
    };
    for (const Case& item : cases) {
        const StringView chosen = item.used ? "LayerUsed" : "LayerNotUsed";
        const StringView other = item.used ? "LayerNotUsed" : "LayerUsed";
        CHECK(MatchesBuiltin(
            scene, item.input,
            [&](GraphFixture& fixture, GraphMath& math) noexcept {
                const Guid node = AddSwitchNode(fixture, item.layer, item.previewUsed);
                math.Connect(math.Varying(LayerValue), node, chosen);
                math.Connect(Term{fixture.Add(UnknownNodeType), "Out"}, node, other);
                return Term{node};
            },
            [](GraphMath& math) noexcept { return math.Varying(LayerValue); }));

        // 고른 쪽의 연결이 없으면 오류다.
        GraphFixture missing(scene.env);
        GraphMath math(missing);
        const Guid node = AddSwitchNode(missing, item.layer, item.previewUsed);
        math.Connect(math.Varying(LayerValue), node, other);
        math.Emit(Term{node});
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, missing, item.input, out));
        CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::MissingInput, node));
    }
}

// 스위치도 속성 집합과 숫자를 섞지 못한다.
TEST(TerrainLayerSwitch_MixedInputs) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    GraphMath math(fixture);
    const Guid node = AddSwitchNode(fixture, "Grass");
    math.Connect(math.Varying(LayerValue), node, "LayerUsed");
    math.Connect(math.Attributes("Specular", math.Varying(BaseValue)), node, "LayerNotUsed");
    math.Emit(Term{node});
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(TranslateWeights(scene, fixture, WeightInput{PaintedLayers}, out));
    CHECK(HasOnlyErrorAt(out, MaterialDiagnosticCode::TypeMismatch, node));
    CHECK(HasMessage(out, MixedInputsMessage));
}

// 구멍 layer가 있으면 1 − weight, 없거나 미리보기면 1이다.
TEST(TerrainVisibilityMask_HoleLayer) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    const TestWeight holes[] = {{EngineTerrainHoleLayerName, RockWeightmap}};
    const auto terrain = [](GraphFixture& fixture, GraphMath&) noexcept {
        return Term{fixture.Add(TerrainVisibilityMaskNodeType)};
    };
    CHECK(MatchesBuiltin(scene, WeightInput{holes}, terrain, [](GraphMath& math) noexcept {
        return math.Subtract(math.Constant(1.0f),
                             math.Weight(EngineTerrainHoleLayerName, RockWeightmap));
    }));
    const auto visible = [](GraphMath& math) noexcept { return math.Constant(1.0f); };
    CHECK(MatchesBuiltin(scene, WeightInput{PaintedLayers}, terrain, visible));
    CHECK(MatchesBuiltin(scene, WeightInput{{}, true}, terrain, visible));
}

// 불투명 머티리얼의 OpacityMask는 구멍 조합만 읽는다. 위쪽에 구멍 mask가 있으면 쓰이지 않는
// 핀이라고 경고하지 않고, 핀 아래는 번역하지 않는다. mask가 아닌 값과 다른 블렌드 모드는 전처럼
// 경고한다.
TEST(TerrainVisibilityMask_OpaqueMaterial) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    enum class Source : uint8 {
        Mask,
        Scaled,
        Function,
        DisabledMask,
        Number
    };
    const struct {
        Source source;
        BlendMode blendMode;
        usize warnings;
        bool hasResult;
    } cases[] = {{Source::Mask, BlendMode::Opaque, 0, false},
                 {Source::Scaled, BlendMode::Opaque, 0, false},
                 {Source::Function, BlendMode::Opaque, 0, false},
                 {Source::DisabledMask, BlendMode::Opaque, 1, false},
                 {Source::Number, BlendMode::Opaque, 1, false},
                 {Source::Mask, BlendMode::Additive, 1, false},
                 {Source::Mask, BlendMode::Masked, 0, true}};
    constexpr Guid FunctionAsset{0x5445525241494eull, 900};
    constexpr Guid FunctionResult{0x5445525241494eull, 901};
    FunctionFixture function(scene.env, FunctionAsset, "HoleMask");
    function.graph.Connect(function.graph.Add(TerrainVisibilityMaskNodeType), "Result",
                           AddFunctionOutput(function.graph, FunctionResult), "A");
    REQUIRE(function.graph.ready);
    MemorySources sources(scene.env.allocator);
    REQUIRE(sources.AddFunction(function.snapshot));
    for (const auto& item : cases) {
        GraphFixture fixture(scene.env);
        GraphMath math(fixture);
        Term mask = math.Constant(1.0f);
        if (item.source == Source::Function) {
            mask = Term{AddCall(fixture, FunctionAsset, {}, Span<const Guid>(&FunctionResult, 1)),
                        PinKey(scene.env, FunctionResult)};
        } else if (item.source != Source::Number) {
            mask = Term{fixture.Add(TerrainVisibilityMaskNodeType)};
        }

        if (item.source == Source::DisabledMask) {
            fixture.Main().nodes.Last().enableState = nodegraph::NodeEnableState::Disabled;
        }

        if (item.source == Source::Scaled || item.source == Source::DisabledMask) {
            mask = math.Multiply(math.Varying(LayerValue), mask);
        }

        math.Connect(mask, OutputNodeId, "OpacityMask");
        REQUIRE(fixture.ready);
        const MaterialTraitsDesc traits = Traits(item.blendMode);
        MaterialTranslationInput input = scene.InputOf(fixture, traits);
        input.sources = &sources;
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateMaterial(scene.env.allocator, input, out));
        CHECK(out.succeeded);
        CHECK(CountDiagnostics(out, MaterialDiagnosticCode::InactiveOutput,
                               nodegraph::GraphDiagnosticSeverity::Warning) == item.warnings);
        CHECK((FindResult(out, "OpacityMask") != nullptr) == item.hasResult);
    }
}

} // namespace terrain_layer_nodes_tests_file

} // namespace rocks::terrain_material_test
