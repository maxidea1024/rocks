#pragma once

#include "../../MaterialCompiler/Tests/MaterialFunctionFixture.h"
#include "../../MaterialCompiler/Tests/MaterialGraphFixture.h"
#include "../../MaterialCompiler/Tests/MaterialLayerWeightTestSupport.h"
#include "../../MaterialCompiler/Tests/MaterialRegisteredEnv.h"

#include <Base/InitializerList.h>
#include <Core/Math/Vector3.h>
#include <MaterialSchema/MaterialGuidPinKey.h>
#include <TerrainMaterial/Nodes/TerrainBlendLayer.generated.h>
#include <TerrainMaterial/Nodes/TerrainLayerBlendProperties.generated.h>
#include <TerrainMaterial/TerrainMaterialModule.h>
#include <TerrainMaterial/TerrainMaterialNodes.h>

// 지형 머티리얼 노드 시험의 도우미다(Docs/Design/Terrain 14.6.3절): 노드를 등록한 번역 환경,
// LayerBlend 노드 만들기, 엔진 노드로 같은 식을 짜는 도구, 두 그래프의 IR hash 대조.
namespace rocks::terrain_material_test {

using namespace rocks::material;
using namespace material_graph_fixture;
using namespace material_function_fixture;
using namespace material_node_test_support;

// 등록되지 않은 노드다. 번역에 닿으면 오류다.
inline constexpr StringView UnknownNodeType = "Unreal.MaterialExpressionUnknownForTest";
inline constexpr StringView LayerPinPrefix = "L_";
inline constexpr StringView HeightPinPrefix = "H_";
inline constexpr StringView GrassPinPrefix = "G_";
inline constexpr StringView PhysicalMaterialPinPrefix = "M_";
// 속성 집합과 숫자를 섞었을 때의 오류 글이다(UE와 같다).
inline constexpr StringView MixedInputsMessage =
    "Cannot mix MaterialAttributes and non MaterialAttributes nodes";
inline constexpr uint32 GrassWeightmap = 0;
inline constexpr uint32 RockWeightmap = 2;
inline constexpr TestWeight PaintedLayers[] = {{"Grass", GrassWeightmap}, {"Rock", RockWeightmap}};

// 지형 노드와 그 속성 타입을 등록한 번역 환경이다.
struct TerrainNodeEnv : RegisteredEnv {
    TerrainNodeEnv() noexcept : RegisteredEnv(TerrainMaterialNodes()) {
        ready = ready && RegisterTerrainMaterialTypes(env.modules).IsOk();
    }
};

// 배열 원소 index의 id다.
inline Guid ElementId(usize index) noexcept {
    return Guid{0x5445525241494eull, index + 1};
}

// "<prefix><id>" 동적 핀 키의 원문이다.
inline StringView TerrainPinKey(TranslatorEnv& env, StringView prefix, usize index) noexcept {
    auto key = MaterialGuidPinKey(env.names, prefix, ElementId(index));
    if (!key) {
        return StringView();
    }

    auto lease = env.names.Acquire(key.Value());
    return lease ? lease.Value().View() : StringView();
}

// LayerBlend의 layer 하나다.
struct BlendSpec {
    StringView name;
    TerrainLayerBlendType type = TerrainLayerBlendType::WeightBlend;
    float previewWeight = 0.0f;
    Vec3 constLayer{};
    float constHeight = 0.0f;
};

inline bool FillBlendProperties(TranslatorEnv& env, Span<const BlendSpec> specs,
                                TerrainLayerBlendProperties& out) noexcept {
    for (usize index = 0; index < specs.Size(); ++index) {
        TerrainBlendLayer layer;
        layer.id = ElementId(index);
        layer.layerName = env.Intern(specs[index].name);
        layer.blendType = specs[index].type;
        layer.previewWeight = specs[index].previewWeight;
        layer.constLayerInput = specs[index].constLayer;
        layer.constHeightInput = specs[index].constHeight;
        if (!out.layers.TryPushBack(layer)) {
            return false;
        }
    }

    return true;
}

inline Guid AddLayerBlend(GraphFixture& fixture, Span<const BlendSpec> specs) noexcept {
    TerrainLayerBlendProperties properties(fixture.env.allocator);
    const Array<uint8> bytes = FillBlendProperties(fixture.env, specs, properties)
                                   ? fixture.env.Save(properties)
                                   : Array<uint8>(fixture.env.allocator);
    // 저장하지 못한 속성이 기본값으로 읽혀 시험이 조용히 지나가지 않게 한다.
    fixture.ready = fixture.ready && !bytes.IsEmpty();
    return fixture.Add(TerrainLayerBlendNodeType, bytes);
}

// 그래프의 출력 핀 하나다.
struct Term {
    Guid node;
    StringView pin = "Result";
};

// 엔진 노드로 식을 짠다. 번역 결과의 IR hash를 지형 노드의 것과 대조하는 데 쓴다.
class GraphMath {
public:
    explicit GraphMath(GraphFixture& fixture) noexcept : fixture_(fixture) {
    }

    Term Constant(float value) noexcept {
        return Term{AddConstant(fixture_, value)};
    }

    Term Constant(Vec3 value) noexcept {
        Constant3Properties properties;
        properties.constant.r = value.x;
        properties.constant.g = value.y;
        properties.constant.b = value.z;
        return Term{fixture_.Add("Material.Constant3", fixture_.env.Save(properties))};
    }

    // 접히지 않는 스칼라다.
    Term Varying(float value) noexcept {
        return Term{AddVarying(fixture_, value)};
    }

    // 칠한 weight다(칠 layer weight 시험이 번역과 같음을 확인한 식이다).
    Term Weight(StringView layer, uint32 weightmap) noexcept {
        return Term{AddWeightTerm(fixture_, weightmap, layer)};
    }

    Term Add(Term a, Term b) noexcept {
        return Binary("Material.Add", a, b);
    }

    Term Subtract(Term a, Term b) noexcept {
        return Binary("Material.Subtract", a, b);
    }

    Term Multiply(Term a, Term b) noexcept {
        return Binary("Material.Multiply", a, b);
    }

    Term Divide(Term a, Term b) noexcept {
        return Binary("Material.Divide", a, b);
    }

    Term Lerp(Term a, Term b, Term alpha) noexcept {
        const Term result = Binary("Material.LinearInterpolate", a, b);
        Connect(alpha, result.node, "Alpha");
        return result;
    }

    Term Clamp(Term value, float low, float high) noexcept {
        const Guid node = fixture_.Add("Material.Clamp");
        Connect(value, node, "Input");
        Connect(Constant(low), node, "Min");
        Connect(Constant(high), node, "Max");
        return Term{node};
    }

    // 높이로 고친 weight다: clamp(lerp(−1, 1, weight) + height, 0.0001, 1).
    Term HeightWeight(Term weight, Term height) noexcept {
        return Clamp(Add(Lerp(Constant(-1.0f), Constant(1.0f), weight), height), 0.0001f, 1.0f);
    }

    // 연결한 칸이 pin 하나인 속성 집합이다.
    Term Attributes(StringView pin, Term value) noexcept {
        const Guid node = fixture_.Add("Material.MakeAttributes");
        Connect(value, node, pin);
        return Term{node};
    }

    // 속성 집합에서 칸 하나를 읽는다.
    Term ReadAttribute(Term attributes, StringView pin) noexcept {
        const Guid node = fixture_.Add("Material.BreakAttributes");
        Connect(attributes, node, "MaterialAttributes");
        return Term{node, pin};
    }

    void Connect(Term from, Guid to, StringView pin) noexcept {
        fixture_.Connect(from.node, from.pin, to, pin);
    }

    void Emit(Term value) noexcept {
        EmitEmissive(fixture_, value.node, value.pin);
    }

private:
    Term Binary(StringView type, Term a, Term b) noexcept {
        const Guid node = fixture_.Add(type);
        Connect(a, node, "A");
        Connect(b, node, "B");
        return Term{node};
    }

    GraphFixture& fixture_;
};

// terrain(GraphFixture&, GraphMath&)이 낸 값을 weights로 번역한 결과가 builtin이 낸 값과 IR
// hash까지 같은가다. 두 함수는 Emissive로 낼 Term을 돌려준다.
template <typename TerrainFn, typename BuiltinFn>
bool MatchesBuiltin(TerrainNodeEnv& scene, const WeightInput& weights, TerrainFn&& terrain,
                    BuiltinFn&& builtin) noexcept {
    GraphFixture left(scene.env);
    GraphMath leftMath(left);
    leftMath.Emit(terrain(left, leftMath));
    GraphFixture right(scene.env);
    GraphMath rightMath(right);
    rightMath.Emit(builtin(rightMath));
    MaterialTranslation out(scene.env.allocator);
    MaterialTranslation expected(scene.env.allocator);
    const bool translated = TranslateWeights(scene, left, weights, out) &&
                            TranslateWeights(scene, right, WeightInput{}, expected) &&
                            out.succeeded && expected.succeeded;
    return translated && out.module.Hash() == expected.module.Hash();
}

} // namespace rocks::terrain_material_test
