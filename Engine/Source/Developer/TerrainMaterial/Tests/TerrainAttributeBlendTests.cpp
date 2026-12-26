#include "TerrainMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.generated.h>
#include <MaterialSchema/Nodes/MaterialAttributes/ShadingModelProperties.h>

// Terrain.LayerBlend가 속성 집합을 섞는 시험이다(Docs/Design/Terrain 14.6.3절): 속성마다 기본값에서
// 시작하는 식, 설정하지 않은 속성, shading model 고르기, 없는 layer, 종류가 섞인 입력의 오류.
namespace rocks::terrain_material_test {

namespace terrain_attribute_blend_tests_file {

namespace {

constexpr float GrassSpecular = 0.9f;
constexpr float RockSpecular = 0.1f;
// 머티리얼 속성 Specular의 기본값이다.
constexpr float DefaultSpecular = 0.5f;
constexpr Vec3 LayerConstant{0.25f, 0.5f, 0.75f};

uint32 ShadingModelBit(rocks::ShadingModel model) noexcept {
    return 1u << static_cast<uint32>(model);
}

// total에 (value − 기본값) × weight를 더한 식이다.
Term AddDifference(GraphMath& math, Term total, Term value, Term weight) noexcept {
    return math.Add(total,
                    math.Multiply(math.Subtract(value, math.Constant(DefaultSpecular)), weight));
}

} // namespace

// 한 layer만 설정한 Specular는 0이 아니라 기본값 0.5에서 섞인다. 둘 다 설정하면 차이를 차례로
// 더한다.
TEST(TerrainAttributeBlend_StartsAtDefaults) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    for (const bool both : {false, true}) {
        CHECK(MatchesBuiltin(
            scene, WeightInput{PaintedLayers},
            [&](GraphFixture& fixture, GraphMath& math) noexcept {
                const BlendSpec specs[] = {{"Grass"}, {"Rock"}};
                const Guid blend = AddLayerBlend(fixture, specs);
                math.Connect(math.Attributes("Specular", math.Varying(GrassSpecular)), blend,
                             TerrainPinKey(scene.env, LayerPinPrefix, 0));
                math.Connect(
                    math.Attributes(both ? "Specular" : "Metallic", math.Varying(RockSpecular)),
                    blend, TerrainPinKey(scene.env, LayerPinPrefix, 1));
                return math.ReadAttribute(Term{blend}, "Specular");
            },
            [&](GraphMath& math) noexcept {
                const Term grass =
                    AddDifference(math, math.Constant(DefaultSpecular), math.Varying(GrassSpecular),
                                  math.Weight("Grass", GrassWeightmap));
                return both ? AddDifference(math, grass, math.Varying(RockSpecular),
                                            math.Weight("Rock", RockWeightmap))
                            : grass;
            }));
    }
}

// AlphaBlend layer가 설정하지 않은 속성은 기본값 쪽으로 섞인다. 연결이 없는 layer는 상수의 앞
// 성분이다.
TEST(TerrainAttributeBlend_AlphaAndConstantLayers) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    CHECK(MatchesBuiltin(
        scene, WeightInput{PaintedLayers},
        [&](GraphFixture& fixture, GraphMath& math) noexcept {
            const BlendSpec specs[] = {{"Grass"}, {"Rock", TerrainLayerBlendType::AlphaBlend}};
            const Guid blend = AddLayerBlend(fixture, specs);
            math.Connect(math.Attributes("Specular", math.Varying(GrassSpecular)), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 0));
            math.Connect(math.Attributes("Metallic", math.Varying(RockSpecular)), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 1));
            return math.ReadAttribute(Term{blend}, "Specular");
        },
        [](GraphMath& math) noexcept {
            const Term grass =
                AddDifference(math, math.Constant(DefaultSpecular), math.Varying(GrassSpecular),
                              math.Weight("Grass", GrassWeightmap));
            return math.Lerp(grass, math.Constant(DefaultSpecular),
                             math.Weight("Rock", RockWeightmap));
        }));
    CHECK(MatchesBuiltin(
        scene, WeightInput{PaintedLayers},
        [&](GraphFixture& fixture, GraphMath& math) noexcept {
            BlendSpec rock{"Rock"};
            rock.constLayer = LayerConstant;
            const BlendSpec specs[] = {{"Grass"}, rock};
            const Guid blend = AddLayerBlend(fixture, specs);
            math.Connect(math.Attributes("Specular", math.Varying(GrassSpecular)), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 0));
            return math.ReadAttribute(Term{blend}, "Specular");
        },
        [](GraphMath& math) noexcept {
            const Term grass =
                AddDifference(math, math.Constant(DefaultSpecular), math.Varying(GrassSpecular),
                              math.Weight("Grass", GrassWeightmap));
            return AddDifference(math, grass, math.Constant(LayerConstant.x),
                                 math.Weight("Rock", RockWeightmap));
        }));
}

// 이어진 layer 가운데 아무도 설정하지 않은 속성은 결과에 없다: 읽으면 기본값 상수이고 weightmap을
// 읽지 않는다. 연결이 없는 layer의 상수가 기본값과 같을 때도 그렇다. layer가 모두 없어도 결과는
// 속성 집합이다.
TEST(TerrainAttributeBlend_UnsetAndAbsent) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    struct Case {
        Span<const TestWeight> weights;
        bool rockConnected;
        float rockConstant;
    };
    const Case cases[] = {
        {PaintedLayers, true, 0.0f}, {PaintedLayers, false, DefaultSpecular}, {{}, false, 0.0f}};
    for (const Case& item : cases) {
        GraphFixture fixture(scene.env);
        GraphMath math(fixture);
        BlendSpec rock{"Rock"};
        rock.constLayer = Vec3{item.rockConstant, item.rockConstant, item.rockConstant};
        const BlendSpec specs[] = {{"Grass"}, rock};
        const Guid blend = AddLayerBlend(fixture, specs);
        const Term metallic = math.Attributes("Metallic", math.Varying(GrassSpecular));
        math.Connect(metallic, blend, TerrainPinKey(scene.env, LayerPinPrefix, 0));
        if (item.rockConnected) {
            math.Connect(metallic, blend, TerrainPinKey(scene.env, LayerPinPrefix, 1));
        }

        math.Emit(math.ReadAttribute(Term{blend}, "Specular"));
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, fixture, WeightInput{item.weights}, out));
        REQUIRE(out.succeeded);
        CHECK(EmissiveConstant(out) == DefaultSpecular);
        CHECK(out.module.Textures().IsEmpty());
    }
}

// 연결이 없는 layer의 상수는 아무도 설정하지 않은 속성에도 든다. AlphaBlend도 같다.
TEST(TerrainAttributeBlend_ConstantReachesUnsetAttributes) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    for (const TerrainLayerBlendType type :
         {TerrainLayerBlendType::WeightBlend, TerrainLayerBlendType::AlphaBlend}) {
        CHECK(MatchesBuiltin(
            scene, WeightInput{PaintedLayers},
            [&](GraphFixture& fixture, GraphMath& math) noexcept {
                BlendSpec rock{"Rock", type};
                rock.constLayer = LayerConstant;
                const BlendSpec specs[] = {{"Grass"}, rock};
                const Guid blend = AddLayerBlend(fixture, specs);
                math.Connect(math.Attributes("Metallic", math.Varying(GrassSpecular)), blend,
                             TerrainPinKey(scene.env, LayerPinPrefix, 0));
                return math.ReadAttribute(Term{blend}, "Specular");
            },
            [&](GraphMath& math) noexcept {
                const Term base = math.Constant(DefaultSpecular);
                const Term constant = math.Constant(LayerConstant.x);
                const Term weight = math.Weight("Rock", RockWeightmap);
                return type == TerrainLayerBlendType::AlphaBlend
                           ? math.Lerp(base, constant, weight)
                           : AddDifference(math, base, constant, weight);
            }));
    }
}

// 연결이 없는 layer의 상수는 custom 출력을 만들지 않고 shading model을 바꾸지 않는다. 정점 단계의
// 속성(WorldPositionOffset)에도 들므로 집합 전체를 출력에 이어 번역한다.
TEST(TerrainAttributeBlend_ConstantAddsNoCustomOutput) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    GraphFixture fixture(scene.env);
    GraphMath math(fixture);
    BlendSpec rock{"Rock"};
    rock.constLayer = LayerConstant;
    const BlendSpec specs[] = {{"Grass"}, rock};
    const Guid blend = AddLayerBlend(fixture, specs);
    math.Connect(math.Attributes("Metallic", math.Varying(GrassSpecular)), blend,
                 TerrainPinKey(scene.env, LayerPinPrefix, 0));
    fixture.Connect(blend, "Result", OutputNodeId, "Attributes");
    MaterialTraitsDesc traits = Traits();
    traits.useMaterialAttributes = true;
    MaterialTranslationInput input = scene.InputOf(fixture, traits);
    MaterialTranslation out(scene.env.allocator);
    REQUIRE(fixture.ready);
    REQUIRE(TranslateMaterial(scene.env.allocator, input, out));
    REQUIRE(out.succeeded);
    CHECK(out.module.CustomOutputs().IsEmpty());
    CHECK(out.shadingModels == ShadingModelBit(rocks::ShadingModel::DefaultLit));
}

// shading model은 섞지 않고 weight가 0.5 이상인 layer의 것을 고른다.
TEST(TerrainAttributeBlend_ShadingModel) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    struct Case {
        float previewWeight;
        rocks::ShadingModel expected;
    };
    const Case cases[] = {{0.75f, rocks::ShadingModel::Cloth},
                          {0.25f, rocks::ShadingModel::DefaultLit}};
    for (const Case& item : cases) {
        GraphFixture fixture(scene.env);
        GraphMath math(fixture);
        BlendSpec grass{"Grass"};
        grass.previewWeight = item.previewWeight;
        const Guid blend = AddLayerBlend(fixture, Span<const BlendSpec>(&grass, 1));
        ShadingModelProperties cloth;
        cloth.shadingModel = ShadingModelPreset::Cloth;
        const Term model{fixture.Add("Material.ShadingModel", scene.env.Save(cloth))};
        math.Connect(math.Attributes("ShadingModel", model), blend,
                     TerrainPinKey(scene.env, LayerPinPrefix, 0));
        fixture.Connect(blend, "Result", OutputNodeId, "Attributes");
        MaterialTraitsDesc traits = Traits();
        traits.useMaterialAttributes = true;
        MaterialTranslationInput input = scene.InputOf(fixture, traits);
        input.preview = true;
        REQUIRE(fixture.ready);
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateMaterial(scene.env.allocator, input, out));
        REQUIRE(out.succeeded);
        CHECK(out.shadingModels == ShadingModelBit(item.expected));
    }
}

// 속성 집합과 숫자는 섞지 못하고, height는 속성 집합을 받지 않는다. 없는 layer의 연결도 검사하므로
// 칠한 조합에 따라 오류가 나타났다 사라지지 않는다.
TEST(TerrainAttributeBlend_InputErrors) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    const Span<const TestWeight> lists[] = {PaintedLayers, {}};
    for (const Span<const TestWeight> weights : lists) {
        GraphFixture mixed(scene.env);
        GraphMath mixedMath(mixed);
        const BlendSpec specs[] = {{"Grass"}, {"Rock"}};
        const Guid mixedBlend = AddLayerBlend(mixed, specs);
        mixedMath.Connect(mixedMath.Attributes("Specular", mixedMath.Varying(GrassSpecular)),
                          mixedBlend, TerrainPinKey(scene.env, LayerPinPrefix, 0));
        mixedMath.Connect(mixedMath.Varying(RockSpecular), mixedBlend,
                          TerrainPinKey(scene.env, LayerPinPrefix, 1));
        mixedMath.Emit(Term{mixedBlend});
        MaterialTranslation mixedOut(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, mixed, WeightInput{weights}, mixedOut));
        CHECK(HasOnlyErrorAt(mixedOut, MaterialDiagnosticCode::TypeMismatch, mixedBlend));
        CHECK(HasMessage(mixedOut, MixedInputsMessage));

        GraphFixture height(scene.env);
        GraphMath heightMath(height);
        const BlendSpec grass{"Grass", TerrainLayerBlendType::HeightBlend};
        const Guid heightBlend = AddLayerBlend(height, Span<const BlendSpec>(&grass, 1));
        heightMath.Connect(heightMath.Attributes("Specular", heightMath.Varying(GrassSpecular)),
                           heightBlend, TerrainPinKey(scene.env, HeightPinPrefix, 0));
        heightMath.Emit(Term{heightBlend});
        MaterialTranslation heightOut(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, height, WeightInput{weights}, heightOut));
        CHECK(HasOnlyErrorAt(heightOut, MaterialDiagnosticCode::TypeMismatch, heightBlend));
        CHECK(HasMessage(heightOut, "Height input (Grass) does not accept MaterialAttributes"));
    }
}

} // namespace terrain_attribute_blend_tests_file

} // namespace rocks::terrain_material_test
