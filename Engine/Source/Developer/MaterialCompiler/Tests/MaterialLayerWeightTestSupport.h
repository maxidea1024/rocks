#pragma once

#include "MaterialGraphFixture.h"
#include "MaterialRegisteredEnv.h"

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialStaticLayerWeight.h>
#include <MaterialCompiler/MaterialTranslator.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleParameter2DProperties.h>
#include <MaterialSchema/StaticLayerWeightParameters.h>

// 칠 layer weight가 있는 번역의 도우미다(Docs/Design/Terrain 14.6.2절): 목록과 빈 weightmap을 넣은
// 번역, 엔진 노드로 짠 같은 weight 식. 칠 layer weight 시험과 지형 노드 시험(TerrainMaterial)이
// 함께 쓴다.
namespace material_node_test_support {

// 지형 정점의 weightmap 텍스처 좌표 번호다.
inline constexpr int32 WeightmapCoordinate = 3;

struct TestWeight {
    StringView layer;
    uint32 weightmap = 0;
};

inline MaterialTextureFacts WeightmapFacts() noexcept {
    MaterialTextureFacts facts;
    facts.asset = EmptyWeightmapTextureId.value;
    facts.kind = IrTextureKind::Texture2D;
    facts.compression = TextureCompressionSettings::Masks;
    facts.srgb = false;
    return facts;
}

// 번역 입력의 칠 layer weight 쪽이다.
struct WeightInput {
    Span<const TestWeight> weights;
    bool preview = false;
    bool hasEmptyWeightmap = true;
    const MaterialSourceProvider* sources = nullptr;
};

inline bool FillWeights(Span<const TestWeight> weights,
                        Array<MaterialStaticLayerWeight>& out) noexcept {
    for (const TestWeight& weight : weights) {
        if (!AddStaticLayerWeight(weight.layer, weight.weightmap, out)) {
            return false;
        }
    }

    return NormalizeStaticLayerWeights(out).IsOk();
}

inline bool TranslateWeights(RegisteredEnv& scene, GraphFixture& fixture,
                             const WeightInput& weights, MaterialTranslation& out) noexcept {
    Array<MaterialStaticLayerWeight> list(scene.env.allocator);
    if (!fixture.ready || !FillWeights(weights.weights, list)) {
        return false;
    }

    const MaterialTextureFacts facts[] = {WeightmapFacts()};
    const MaterialTraitsDesc traits = Traits();
    MaterialTranslationInput input = scene.InputOf(fixture, traits);
    input.layerWeights = list.View();
    input.preview = weights.preview;
    input.sources = weights.sources;
    if (weights.hasEmptyWeightmap) {
        input.textures = facts;
    }

    return TranslateMaterial(scene.env.allocator, input, out).IsOk();
}

// weight 항 하나를 엔진 노드로 짠다: dot(Weightmap<i>(텍스처 좌표 3), LayerMask_<이름>).
inline Guid AddWeightTerm(GraphFixture& fixture, uint32 weightmap, StringView layer) noexcept {
    TranslatorEnv& env = fixture.env;
    String name(env.allocator);
    CHECK(MakeWeightmapParameterName(weightmap, name));
    TextureSampleParameter2DProperties sample(env.allocator);
    sample.texture.assetId = EmptyWeightmapTextureId;
    sample.samplerType = SamplerType::Masks;
    sample.samplerSource = SamplerSourceMode::ClampWorldGroupSettings;
    sample.constMipValue = 0;
    sample.parameterName = env.Intern(name.View());
    sample.parameterId = GeneratedParameterId(name.View());
    const Guid texture = fixture.Add("Material.TextureSampleParameter2D", env.Save(sample));
    TextureCoordinateProperties coordinate;
    coordinate.coordinateIndex = WeightmapCoordinate;
    fixture.Connect(fixture.Add("Material.TextureCoordinate", env.Save(coordinate)), "Result",
                    texture, "Coordinates");

    CHECK(MakeLayerMaskParameterName(layer, name));
    VectorParameterProperties mask(env.allocator);
    mask.parameterName = env.Intern(name.View());
    mask.parameterId = GeneratedParameterId(name.View());
    mask.defaultValue.r = 1.0f;
    mask.defaultValue.g = 0.0f;
    mask.defaultValue.b = 0.0f;
    mask.defaultValue.a = 0.0f;
    const Guid channel = fixture.Add("Material.VectorParameter", env.Save(mask));
    const Guid dot = fixture.Add("Material.DotProduct");
    fixture.Connect(texture, "RGBA", dot, "A");
    fixture.Connect(channel, "RGBA", dot, "B");
    return dot;
}

} // namespace material_node_test_support
