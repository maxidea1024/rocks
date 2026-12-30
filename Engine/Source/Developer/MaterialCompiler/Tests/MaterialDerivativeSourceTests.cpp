#include <Core/FileRead.h>
#include <Core/Text/String.h>
#include <MaterialCompiler/MaterialSourceWriter.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.generated.h>
#include <MaterialSchema/Nodes/Coordinates/TextureCoordinateProperties.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.generated.h>
#include <MaterialSchema/Nodes/Custom/CustomHlslProperties.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.generated.h>
#include <MaterialSchema/Nodes/Texture/TextureSampleProperties.h>
#include <stdio.h>

#include "MaterialGraphFixture.h"

// 기울기를 직접 계산하는 판의 생성 원문 시험이다(Docs/Design/MaterialSystem 7.9절): 암묵 미분이
// 있는 함수만 두 판을 내는지, 이웃 자리에서 계산하는 값이 좌표로 이어지는 값뿐인지, 샘플 방식마다
// 철자가 맞는지, 보통 판의 원문이 그대로인지 본다.
using namespace rocks;
using namespace rocks::material;
namespace material_derivative_source_tests_file {

using namespace material_graph_fixture;

namespace {

constexpr Guid BrickId{0x44455249ull, 1};
constexpr Guid NoiseId{0x44455249ull, 2};
constexpr Guid SkyId{0x44455249ull, 3};
constexpr uint64 MaxGoldenFileBytes = 1024u * 1024u;
constexpr StringView AnalyticOpen = "#if MATERIAL_ANALYTIC_DERIVATIVES\n";
constexpr StringView AnalyticElse = "#else\n";
constexpr StringView AnalyticClose = "#endif\n";

MaterialTextureFacts Facts(Guid asset, IrTextureKind kind = IrTextureKind::Texture2D) noexcept {
    MaterialTextureFacts facts;
    facts.asset = asset;
    facts.kind = kind;
    facts.compression = TextureCompressionSettings::Default;
    facts.srgb = true;
    return facts;
}

const MaterialTextureFacts TestTextures[] = {Facts(BrickId), Facts(NoiseId),
                                             Facts(SkyId, IrTextureKind::TextureCube)};

bool Generate(GraphFixture& fixture, MaterialGeneratedSource& source,
              const MaterialTraitsDesc& traits = Traits()) noexcept {
    MaterialTranslation translation(fixture.env.allocator);
    MaterialTranslationInput input{fixture.document, fixture.env.catalog, fixture.env.names,
                                   traits,           TestAssetId,         {}};
    input.textures = TestTextures;
    return fixture.ready && TranslateMaterial(fixture.env.allocator, input, translation).IsOk() &&
           translation.succeeded &&
           WriteMaterialSource(fixture.env.allocator, translation.module, traits, TestAssetId,
                               MainGraphId, source)
               .IsOk() &&
           source.succeeded;
}

// text에서 part가 처음 나오는 자리다(없으면 text 길이).
usize Find(StringView text, StringView part, usize from = 0) noexcept {
    for (usize at = from; at + part.ByteCount() <= text.ByteCount(); ++at) {
        if (StringView(text.Data() + at, part.ByteCount()) == part) {
            return at;
        }
    }

    return text.ByteCount();
}

bool Contains(StringView text, StringView part) noexcept {
    return Find(text, part) != text.ByteCount();
}

// 첫 분기의 두 판이다. 분기가 없으면 둘 다 비어 있다.
struct Blocks {
    StringView analytic;
    StringView implicit;
};

Blocks FirstBlocks(StringView text) noexcept {
    const usize open = Find(text, AnalyticOpen);
    const usize middle = Find(text, AnalyticElse, open);
    const usize close = Find(text, AnalyticClose, middle);
    if (close == text.ByteCount()) {
        return {};
    }

    const usize first = open + AnalyticOpen.ByteCount();
    const usize second = middle + AnalyticElse.ByteCount();
    return Blocks{StringView(text.Data() + first, middle - first),
                  StringView(text.Data() + second, close - second)};
}

TextureSampleProperties SampleOf(TranslatorEnv& env, Guid texture, bool viewMipBias) noexcept {
    TextureSampleProperties properties(env.allocator);
    properties.texture.assetId = AssetId{texture};
    properties.samplerType = SamplerType::Color;
    properties.automaticViewMipBias = viewMipBias;
    return properties;
}

Guid AddTiledCoordinate(GraphFixture& fixture, float tiling) noexcept {
    TextureCoordinateProperties properties;
    properties.uTiling = tiling;
    properties.vTiling = tiling;
    return fixture.Add("Material.TextureCoordinate", fixture.env.Save(properties));
}

// 이 소스 옆 Golden/MaterialSource_Derivatives.txt와 byte로 같은가. 다르면 실제 원문을 찍는다.
bool MatchesDerivativeGolden(Allocator& allocator, StringView text) noexcept {
    const StringView source(__FILE__);
    usize cut = source.ByteCount();
    while (cut > 0 && source.Data()[cut - 1] != '/' && source.Data()[cut - 1] != '\\') {
        --cut;
    }

    String path(allocator);
    Array<uint8> bytes(allocator);
    bool existed = false;
    const bool same = path.TryAssign(StringView(source.Data(), cut)) &&
                      path.TryAppend("Golden/MaterialSource_Derivatives.txt") &&
                      ReadWholeFile(platform::PhysicalFileSystem(), path.View(), MaxGoldenFileBytes,
                                    bytes, existed)
                          .IsOk() &&
                      existed &&
                      StringView(reinterpret_cast<const char*>(bytes.Data()), bytes.Size()) == text;
    if (!same) {
        fprintf(stderr, "actual text of MaterialSource_Derivatives.txt:\n%.*s",
                static_cast<int>(text.ByteCount()), text.Data());
    }

    return same;
}

} // namespace

// 좌표를 다른 텍스처로 비트는 머티리얼의 기대 원문이다. 비트는 샘플은 세 자리, 마지막 샘플은 한
// 번이다.
TEST(MaterialDerivativeSource_Golden) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid coordinate = AddTiledCoordinate(fixture, 4.0f);
    const Guid noise =
        fixture.Add("Material.TextureSample", env.Save(SampleOf(env, NoiseId, true)));
    fixture.Connect(coordinate, "Result", noise, "Coordinates");
    const Guid shifted = fixture.Add("Material.Add");
    fixture.Connect(coordinate, "Result", shifted, "A");
    fixture.Connect(noise, "R", shifted, "B");
    const Guid brick =
        fixture.Add("Material.TextureSample", env.Save(SampleOf(env, BrickId, false)));
    fixture.Connect(shifted, "Result", brick, "Coordinates");
    fixture.Connect(brick, "R", OutputNodeId, "AmbientOcclusion");
    const Guid depth = fixture.Add("Material.PixelDepth");
    const Guid derivative = fixture.Add("Material.Ddy");
    fixture.Connect(depth, "Result", derivative, "Value");
    fixture.Connect(derivative, "Result", OutputNodeId, "PixelDepthOffset");
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, source));
    CHECK(MatchesDerivativeGolden(env.allocator, source.text.View()));

    const Blocks blocks = FirstBlocks(source.text.View());
    REQUIRE(!blocks.analytic.IsEmpty() && !blocks.implicit.IsEmpty());
    // 비트는 샘플은 이웃 둘에서도 읽고, 색을 내는 샘플은 이 자리에서만 읽는다.
    CHECK(Contains(blocks.analytic, "MaterialContextTexCoord(MaterialNeighborX, "));
    CHECK(Contains(source.text.View(), "MaterialContextPixelDepth(MaterialNeighborY)"));
    CHECK(Contains(blocks.analytic, "MaterialContextTexCoord(MaterialNeighborY, "));
    CHECK(Contains(blocks.analytic, " * exp2("));
    CHECK(!Contains(blocks.analytic, "MaterialSample2DBias("));
    CHECK(!Contains(blocks.analytic, "MaterialSample2D("));
    CHECK(!Contains(blocks.implicit, "MaterialNeighbor"));
    CHECK(!Contains(blocks.implicit, "MaterialSample2DGrad("));
    CHECK(Contains(blocks.implicit, "MaterialSample2DBias("));
    CHECK(Contains(blocks.implicit, "MaterialSample2D("));
}

// 암묵 미분이 없는 원문에는 분기가 없다. 명시한 mip 샘플도 그렇다.
TEST(MaterialDerivativeSource_OnlyImplicitDerivativesAddTheBranch) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture plain(env);
    plain.Connect(AddVarying(plain, 0.5f), "Result", OutputNodeId, "AmbientOcclusion");
    MaterialGeneratedSource plainSource(env.allocator);
    REQUIRE(Generate(plain, plainSource));
    CHECK(!Contains(plainSource.text.View(), "MATERIAL_ANALYTIC_DERIVATIVES"));

    GraphFixture leveled(env);
    TextureSampleProperties properties = SampleOf(env, BrickId, false);
    properties.mipValueMode = TextureMipValueMode::MipLevel;
    const Guid sample = leveled.Add("Material.TextureSample", env.Save(properties));
    leveled.Connect(sample, "R", OutputNodeId, "AmbientOcclusion");
    MaterialGeneratedSource leveledSource(env.allocator);
    REQUIRE(Generate(leveled, leveledSource));
    CHECK(Contains(leveledSource.text.View(), "MaterialSample2DLevel("));
    CHECK(!Contains(leveledSource.text.View(), "MATERIAL_ANALYTIC_DERIVATIVES"));
}

// 파라미터와 상수는 이웃에서 다시 계산하지 않는다. 화면에서 바뀌지 않는 좌표의 기울기는 0이다.
TEST(MaterialDerivativeSource_UniformValuesStayAtTheCenter) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    ScalarParameterProperties offset;
    offset.parameterName = env.Intern("Offset");
    offset.parameterId = Guid{0x44455250ull, 1};
    offset.defaultValue = 0.25f;
    const Guid scalar = fixture.Add("Material.ScalarParameter", env.Save(offset));
    const Guid sample =
        fixture.Add("Material.TextureSample", env.Save(SampleOf(env, BrickId, false)));
    const Guid pair = fixture.Add("Material.Append");
    fixture.Connect(scalar, "Result", pair, "A");
    fixture.Connect(scalar, "Result", pair, "B");
    fixture.Connect(pair, "Result", sample, "Coordinates");
    fixture.Connect(sample, "R", OutputNodeId, "AmbientOcclusion");
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, source));
    const Blocks blocks = FirstBlocks(source.text.View());
    REQUIRE(!blocks.analytic.IsEmpty());
    CHECK(Contains(blocks.analytic, "MaterialSample2DGrad("));
    CHECK(!Contains(blocks.analytic, "MaterialNeighbor"));
}

// cube 좌표의 기울기는 방향 차이고, 물체 값과 섞여도 픽셀마다 바뀌는 쪽만 세 번 계산한다.
TEST(MaterialDerivativeSource_CubeCoordinates) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid sky = fixture.Add("Material.TextureSample", env.Save(SampleOf(env, SkyId, false)));
    fixture.Connect(fixture.Add("Material.CameraVector"), "Result", sky, "Coordinates");
    fixture.Connect(sky, "R", OutputNodeId, "AmbientOcclusion");
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, source));
    const Blocks blocks = FirstBlocks(source.text.View());
    REQUIRE(!blocks.analytic.IsEmpty());
    CHECK(Contains(blocks.analytic, "MaterialSampleCubeGrad("));
    CHECK(Contains(blocks.analytic, "MaterialContextCameraVector(MaterialNeighborX)"));
    CHECK(Contains(blocks.analytic, "MaterialContextCameraVector(MaterialNeighborY)"));
}

// Custom 노드의 결과가 좌표이면 함수를 세 자리에서 부르고, 추가 출력도 자리마다 따로 둔다.
TEST(MaterialDerivativeSource_CustomCallsRepeatWithTheirOutputs) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    CustomHlslProperties properties(env.allocator);
    REQUIRE(properties.code.TryAssign("Extra = Uv * 2.0;\nreturn Uv + 1.0;"));
    REQUIRE(properties.description.TryAssign("Shift"));
    properties.outputType = CustomOutputType::Float2;
    CustomInput input;
    input.inputName = env.Intern("Uv");
    REQUIRE(properties.inputs.TryPushBack(input));
    CustomOutput extra;
    extra.outputName = env.Intern("Extra");
    extra.outputType = CustomOutputType::Float2;
    REQUIRE(properties.additionalOutputs.TryPushBack(extra));
    const Guid custom = fixture.Add("Material.CustomHlsl", env.Save(properties));
    fixture.Connect(AddTiledCoordinate(fixture, 1.0f), "Result", custom, "Uv");
    const Guid brick =
        fixture.Add("Material.TextureSample", env.Save(SampleOf(env, BrickId, false)));
    fixture.Connect(custom, "Extra", brick, "Coordinates");
    fixture.Connect(brick, "R", OutputNodeId, "AmbientOcclusion");
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, source));
    const Blocks blocks = FirstBlocks(source.text.View());
    REQUIRE(!blocks.analytic.IsEmpty() && !blocks.implicit.IsEmpty());
    CHECK(Contains(blocks.analytic, "(MaterialNeighborX, "));
    CHECK(Contains(blocks.analytic, "(MaterialNeighborY, "));
    CHECK(Contains(blocks.analytic, "x_0 = 0;\n"));
    CHECK(Contains(blocks.analytic, "y_0 = 0;\n"));
    CHECK(!Contains(blocks.implicit, "x_0"));
}

// 변위의 텍스처는 VS가 읽는다. 기울기를 직접 계산하는 판이 변위만 켠 pass에서도 열리고, 다른 함수의
// 조건은 그대로다.
TEST(MaterialDerivativeSource_DisplacementOpensForItsOwnPass) {
    TranslatorEnv env;
    REQUIRE(env.ready);
    GraphFixture fixture(env);
    const Guid sample =
        fixture.Add("Material.TextureSample", env.Save(SampleOf(env, BrickId, false)));
    fixture.Connect(sample, "R", OutputNodeId, "Displacement");
    fixture.Connect(sample, "RGB", OutputNodeId, "BaseColor");
    MaterialTraitsDesc traits = Traits();
    traits.displacement.enableTessellation = true;
    MaterialGeneratedSource source(env.allocator);
    REQUIRE(Generate(fixture, source, traits));
    const StringView text = source.text.View();
    const usize function = Find(text, "float EvaluateMaterialDisplacement(in MaterialInputs c)");
    REQUIRE(function != text.ByteCount());
    const usize body = Find(text, "{\n", function) + 2;
    constexpr StringView Open =
        "#if MATERIAL_ANALYTIC_DERIVATIVES || MATERIAL_DISPLACEMENT_DERIVATIVES\n";
    CHECK(Find(text, Open, body) == body);
    CHECK(Find(text, Open, body + 1) == text.ByteCount() && Find(text, Open) == body);
    CHECK(Contains(text, AnalyticOpen));
}

} // namespace material_derivative_source_tests_file
