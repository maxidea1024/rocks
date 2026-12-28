#include "TerrainMaterialTestSupport.h"

#include <Base/InitializerList.h>
#include <TerrainMaterial/Nodes/TerrainLayerCoordsProperties.generated.h>

// Terrain.LayerCoords의 번역 시험이다(Docs/Design/Terrain 14.6.3절): 좌표를 고르는 규칙, 회전과
// scale, 이동을 엔진 노드로 짠 식과 대조한다.
namespace rocks::terrain_material_test {

namespace terrain_layer_coords_tests_file {

namespace {

constexpr float QuarterTurnDegrees = 90.0f;
constexpr float MappingScale = 2.0f;
constexpr float PanU = 0.25f;
constexpr float PanV = -0.5f;

Term CoordsNode(GraphFixture& fixture, const TerrainLayerCoordsProperties& properties) noexcept {
    const Array<uint8> bytes = fixture.env.Save(properties);
    fixture.ready = fixture.ready && !bytes.IsEmpty();
    return Term{fixture.Add(TerrainLayerCoordsNodeType, bytes)};
}

Term TextureCoordinate(GraphFixture& fixture, int32 index) noexcept {
    TextureCoordinateProperties properties;
    properties.coordinateIndex = index;
    return Term{fixture.Add("Material.TextureCoordinate", fixture.env.Save(properties))};
}

Term Constant2(GraphFixture& fixture, float x, float y) noexcept {
    Constant2Properties properties;
    properties.r = x;
    properties.g = y;
    return Term{fixture.Add("Material.Constant2", fixture.env.Save(properties))};
}

Term CombineTerms(GraphFixture& fixture, StringView type, Term a, Term b) noexcept {
    const Guid node = fixture.Add(type);
    fixture.Connect(a.node, a.pin, node, "A");
    fixture.Connect(b.node, b.pin, node, "B");
    return Term{node};
}

// 둘째 성분이다.
Term SecondComponent(GraphFixture& fixture, Term value) noexcept {
    ComponentMaskProperties properties;
    properties.g = true;
    const Guid node = fixture.Add("Material.ComponentMask", fixture.env.Save(properties));
    fixture.Connect(value.node, value.pin, node, "Input");
    return Term{node};
}

// 두 축과의 내적에 pan을 더한 식이다.
struct AxisSpec {
    float ux = 1.0f;
    float uy = 0.0f;
    float vx = 0.0f;
    float vy = 1.0f;
    float panU = 0.0f;
    float panV = 0.0f;
};

Term TransformTerm(GraphFixture& fixture, Term base, const AxisSpec& axis) noexcept {
    const Term u =
        CombineTerms(fixture, "Material.DotProduct", base, Constant2(fixture, axis.ux, axis.uy));
    const Term v =
        CombineTerms(fixture, "Material.DotProduct", base, Constant2(fixture, axis.vx, axis.vy));
    return CombineTerms(fixture, "Material.Add", CombineTerms(fixture, "Material.Append", u, v),
                        Constant2(fixture, axis.panU, axis.panV));
}

// float2 좌표를 Emissive에 이을 수 있게 셋째 성분 0을 붙인다(float2는 float3로 바뀌지 않는다).
Term PadToFloat3(GraphFixture& fixture, Term coords) noexcept {
    return CombineTerms(fixture, "Material.Append", coords, Term{AddConstant(fixture, 0.0f)});
}

// properties의 노드가 expected(GraphFixture&)가 짠 식과 IR hash까지 같은가다.
template <typename ExpectedFn>
bool CoordsMatch(TerrainNodeEnv& scene, const TerrainLayerCoordsProperties& properties,
                 ExpectedFn&& expected) noexcept {
    GraphFixture left(scene.env);
    GraphMath(left).Emit(PadToFloat3(left, CoordsNode(left, properties)));
    GraphFixture right(scene.env);
    GraphMath(right).Emit(PadToFloat3(right, expected(right)));
    MaterialTranslation out(scene.env.allocator);
    MaterialTranslation builtin(scene.env.allocator);
    return scene.Translate(left, out) && scene.Translate(right, builtin) && out.succeeded &&
           builtin.succeeded && out.module.Hash() == builtin.module.Hash();
}

} // namespace

// 사용자 UV를 고르면 그 좌표 그대로다. 나머지 설정은 쓰지 않는다.
TEST(TerrainLayerCoords_CustomUvs) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    struct Case {
        TerrainCustomUvType type;
        int32 coordinate;
    };
    const Case cases[] = {{TerrainCustomUvType::CustomUv0, 0},
                          {TerrainCustomUvType::CustomUv1, 1},
                          {TerrainCustomUvType::CustomUv2, 2},
                          {TerrainCustomUvType::WeightmapUv, 3}};
    for (const Case& item : cases) {
        TerrainLayerCoordsProperties properties;
        properties.customUvType = item.type;
        properties.mappingType = TerrainCoordMappingType::YZ;
        properties.mappingScale = MappingScale;
        CHECK(CoordsMatch(scene, properties, [&](GraphFixture& fixture) noexcept {
            return TextureCoordinate(fixture, item.coordinate);
        }));
    }
}

// weightmap 좌표는 칠 layer weight가 읽는 자리와 같다: 배치 스위치를 켜면 둘 다 옮긴다(16.5절).
TEST(TerrainLayerCoords_WeightmapUvFollowsTheLayout) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    TerrainLayerCoordsProperties properties;
    properties.customUvType = TerrainCustomUvType::WeightmapUv;
    for (const bool isScaled : {false, true}) {
        WeightInput input;
        input.scalesWeightmapUv = isScaled;
        GraphFixture coords(scene.env);
        GraphMath(coords).Emit(PadToFloat3(coords, CoordsNode(coords, properties)));
        GraphFixture builtin(scene.env);
        GraphMath(builtin).Emit(PadToFloat3(builtin, Term{AddWeightmapUv(builtin, isScaled)}));
        MaterialTranslation out(scene.env.allocator);
        MaterialTranslation expected(scene.env.allocator);
        REQUIRE(TranslateWeights(scene, coords, input, out));
        REQUIRE(TranslateWeights(scene, builtin, WeightInput{}, expected));
        REQUIRE(out.succeeded && expected.succeeded);
        CHECK(out.module.Hash() == expected.module.Hash());
        CHECK(out.manipulatesTexCoords && expected.manipulatesTexCoords);
    }
}

// Auto와 XY는 좌표 0, XZ는 좌표 1, YZ는 두 좌표의 둘째 성분이다. 기본값은 바꾸지 않는 변환이다.
TEST(TerrainLayerCoords_MappingTypes) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    const TerrainCoordMappingType types[] = {
        TerrainCoordMappingType::Auto, TerrainCoordMappingType::XY, TerrainCoordMappingType::XZ,
        TerrainCoordMappingType::YZ};
    for (const TerrainCoordMappingType type : types) {
        TerrainLayerCoordsProperties properties;
        properties.mappingType = type;
        CHECK(CoordsMatch(scene, properties, [&](GraphFixture& fixture) noexcept {
            Term base;
            if (type == TerrainCoordMappingType::YZ) {
                const Term y = SecondComponent(fixture, TextureCoordinate(fixture, 0));
                const Term z = SecondComponent(fixture, TextureCoordinate(fixture, 1));
                base = CombineTerms(fixture, "Material.Append", y, z);
            } else {
                base = TextureCoordinate(fixture, type == TerrainCoordMappingType::XZ ? 1 : 0);
            }

            return TransformTerm(fixture, base, AxisSpec{});
        }));
    }
}

// 90도 회전은 두 축을 정확히 바꾼다(상수에 오차가 없다). scale은 나누고 pan은 마지막에 더한다.
TEST(TerrainLayerCoords_RotationScalePan) {
    TerrainNodeEnv scene;
    REQUIRE(scene.ready);
    TerrainLayerCoordsProperties properties;
    properties.mappingRotation = QuarterTurnDegrees;
    properties.mappingScale = MappingScale;
    properties.mappingPanU = PanU;
    properties.mappingPanV = PanV;
    CHECK(CoordsMatch(scene, properties, [](GraphFixture& fixture) noexcept {
        AxisSpec axis;
        axis.ux = 0.0f;
        axis.uy = 1.0f / MappingScale;
        axis.vx = -1.0f / MappingScale;
        axis.vy = 0.0f;
        axis.panU = PanU;
        axis.panV = PanV;
        return TransformTerm(fixture, TextureCoordinate(fixture, 0), axis);
    }));
}

} // namespace terrain_layer_coords_tests_file

} // namespace rocks::terrain_material_test
