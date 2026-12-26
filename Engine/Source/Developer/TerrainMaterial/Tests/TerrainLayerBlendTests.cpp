#include "TerrainMaterialTestSupport.h"

#include <Base/InitializerList.h>

// Terrain.LayerBlend의 숫자 섞기 시험이다(Docs/Design/Terrain 14.6.3절): 엔진 노드로 짠 같은 식과
// IR hash 대조.
namespace rocks::terrain_material_test {

namespace terrain_layer_blend_tests_file {

namespace {

constexpr float GrassValue = 0.3f;
constexpr float RockValue = 0.7f;
constexpr float HeightValue = 0.2f;
constexpr Vec3 LayerConstant{0.25f, 0.5f, 0.75f};
constexpr float HeightConstant = 0.5f;
constexpr float PreviewWeight = 0.5f;
constexpr StringView AbsentLayer = "Dirt";

} // namespace

// WeightBlend 둘은 0에서 시작해 layer × weight를 배열 순서로 더한다.
TEST(TerrainLayerBlend_WeightBlend) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    CHECK(MatchesBuiltin(
        scene, WeightInput{PaintedLayers},
        [&](GraphFixture& fixture, GraphMath& math) noexcept {
            // 노드의 layer 이름은 목록과 대소문자가 다르다.
            const BlendSpec specs[] = {{"gRASS"}, {"Rock"}};
            const Guid blend = AddLayerBlend(fixture, specs);
            math.Connect(math.Varying(GrassValue), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 0));
            math.Connect(math.Varying(RockValue), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 1));
            return Term{blend};
        },
        [](GraphMath& math) noexcept {
            const Term grass =
                math.Multiply(math.Varying(GrassValue), math.Weight("Grass", GrassWeightmap));
            const Term rock =
                math.Multiply(math.Varying(RockValue), math.Weight("Rock", RockWeightmap));
            return math.Add(math.Add(math.Constant(0.0f), grass), rock);
        }));
}

// HeightBlend가 하나라도 있으면 더하는 layer 모두의 weight를 합으로 나눈다.
TEST(TerrainLayerBlend_HeightBlendDividesByTotal) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    for (const bool connected : {true, false}) {
        CHECK(MatchesBuiltin(
            scene, WeightInput{PaintedLayers},
            [&](GraphFixture& fixture, GraphMath& math) noexcept {
                BlendSpec grass{"Grass", TerrainLayerBlendType::HeightBlend};
                grass.constLayer = LayerConstant;
                grass.constHeight = HeightConstant;
                const BlendSpec specs[] = {grass, {"Rock"}};
                const Guid blend = AddLayerBlend(fixture, specs);
                math.Connect(math.Varying(RockValue), blend,
                             TerrainPinKey(scene.env, LayerPinPrefix, 1));
                if (connected) {
                    math.Connect(math.Varying(GrassValue), blend,
                                 TerrainPinKey(scene.env, LayerPinPrefix, 0));
                    math.Connect(math.Varying(HeightValue), blend,
                                 TerrainPinKey(scene.env, HeightPinPrefix, 0));
                }

                return Term{blend};
            },
            [&](GraphMath& math) noexcept {
                // 연결이 없으면 layer와 height 모두 노드의 상수다.
                const Term layer =
                    connected ? math.Varying(GrassValue) : math.Constant(LayerConstant);
                const Term height =
                    connected ? math.Varying(HeightValue) : math.Constant(HeightConstant);
                const Term grass = math.HeightWeight(math.Weight("Grass", GrassWeightmap), height);
                const Term rock = math.Weight("Rock", RockWeightmap);
                const Term scale = math.Divide(
                    math.Constant(1.0f), math.Add(math.Add(math.Constant(0.0f), grass), rock));
                const Term first = math.Add(math.Constant(0.0f),
                                            math.Multiply(layer, math.Multiply(scale, grass)));
                return math.Add(first,
                                math.Multiply(math.Varying(RockValue), math.Multiply(scale, rock)));
            }));
    }
}

// AlphaBlend는 배열의 앞에 있어도 마지막에 섞는다.
TEST(TerrainLayerBlend_AlphaBlendIsLast) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    CHECK(MatchesBuiltin(
        scene, WeightInput{PaintedLayers},
        [&](GraphFixture& fixture, GraphMath& math) noexcept {
            const BlendSpec specs[] = {{"Grass", TerrainLayerBlendType::AlphaBlend}, {"Rock"}};
            const Guid blend = AddLayerBlend(fixture, specs);
            math.Connect(math.Varying(GrassValue), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 0));
            math.Connect(math.Varying(RockValue), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 1));
            return Term{blend};
        },
        [](GraphMath& math) noexcept {
            const Term rock =
                math.Multiply(math.Varying(RockValue), math.Weight("Rock", RockWeightmap));
            return math.Lerp(math.Add(math.Constant(0.0f), rock), math.Varying(GrassValue),
                             math.Weight("Grass", GrassWeightmap));
        }));
}

// 연결이 없는 WeightBlend layer는 constLayerInput이다.
TEST(TerrainLayerBlend_UnconnectedLayerIsConstant) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    CHECK(MatchesBuiltin(
        scene, WeightInput{PaintedLayers},
        [&](GraphFixture& fixture, GraphMath&) noexcept {
            BlendSpec grass{"Grass"};
            grass.constLayer = LayerConstant;
            return Term{AddLayerBlend(fixture, Span<const BlendSpec>(&grass, 1))};
        },
        [](GraphMath& math) noexcept {
            return math.Add(
                math.Constant(0.0f),
                math.Multiply(math.Constant(LayerConstant), math.Weight("Grass", GrassWeightmap)));
        }));
}

// 이 변형에 없는 layer의 layer와 height 입력은 번역하지 않고, 나누기도 정하지 않는다.
TEST(TerrainLayerBlend_AbsentLayerIsNotTranslated) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    CHECK(MatchesBuiltin(
        scene, WeightInput{PaintedLayers},
        [&](GraphFixture& fixture, GraphMath& math) noexcept {
            const BlendSpec specs[] = {{AbsentLayer, TerrainLayerBlendType::HeightBlend}, {"Rock"}};
            const Guid blend = AddLayerBlend(fixture, specs);
            const Term unknown{fixture.Add(UnknownNodeType), "Out"};
            math.Connect(unknown, blend, TerrainPinKey(scene.env, LayerPinPrefix, 0));
            math.Connect(unknown, blend, TerrainPinKey(scene.env, HeightPinPrefix, 0));
            math.Connect(math.Varying(RockValue), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 1));
            return Term{blend};
        },
        [](GraphMath& math) noexcept {
            return math.Add(math.Constant(0.0f), math.Multiply(math.Varying(RockValue),
                                                               math.Weight("Rock", RockWeightmap)));
        }));
}

// layer가 모두 없거나 하나도 없으면 결과는 0이다.
TEST(TerrainLayerBlend_NoLayersIsZero) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    const BlendSpec absent[] = {{AbsentLayer}, {"Sand", TerrainLayerBlendType::AlphaBlend}};
    const Span<const BlendSpec> lists[] = {absent, {}};
    for (const Span<const BlendSpec> list : lists) {
        GraphFixture fixture(scene.env);
        GraphMath math(fixture);
        const Guid blend = AddLayerBlend(fixture, list);
        if (!list.IsEmpty()) {
            math.Connect(math.Varying(GrassValue), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 0));
        }

        math.Emit(Term{blend});
        MaterialTranslation out(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, fixture, WeightInput{PaintedLayers}, out));
        CHECK(out.succeeded);
        CHECK(EmissiveConstant(out) == 0.0f);
        CHECK(out.module.Textures().IsEmpty());
    }
}

// 미리보기에서는 previewWeight가 0보다 큰 layer만 있고 weight는 그 상수다. 쿠킹에서는 쓰지 않는다.
TEST(TerrainLayerBlend_PreviewWeights) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    const auto terrain = [&](GraphFixture& fixture, GraphMath& math) noexcept {
        BlendSpec grass{"Grass"};
        grass.previewWeight = PreviewWeight;
        const BlendSpec specs[] = {grass, {"Rock"}};
        const Guid blend = AddLayerBlend(fixture, specs);
        math.Connect(math.Varying(GrassValue), blend, TerrainPinKey(scene.env, LayerPinPrefix, 0));
        math.Connect(math.Varying(RockValue), blend, TerrainPinKey(scene.env, LayerPinPrefix, 1));
        return Term{blend};
    };
    CHECK(MatchesBuiltin(scene, WeightInput{{}, true}, terrain, [](GraphMath& math) noexcept {
        return math.Add(math.Constant(0.0f),
                        math.Multiply(math.Varying(GrassValue), math.Constant(PreviewWeight)));
    }));
    CHECK(MatchesBuiltin(scene, WeightInput{{}, false}, terrain,
                         [](GraphMath& math) noexcept { return math.Constant(0.0f); }));
}

// 이름이 같은 layer 둘은 오류가 아니다. 각자의 입력을 같은 weight로 더한다.
TEST(TerrainLayerBlend_RepeatedLayerName) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    CHECK(MatchesBuiltin(
        scene, WeightInput{PaintedLayers},
        [&](GraphFixture& fixture, GraphMath& math) noexcept {
            const BlendSpec specs[] = {{"Grass"}, {"Grass"}};
            const Guid blend = AddLayerBlend(fixture, specs);
            math.Connect(math.Varying(GrassValue), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 0));
            math.Connect(math.Varying(RockValue), blend,
                         TerrainPinKey(scene.env, LayerPinPrefix, 1));
            return Term{blend};
        },
        [](GraphMath& math) noexcept {
            const Term weight = math.Weight("Grass", GrassWeightmap);
            const Term first =
                math.Add(math.Constant(0.0f), math.Multiply(math.Varying(GrassValue), weight));
            return math.Add(first, math.Multiply(math.Varying(RockValue), weight));
        }));
}

} // namespace terrain_layer_blend_tests_file

} // namespace rocks::terrain_material_test
