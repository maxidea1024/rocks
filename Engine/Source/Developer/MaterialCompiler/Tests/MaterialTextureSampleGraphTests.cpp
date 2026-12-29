#include <Base/InitializerList.h>
#include <MaterialCompiler/MaterialTextureSampleAnalysis.h>
#include <MaterialSchema/MaterialTextureSampleScale.h>
#include <MaterialSchema/Nodes/Coordinates/PannerProperties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/PannerProperties.h>
#include <MaterialSchema/Nodes/Coordinates/RotatorProperties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/RotatorProperties.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.generated.h>
#include <MaterialSchema/Nodes/Parameters/ScalarParameterProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>

#include "MaterialGraphFixture.h"

// 노드 그래프의 텍스처 배율 시험이다(Docs/Design/TextureStreaming 5.7.6절): 머티리얼에서 흔히 쓰는
// 좌표 노드(TextureCoordinate, Panner, Rotator, 파라미터 타일링, 맞춤 UV)를 번역한 식에서도 배율을
// 구하는지 본다. 식마다의 규칙은 MaterialTextureSampleTests.cpp가 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_texture_sample_graph_tests_file {

using namespace material_graph_fixture;

namespace {

constexpr Guid BrickId{0x54455854ull, 1};

// 텍스처 하나를 읽어 AO에 내보내는 그래프다. 시험은 sample의 Coordinates에 좌표 노드를 잇는다.
struct TextureGraph {
    explicit TextureGraph(TranslatorEnv& environment,
                          TextureMipValueMode mode = TextureMipValueMode::None) noexcept
        : env(environment), fixture(environment), traits(Traits()), out(environment.allocator),
          samples(environment.allocator), factors(environment.allocator) {
        TextureSampleProperties properties(env.allocator);
        properties.texture.assetId = AssetId{BrickId};
        properties.samplerType = SamplerType::Color;
        properties.mipValueMode = mode;
        properties.constMipValue = 1;
        sample = fixture.Add("Material.TextureSample", env.Save(properties));
        fixture.Connect(sample, "R", OutputNodeId, "AmbientOcclusion");
    }

    Guid Uv(int32 channel, float u, float v) noexcept {
        TextureCoordinateProperties properties;
        properties.coordinateIndex = channel;
        properties.uTiling = u;
        properties.vTiling = v;
        return fixture.Add("Material.TextureCoordinate", env.Save(properties));
    }

    void ReadAt(Guid node, StringView pin = "Result") noexcept {
        fixture.Connect(node, pin, sample, "Coordinates");
    }

    // 번역해 항목을 구한다. 텍스처는 하나이고 항목도 하나여야 한다.
    bool Find() noexcept {
        MaterialTextureFacts facts;
        facts.asset = BrickId;
        facts.srgb = true;
        const MaterialTranslationTarget target;
        MaterialTranslationInput input{fixture.document, env.catalog, env.names,
                                       traits,           TestAssetId, target};
        input.textures = Span<const MaterialTextureFacts>(&facts, 1);
        return fixture.ready && TranslateMaterial(env.allocator, input, out).IsOk() &&
               out.succeeded && FindMaterialTextureSamples(out.module, samples, factors).IsOk() &&
               samples.Size() == 1;
    }

    // UV 채널 channel을 scale배로 읽는가다.
    bool Reads(uint8 channel, double scale) noexcept {
        if (!Find() || samples[0].kind != MaterialTextureSampleKind::Measured) {
            return false;
        }

        const double difference =
            MaterialTextureSampleScale(samples[0], factors.View(), {}, {}) - scale;
        return samples[0].uvChannel == channel && difference < 1.0e-5 && difference > -1.0e-5;
    }

    bool IsUnmeasured() noexcept {
        return Find() && samples[0].kind == MaterialTextureSampleKind::Unmeasured;
    }

    TranslatorEnv& env;
    GraphFixture fixture;
    MaterialTraitsDesc traits;
    MaterialTranslation out;
    Array<MaterialTextureSample> samples;
    Array<MaterialTextureSampleFactor> factors;
    Guid sample;
};

} // namespace

// 좌표를 잇지 않으면 UV 0 그대로다. TextureCoordinate는 타일링과 채널을 정한다.
TEST(MaterialTextureSampleGraph_TextureCoordinate) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    {
        TextureGraph graph(env);
        CHECK(graph.Reads(0, 1.0));
    }

    {
        TextureGraph graph(env);
        graph.ReadAt(graph.Uv(2, 4.0f, -3.0f));
        CHECK(graph.Reads(2, 3.0));
    }
}

// 시간에 따라 옮기거나 돌려도 배율은 그대로다.
TEST(MaterialTextureSampleGraph_PannerAndRotator) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    for (const bool fractional : {false, true}) {
        TextureGraph graph(env);
        PannerProperties properties;
        properties.fractionalPart = fractional;
        const Guid panner = graph.fixture.Add("Material.Panner", env.Save(properties));
        graph.fixture.SetValue(panner, "Speed", PinValue(0.5f, 2));
        graph.fixture.Connect(graph.Uv(1, 5.0f, 5.0f), "Result", panner, "Coordinate");
        graph.ReadAt(panner);
        CHECK(graph.Reads(1, 5.0));
    }

    {
        TextureGraph graph(env);
        const Guid rotator = graph.fixture.Add("Material.Rotator", env.Save(RotatorProperties{}));
        graph.fixture.Connect(graph.Uv(0, 2.0f, 6.0f), "Result", rotator, "Coordinate");
        graph.ReadAt(rotator);
        CHECK(graph.Reads(0, 2.0));
    }
}

// 스칼라 파라미터를 곱한 타일링은 두 성분의 인수가 된다.
TEST(MaterialTextureSampleGraph_ParameterTiling) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    TextureGraph graph(env);
    ScalarParameterProperties properties;
    properties.parameterName = env.Intern("Tiling");
    properties.parameterId = Guid{0x54494c45ull, 1};
    properties.defaultValue = 3.0f;
    const Guid tiling = graph.fixture.Add("Material.ScalarParameter", env.Save(properties));
    const Guid product = graph.fixture.Add("Material.Multiply");
    graph.fixture.Connect(graph.Uv(0, 2.0f, 2.0f), "Result", product, "A");
    graph.fixture.Connect(tiling, "Result", product, "B");
    graph.ReadAt(product);
    REQUIRE(graph.Find());
    CHECK(graph.samples[0].kind == MaterialTextureSampleKind::Measured);
    CHECK(graph.samples[0].slopes[0] == 2.0f && graph.samples[0].slopes[3] == 2.0f);
    REQUIRE(graph.factors.Size() == 2);
    for (uint8 row = 0; row < 2; ++row) {
        CHECK(graph.factors[row].parameter == 0 && graph.factors[row].component == 0 &&
              graph.factors[row].row == row && !graph.factors[row].divides);
    }
}

// 정점이 계산한 맞춤 UV를 따라간다.
TEST(MaterialTextureSampleGraph_CustomizedUv) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    TextureGraph graph(env);
    graph.traits.customizedUvCount = 1;
    graph.fixture.Connect(graph.Uv(1, 3.0f, 3.0f), "Result", OutputNodeId, "CustomizedUv0");
    graph.ReadAt(graph.Uv(0, 2.0f, 2.0f));
    CHECK(graph.Reads(1, 6.0));
}

// mip을 정하는 방식: 상수 bias는 배율이 되고, 정한 mip은 재지 않는다.
TEST(MaterialTextureSampleGraph_MipModes) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    {
        TextureGraph graph(env, TextureMipValueMode::MipBias);
        CHECK(graph.Reads(0, 2.0));
    }

    {
        TextureGraph graph(env, TextureMipValueMode::MipLevel);
        CHECK(graph.IsUnmeasured());
    }

    {
        TextureGraph graph(env, TextureMipValueMode::Derivative);
        const Guid uv = graph.Uv(0, 4.0f, 4.0f);
        const Guid ddx = graph.fixture.Add("Material.Ddx");
        const Guid ddy = graph.fixture.Add("Material.Ddy");
        graph.fixture.Connect(uv, "Result", ddx, "Value");
        graph.fixture.Connect(uv, "Result", ddy, "Value");
        graph.fixture.Connect(ddx, "Result", graph.sample, "CoordinatesDX");
        graph.fixture.Connect(ddy, "Result", graph.sample, "CoordinatesDY");
        CHECK(graph.Reads(0, 4.0));
    }
}

// 메시 UV가 아닌 좌표와, 정점에서도 읽는 텍스처는 재지 않는다.
TEST(MaterialTextureSampleGraph_Unmeasured) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    {
        TextureGraph graph(env);
        graph.ReadAt(graph.fixture.Add("Material.WorldPosition"), "XY");
        CHECK(graph.IsUnmeasured());
    }

    {
        TextureGraph graph(env);
        graph.fixture.Connect(graph.sample, "R", OutputNodeId, "WorldPositionOffset");
        CHECK(graph.IsUnmeasured());
    }
}

} // namespace material_texture_sample_graph_tests_file
